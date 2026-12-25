// SPDX-License-Identifier: BSD-3-Clause
// One owner for the daemon. All service transitions still take service.lock.
#include <dirent.h>
#include <netinet/in.h>
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif
#include <initializer_list>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/inotify.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <netdb.h>

namespace {
struct Fd {
    int fd;
    explicit Fd(int n):fd(n) {}
    Fd(const Fd&)=delete;
    ~Fd(){ if(fd>=0) close(fd); }
    operator int() const { return fd; }
};
constexpr sockaddr_un endpoint{AF_UNIX,"/data/adb/tailscale/run/guard.sock"};
constexpr char daemonPath[]="/data/adb/tailscale/bin/tailscaled";
constexpr char service[]="bin/tn-guard";
enum Op { Ping, Start, Child, Delivery, Stop, Shutdown };
struct Request { int version, op, port; };
bool root(int fd) {
    ucred cred{};
    socklen_t n=sizeof cred;
    return !getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&cred,&n) && n==sizeof cred && !cred.uid;
}
bool readable(int fd,int ms) {
    pollfd p{fd,POLLIN,0};
    return poll(&p,1,ms)==1 && (p.revents&POLLIN);
}
bool copyAll(int fd,const char* data,size_t len) {
    while(len) {
        ssize_t n=write(fd,data,len);
        if(n<0 && errno==EINTR) continue;
        if(n<=0) return false;
        len-=n;
        data+=n;
    }
    return true;
}
bool chineseLocale() {
#ifdef __ANDROID__
    char locale[PROP_VALUE_MAX]{};
    if(!__system_property_get("persist.sys.locale",locale) || !locale[0])
        __system_property_get("ro.product.locale",locale);
    char tag[32]{};
    size_t n=0;
    for(size_t i=0;locale[i] && locale[i]!=',' && n<sizeof tag-1;i++){
        char c=locale[i];
        if(c=='_') c='-';
        else if(c>='A'&&c<='Z') c=char(c-'A'+'a');
        tag[n++]=c;
    }
    tag[n]=0;
    return !strcmp(tag,"zh") || !strncmp(tag,"zh-hans",7) ||
        !strncmp(tag,"zh-cn",5) || !strncmp(tag,"zh-sg",5) || !strncmp(tag,"zh-my",5);
#else
    return false;
#endif
}
// The module manager reads module.prop; show the real daemon state there
// instead of prose. Transitions are rare, so no status cache is needed.
void moduleStatus(const char* mod,bool running) {
    const char* status=chineseLocale()
        ?(running?"tailscaled 运行中":"tailscaled 已停止")
        :(running?"tailscaled running":"tailscaled stopped");
    char path[512],temp[512];
    snprintf(path,sizeof path,"%s/module.prop",mod);
    snprintf(temp,sizeof temp,"%s/module.prop.new",mod);
    char before[4096];
    ssize_t len;
    {
        Fd file(open(path,O_RDONLY|O_CLOEXEC));
        if(file<0) return;
        len=read(file,before,sizeof before);
    }
    if(len<=0 || size_t(len)==sizeof before) return;
    char after[sizeof before+64];
    size_t used=0;
    bool replaced=false;
    for(ssize_t at=0;at<len;){
        ssize_t end=at;
        while(end<len && before[end]!='\n') end++;
        size_t next=end<len?size_t(end+1):size_t(end);
        if(end-at>=12 && !memcmp(before+at,"description=",12)){
            int n=snprintf(after+used,sizeof after-used,"description=%s\n",status);
            if(n<0 || size_t(n)>=sizeof after-used) return;
            used+=size_t(n);
            replaced=true;
        } else {
            if(next-size_t(at)>sizeof after-used) return;
            memcpy(after+used,before+at,next-size_t(at));
            used+=next-size_t(at);
        }
        at=ssize_t(next);
    }
    if(!replaced) {
        int n=snprintf(after+used,sizeof after-used,"%sdescription=%s\n",
            (used && after[used-1]!='\n')?"\n":"",status);
        if(n<0 || size_t(n)>=sizeof after-used) return;
        used+=size_t(n);
    }
    if(used==size_t(len) && !memcmp(after,before,used)) return;
    {
        Fd out(open(temp,O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0644));
        if(out<0) return;
        fchmod(out,0644);
        if(!copyAll(out,after,used)) { unlink(temp); return; }
    }
    if(rename(temp,path)) unlink(temp);
}
// Fixed protocol only. Keep the APK's stdin open for the duration of a watch.
int relay(const char* op) {
    constexpr sockaddr_un core{AF_UNIX,"/data/adb/tailscale/run/core.sock"};
    Fd fd(socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0));
    if(connect(fd,reinterpret_cast<const sockaddr*>(&core),sizeof core) || !root(fd)) return 1;
    if(!copyAll(fd,"TN4 ",4) || !copyAll(fd,op,strlen(op)) || !copyAll(fd,"\n",1)) return 1;
    pollfd fds[]={{fd,POLLIN,0},{0,POLLIN,0}};
    char data[32768];
    const bool watch=!strcmp(op,"watch");
    int timeout=!strcmp(op,"file")?-1:
        (!strcmp(op,"enqueue") || !strcmp(op,"status"))?115000:
        10000;
    while(poll(fds,2,timeout)>0) {
        if(fds[0].revents) {
            ssize_t n=read(fd,data,sizeof data);
            if(!n) return 0;
            if(n<0 || !copyAll(1,data,n)) return 1;
            if(watch) timeout=-1;
        }
        if(fds[1].revents) {
            ssize_t n=read(0,data,sizeof data);
            if(n<0) return 1;
            if(!n) {
                if(watch) return 0;
                shutdown(fd,SHUT_WR);
                fds[1].fd=-1;
            } else if(!copyAll(fd,data,n)) return 1;
        }
    }
    return 1;
}
int query(Request req) {
    Fd s(socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0));
    if(connect(s,reinterpret_cast<const sockaddr*>(&endpoint),sizeof endpoint) || !root(s)) return -1;
    int pid=0;
    if(send(s,&req,sizeof req,MSG_NOSIGNAL)!=sizeof req || !readable(s,req.op==Stop?7000:2000) ||
       recv(s,&pid,sizeof pid,0)!=sizeof pid) return -1;
    return pid;
}
int client(int argc,char** argv) {
    for(const char* op : {"watch","file","enqueue","status","health"})
        if(!strcmp(argv[1],op)) return relay(op);
    Request req{1,Ping,0};
    if(!strcmp(argv[1],"start") && argc==3) req={1,Start,atoi(argv[2])};
    else if(!strcmp(argv[1],"child")) req.op=Child;
    else if(!strcmp(argv[1],"stop") && argc==3) req={1,Stop,atoi(argv[2])};
    else if(strcmp(argv[1],"ping")) return 1;
    int pid=query(req);
    if(pid<=0) return 1;
    if(req.op!=Ping) printf("%d\n",pid);
    return 0;
}
bool wanted();
int supervise(int ready=-1);
int ensureGuard(){
    int pid=query({1,Child,0});
    if(pid>=0) return pid;
    int pipes[2];
    if(pipe2(pipes,O_CLOEXEC)) return -1;
    Fd reader(pipes[0]),writer(pipes[1]);
    pid_t child=fork();
    if(child<0) return -1;
    if(child==0){
        // The detached supervisor never execs: CLOEXEC alone does not
        // release the unused pipe end or the original redirection handles.
        close(reader);reader.fd=-1;
        setsid();
        int input=open("/dev/null",O_RDONLY|O_CLOEXEC);
        int output=open("run/runs.log",O_WRONLY|O_APPEND|O_CREAT|O_CLOEXEC,0600);
        if(input<0||output<0||dup2(input,0)<0||dup2(output,1)<0||dup2(output,2)<0) _exit(1);
        if(input>2) close(input);
        if(output>2) close(output);
        _exit(supervise(writer));
    }
    close(writer);writer.fd=-1;
    readable(reader,2500);
    return query({1,Child,0});
}
int configuredPort(){
    char buf[16]{};
    Fd file(open("udp.port",O_RDONLY|O_CLOEXEC));
    if(file<0||read(file,buf,sizeof buf-1)<=0) return 41641;
    char* end=nullptr;
    long port=strtol(buf,&end,10);
    return end!=buf && (!*end||!strcmp(end,"\n")) && port>=0 && port<=65535 ? int(port):41641;
}
bool lifecycle(const char* action){
    bool stop=!strcmp(action,"stop"),start=!strcmp(action,"start"),restart=!strcmp(action,"restart");
    bool repair=!strcmp(action,"repair"),refresh=!strcmp(action,"refresh"),recover=!strcmp(action,"recover");
    if(!stop&&!start&&!restart&&!repair&&!refresh&&!recover) return false;
    Fd update(repair?open("run/update.lock",O_CREAT|O_WRONLY|O_CLOEXEC,0600):-1);
    if(repair && (update<0||flock(update,LOCK_EX|LOCK_NB))) return false;
    int pid=ensureGuard();
    if(pid<0) return false;
    Fd lock(open("run/service.lock",O_CREAT|O_WRONLY|O_CLOEXEC,0600));
    if(lock<0||flock(lock,LOCK_EX)) return false;
    if(recover||refresh||repair){
        if(!wanted()) return true;
    } else {
        Fd state(open("run/daemon.wanted.new",O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0600));
        if(state<0||!copyAll(state,stop?"stopped\n":"running\n",8)||
           rename("run/daemon.wanted.new","run/daemon.wanted")) return false;
    }
    if(!start&&!recover){
        pid=query({1,Child,0});
        if(pid<0||(pid>0&&query({1,Stop,pid})!=pid&&query({1,Child,0})!=0)) return false;
        struct stat st{};
        if(!stat("bypass.conf",&st)&&st.st_size){
            pid_t cleaner=fork();
            if(!cleaner){execl(daemonPath,daemonPath,"--tailnova-clear",nullptr);_exit(1);}
            int status;
            if(cleaner<0||waitpid(cleaner,&status,0)<0||status) return false;
        }
    }
    if(stop) return true;
    int port=configuredPort();
    if(port){
        Fd udp(socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0));
        sockaddr_in address{};
        address.sin_family=AF_INET;
        address.sin_port=htons(port);
        if(bind(udp,reinterpret_cast<sockaddr*>(&address),sizeof address)&&errno==EADDRINUSE) port=0;
    }
    return query({1,Start,port})>0;
}
int api(int count,const char*const* args,bool session=false){
    if(count<1||count>5) return 1;
#ifdef __ANDROID__
    if(!strcmp(args[0],"adb")&&count==2&&(!*args[1]||!strcmp(args[1],"5555"))){
        bool ok=!__system_property_set("persist.adb.tcp.port",args[1])&&
                !__system_property_set("service.adb.tcp.port",args[1])&&
                !__system_property_set("ctl.restart","adbd");
        puts(ok?"{\"ok\":true}":"{\"ok\":false,\"error\":\"adbd restart failed\"}");
        return 0;
    }
#endif
    const char* status[]={"status"};
    if(!strcmp(args[0],"service")){
        if(count!=2||(strcmp(args[1],"status")&&!lifecycle(args[1]))){
            puts("{\"ok\":false,\"error\":\"service-failed\"}");return 1;
        }
        args=status;count=1;
    }
    bool maintenance=!strcmp(args[0],"update")||!strcmp(args[0],"rollback")||
                     !strcmp(args[0],"scheduled")||!strcmp(args[0],"update-status");
    char adb[128]{};
#ifdef __ANDROID__
    __system_property_get("persist.adb.tcp.port",adb);
#endif
    constexpr sockaddr_un core{AF_UNIX,"/data/adb/tailscale/run/core.sock"};
    Fd fd(maintenance?-1:socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0));
    if(fd>=0&&!connect(fd,reinterpret_cast<const sockaddr*>(&core),sizeof core)&&root(fd)){
        constexpr char header[]="TN4 admin\nrunning";
        if(!copyAll(fd,header,sizeof header)||!copyAll(fd,adb,strlen(adb)+1)) return 1;
        for(int i=0;i<count;i++) if(!copyAll(fd,args[i],strlen(args[i])+1)) return 1;
        shutdown(fd,SHUT_WR);
        bool received=false;
        while(readable(fd,27000)){
            char buf[8192];
            ssize_t n=read(fd,buf,sizeof buf);
            if(!n) return received?0:1;
            if(n<0||!copyAll(1,buf,n)) return 1;
            received=true;
        }
        return 1;
    }
    int pid=maintenance?0:ensureGuard();
    char port[8];
    snprintf(port,sizeof port,"%d",configuredPort());
    setenv("TS_PORT",port,1);
    const char* cmd[10]={daemonPath,"--tailnova-admin",pid<0?"absent":pid?"running":"stopped",adb};
    for(int i=0;i<count;i++) cmd[4+i]=args[i];
    if(session){
        pid_t worker=fork();
        if(worker<0) return 1;
        if(worker>0){
            int result;
            return waitpid(worker,&result,0)==worker&&!result?0:1;
        }
    }
    execv(daemonPath,const_cast<char**>(cmd));
    return 1;
}
bool readAll(void* dest,size_t n){
    auto p=static_cast<char*>(dest);
    while(n){
        ssize_t count=read(0,p,n);
        if(count<0 && errno==EINTR) continue;
        if(count<=0) return false;
        p+=count;
        n-=count;
    }
    return true;
}
// One bounded request and one line of JSON per transaction. Never replay a mutation.
int session(){
    uint32_t length;
    while(readAll(&length,sizeof length)){
        size_t n=ntohl(length);
        char data[16000];
        if(!n||n>sizeof data||!readAll(data,n)||data[n-1]) return 1;
        const char* args[5];
        int count=0;
        for(size_t pos=0;pos<n;pos+=strlen(data+pos)+1){
            if(count==5) return 1;
            args[count++]=data+pos;
        }
        if(!strcmp(args[0],"report")||api(count,args,true))return 1;
        fflush(stdout);
    }
    return 0;
}
bool wanted() {
    char value[16]{};
    Fd f(open("run/daemon.wanted",O_RDONLY|O_CLOEXEC));
    if(f<0) return errno==ENOENT;
    return read(f,value,sizeof value-1)>0 && !strcmp(value,"running\n");
}
long now(){ timespec t{}; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec; }
int setting(const char* key,int def) {
    const char* v=getenv(key);
    return v && atoi(v)>0 ? atoi(v) : def;
}
// The probe shares the supervisor event loop.
int probeCore() {
    constexpr sockaddr_un core{AF_UNIX,"/data/adb/tailscale/run/core.sock"};
    Fd fd(socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0));
    if(connect(fd,reinterpret_cast<const sockaddr*>(&core),sizeof core) || !root(fd)) return -1;
    constexpr char query[]="TN4 health\n";
    if(send(fd,query,sizeof query-1,MSG_NOSIGNAL)!=sizeof query-1) return -1;
    int result=fd;
    fd.fd=-1;
    return result;
}
pid_t spawn(const char* path,const char* arg,const char* extra=nullptr) {
    pid_t parent=getpid();
    pid_t pid=fork();
    if(pid) return pid>0?pid:0;
    sigset_t empty;
    sigemptyset(&empty);
    sigprocmask(SIG_SETMASK,&empty,nullptr);
    if(!strcmp(path,daemonPath)) {
        if(prctl(PR_SET_PDEATHSIG,SIGTERM) || getppid()!=parent) _exit(126);
        int log=open("run/tailscaled.log",O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC,0600);
        if(log<0 || dup2(log,1)<0 || dup2(log,2)<0) _exit(126);
        execl(path,"tailscaled","-no-logs-no-support","-port",arg,nullptr);
    } else if(extra) execl(path,path,"api",arg,nullptr);
    else execl(path,path,"service",arg,nullptr);
    _exit(127);
}
bool ticket(int fd,int target) {
    epoll_event ev{};
    ev.events=EPOLLIN;
    ev.data.fd=target;
    return !epoll_ctl(fd,EPOLL_CTL_ADD,target,&ev);
}
bool waiting(const char* dir,bool nested=false) {
    DIR* list=opendir(dir);
    if(!list) return false;
    bool found=false;
    while(auto* entry=readdir(list)) {
        const char* name=entry->d_name;
        if(!strcmp(name,".") || !strcmp(name,"..")) continue;
        auto type=entry->d_type;
        if(type==DT_UNKNOWN) {
            struct stat st{};
            if(fstatat(dirfd(list),name,&st,AT_SYMLINK_NOFOLLOW)) continue;
            type=S_ISDIR(st.st_mode)?DT_DIR:S_ISREG(st.st_mode)?DT_REG:DT_UNKNOWN;
        }
        if(nested && type==DT_DIR) {
            char path[512];
            snprintf(path,sizeof path,"%s/%s",dir,name);
            found=waiting(path);
        } else if(type==DT_REG) {
            const char* suffix=strrchr(name,'.');
            found=!suffix || (strcmp(suffix,".partial") && strcmp(suffix,".deleted"));
        }
        if(found) break;
    }
    closedir(list);
    return found;
}
#ifdef __ANDROID__
// Wait on Bionic's property serial, including the initial creation of the key.
void waitForBoot(){
    const long until=now()+300;
    uint32_t serial=0;
    for(;;){
        const auto* prop=__system_property_find("sys.boot_completed");
        if(prop){
            struct State{uint32_t serial;bool ready;} state{};
            __system_property_read_callback(prop,[](void* ctx,const char*,const char* value,uint32_t version){
                *static_cast<State*>(ctx)={version,!strcmp(value,"1")};
            },&state);
            if(state.ready) return;
            serial=state.serial;
        }
        timespec left{until-now(),0};
        if(left.tv_sec<=0||!__system_property_wait(prop,serial,&serial,&left))return;
    }
}
#endif
int supervise(int ready) {
    setenv("TS_UPDATE_AUTO","true",0);
    if(FILE* config=fopen("runtime.conf","r")){
        char line[128];
        while(fgets(line,sizeof line,config)){
            line[strcspn(line,"\r\n")]=0;
            char* value=strchr(line,'=');
            if(!value)continue;
            *value++=0;
            if(!strcmp(line,"TS_UPDATE_AUTO")){
                if(!strcmp(value,"true")||!strcmp(value,"false"))setenv(line,value,1);
            }else if(*value>='1'&&*value<='9'&&strlen(value)<=3&&strspn(value,"0123456789")==strlen(value)){
                if((!strcmp(line,"TS_HEALTH_CYCLES")&&atoi(value)<=4)||
                   (!strcmp(line,"TS_UPDATE_INTERVAL_HOURS")&&atoi(value)<=168))setenv(line,value,1);
            }
        }
        fclose(config);
    }
    Fd lock(open("run/supervisor.lock",O_WRONLY|O_CREAT|O_CLOEXEC,0600));
    if(lock<0) return 1;
    if(flock(lock,LOCK_EX|LOCK_NB)) return errno==EWOULDBLOCK?0:1;
    struct stat logfile{};
    if(!fstat(1,&logfile)&&S_ISREG(logfile.st_mode)&&logfile.st_size>2*1024*1024)
        ftruncate(1,0);
    const char* mod=getenv("TS_MOD_DIR");
    const char* drop=getenv("TS_DROP_DIR");
    if(!mod || !drop) return 1;
    char disable[512];
    snprintf(disable,sizeof disable,"%s/disable",mod);
    sigset_t mask;
    sigemptyset(&mask);
    for(int sig : {SIGCHLD,SIGTERM,SIGINT}) sigaddset(&mask,sig);
    if(sigprocmask(SIG_BLOCK,&mask,nullptr)) return 1;
    Fd ep(epoll_create1(EPOLL_CLOEXEC)),timer(timerfd_create(CLOCK_MONOTONIC,TFD_CLOEXEC));
    Fd signals(signalfd(-1,&mask,SFD_CLOEXEC|SFD_NONBLOCK)),files(inotify_init1(IN_CLOEXEC|IN_NONBLOCK));
    Fd server(socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC|SOCK_NONBLOCK,0));
    if(!ticket(ep,timer)||!ticket(ep,signals)||!ticket(ep,files)||!ticket(ep,server)) return 1;
    constexpr auto changes=IN_CLOSE_WRITE|IN_MOVED_TO|IN_DELETE_SELF|IN_MOVE_SELF;
    int module=inotify_add_watch(files,mod,changes|IN_CREATE|IN_DELETE|IN_MOVED_FROM);
    int run=inotify_add_watch(files,"run",changes);
    if(module<0 && errno==ENOENT) {
        mod="/data/adb/modules_update/tailnova";
        snprintf(disable,sizeof disable,"%s/disable",mod);
        module=inotify_add_watch(files,mod,changes|IN_CREATE|IN_DELETE|IN_MOVED_FROM);
    }
    // Until a child is actually spawned, the daemon is not running. A
    // previous supervisor may have died without updating the status.
    moduleStatus(mod,false);
    if(module<0 || run<0) return 1;
    int direct=-1;
    sockaddr_un tmp=endpoint;
    // Keep the endpoint private and replace a stale socket atomically.
    snprintf(tmp.sun_path,sizeof tmp.sun_path,"run/guard.%d.sock",getpid());
    // The exclusive supervisor lock makes this per-PID staging name ours,
    // even after a crash and PID reuse. Never remove another live endpoint.
    if(unlink(tmp.sun_path) && errno!=ENOENT) return 1;
    if(bind(server,reinterpret_cast<sockaddr*>(&tmp),sizeof tmp) || listen(server,8) ||
       rename(tmp.sun_path,endpoint.sun_path)) { unlink(tmp.sun_path); return 1; }
    if(ready>=0){write(ready,"1",1);close(ready);}
    Fd stopping(-1);
    long force=0;
    pid_t child=0,control=0,update=0;
    bool disabled=access(disable,F_OK)==0,pending=false,pull=false,arrival=false;
    auto scanDeliveries=[&](){
        if(direct<0) direct=inotify_add_watch(files,drop,changes);
        if(waiting("files",true)) pending=pull=true;
        else if(waiting(drop)) pending=true;
    };
    const int interval=setting("TS_HEALTH_CYCLES",3)*30;
    long check=now()+interval,recover=now(),started=0;
    const long updateInterval=3600L*setting("TS_UPDATE_INTERVAL_HOURS",24);
    auto nextUpdate=[&](){
        Fd stamp(open("run/last_update_check",O_RDONLY|O_CLOEXEC));
        char data[24]{};
        if(stamp>=0 && read(stamp,data,sizeof data-1)>0) {
            long age=time(nullptr)-atol(data);
            if(age>=0 && age<updateInterval) return now()+updateInterval-age;
        }
        return now()+30;
    };
    long upgrade=nextUpdate();
    Fd probe(-1);
    char reply[32]{};
    size_t used=0;
    int delay=1,failures=0;
    auto finishProbe=[&](bool healthy){
        if(probe>=0) close(probe);
        probe.fd=-1;
        used=0;
        failures=healthy?0:failures+1;
        check=now()+(failures?30:interval);
        if(failures>=3 && !control && child && wanted() && access(disable,F_OK)) {
            control=spawn(service,"repair");
            failures=0;
            check=now()+600;
        }
    };
    const bool automatic=getenv("TS_UPDATE_AUTO") && !strcmp(getenv("TS_UPDATE_AUTO"),"true");
    for(;;) {
        long t=now();
        bool off=access(disable,F_OK)==0;
        if(off!=disabled && !control) {
            control=spawn(service,off?"stop":"start");
            if(control) disabled=off;
        }
        bool active=!off && wanted();
        long due=0;
        auto schedule=[&](long n){ if(!due || n<due) due=n; };
        if(stopping>=0 && child>0 && force) {
            if(t>=force) {
                // This is still our unreaped child, so its PID cannot have been reused.
                kill(child,SIGKILL);
                force=0;
            } else schedule(force);
        }
        if(active) {
            if(!child && !control && t>=recover) {
                control=spawn(service,"recover");
                recover=t+interval;
            }
            if(!child && !control) schedule(recover);
            if(child && t>=check) {
                if(probe>=0) finishProbe(false);
                else {
                    scanDeliveries();
                    probe.fd=probeCore();
                    if(probe<0 || !ticket(ep,probe)) finishProbe(false);
                    else check=t+8;
                }
            }
            if(child) schedule(check);
            if(pending && !control && child) {
                constexpr sockaddr_un core{AF_UNIX,"/data/adb/tailscale/run/core.sock"};
                Fd c(socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0));
                const char* cmd=arrival?"TN4 arrival\n":pull?"TN4 pull\n":"TN4 drain\n";
                if(!connect(c,reinterpret_cast<const sockaddr*>(&core),sizeof core)&&root(c)&&
                   send(c,cmd,strlen(cmd),MSG_NOSIGNAL)==ssize_t(strlen(cmd))) {
                    if(arrival) {
                        arrival=false;
                        pending=pull;
                    } else pending=pull=false;
                }
                else pending=false; // core.sock publication or the next health scan retries delivery.
            }
            if(automatic && !update) {
                if(t>=upgrade) {
                    update=spawn(service,"scheduled","api");
                    upgrade=t+3600;
                }
                schedule(upgrade);
            }
        } else {
            pending=pull=arrival=false;
            if(probe>=0) finishProbe(true);
        }
        itimerspec alarm{};
        alarm.it_value.tv_sec=due;
        if(timerfd_settime(timer,TFD_TIMER_ABSTIME,&alarm,nullptr)) return 1;
        epoll_event event{};
        if(epoll_wait(ep,&event,1,-1)<0) {
            if(errno==EINTR) continue;
            return 1;
        }
        int fd=event.data.fd;
        if(fd==probe) {
            ssize_t n=read(fd,reply+used,sizeof reply-1-used);
            if(n<0 && (errno==EINTR || errno==EAGAIN)) continue;
            if(n>0) used+=n;
            reply[used]=0;
            if(n>0 && used<sizeof reply-1 && !strchr(reply,'\n')) continue;
            // An unavailable netlink dump alone does not warrant a restart.
            finishProbe(!strcmp(reply,"ok\n") || !strcmp(reply,"inactive\n") ||
                        !strcmp(reply,"offline\n") || !strcmp(reply,"unknown\n"));
        } else if(fd==timer) {

            uint64_t count;
            read(timer,&count,sizeof count);
        } else if(fd==server) {
            Fd peer(accept4(server,nullptr,nullptr,SOCK_CLOEXEC|SOCK_NONBLOCK));
            Request req{};
            if(peer<0 || !root(peer) || !readable(peer,100) ||
               recv(peer,&req,sizeof req,MSG_TRUNC)!=sizeof req || req.version!=1) continue;
            if(req.op==Shutdown){
                if(child||control||update||wanted()) continue;
                int ok=1;
                send(peer,&ok,sizeof ok,MSG_NOSIGNAL);
                moduleStatus(mod,false);
                return 0;
            }
            if(req.op==Start && !child && req.port>=0 && req.port<=65535 && wanted() && access(disable,F_OK)) {
                char port[8];
                snprintf(port,sizeof port,"%d",req.port);
                setenv("TS_PORT",port,1);
                rename("run/tailscaled.log","run/tailscaled.log.bak");
                child=spawn(daemonPath,port);
                started=now();
                check=started+interval;
                if(child) {
                    scanDeliveries();
                    moduleStatus(mod,true);
                }
            }
            if(req.op==Stop) {
                if(stopping<0 && child>0 && req.port==child && !kill(child,SIGTERM)) {
                    stopping.fd=peer.fd;
                    peer.fd=-1;
                    force=now()+4;
                }
                continue;
            }
            if(req.op==Delivery) pending=pull=true;
            int reply=req.op==Ping?getpid():child;
            send(peer,&reply,sizeof reply,MSG_NOSIGNAL);
        } else if(fd==signals) {
            signalfd_siginfo sig{};
            while(read(signals,&sig,sizeof sig)==sizeof sig) {
                if(sig.ssi_signo!=SIGCHLD) {
                    moduleStatus(mod,false);
                    return 0;
                }
                int status;
                for(pid_t pid;(pid=waitpid(-1,&status,WNOHANG))>0;) {
                    if(pid==child) {
                        if(stopping>=0) {
                            send(stopping,&child,sizeof child,MSG_NOSIGNAL);
                            close(stopping);
                            stopping.fd=-1;
                            force=0;
                            delay=1;
                        }
                        finishProbe(true);
                        child=0;
                        moduleStatus(mod,false);
                        if(now()-started>60) delay=1;
                        recover=now()+delay;
                        if(delay<60) delay*=2;
                    } else if(pid==control) {
                        control=0;
                        if(status && !child) recover=now()+30;
                    } else if(pid==update) {
                        update=0;
                        long next=nextUpdate();
                        upgrade=next>now()+30?next:now()+3600;
                    }

                }
            }
        } else {
            alignas(inotify_event) char buf[8192];
            ssize_t n=read(files,buf,sizeof buf);
            for(ssize_t i=0;i<n;) {
                auto* ev=reinterpret_cast<inotify_event*>(buf+i);
                i+=sizeof(*ev)+ev->len;
                if(ev->mask&IN_Q_OVERFLOW) {
                    if(child) scanDeliveries();
                    continue;
                }
                if(ev->wd==run && ev->len && !strcmp(ev->name,"daemon.wanted")) recover=now()+1;
                if(child && ev->wd==run && ev->len && !strcmp(ev->name,"core.sock")) scanDeliveries();
                if(ev->wd==direct) {
                    if(ev->mask&(IN_IGNORED|IN_MOVE_SELF|IN_DELETE_SELF)) {
                        if(ev->mask&IN_MOVE_SELF) inotify_rm_watch(files,ev->wd);
                        direct=-1;
                    }
                    const char* ext=ev->len?strrchr(ev->name,'.'):nullptr;
                    if(ev->len && !(ev->mask&IN_ISDIR) && (!ext || strcmp(ext,".partial"))) {
                        pending=true;
                        arrival=true;
                    }
                }
            }
        }
    }
}
}
int main(int argc,char** argv) {
    if(getuid()!=0 || argc<2 || chdir("/data/adb/tailscale")) return 2;
    umask(077);
    const char* name=strrchr(argv[0],'/');
    name=name?name+1:argv[0];
    // Bionic uses Android's per-network DNS, unavailable to a CGO-free Go binary.
    if(!strcmp(name,"tn-guard") && !strcmp(argv[1],"resolve") && argc==3){
        addrinfo hints{},*list=nullptr;
        hints.ai_socktype=SOCK_STREAM;
        if(getaddrinfo(argv[2],nullptr,&hints,&list)) return 1;
        for(auto* a=list;a;a=a->ai_next){
            char ip[NI_MAXHOST];
            if(!getnameinfo(a->ai_addr,a->ai_addrlen,ip,sizeof ip,nullptr,0,NI_NUMERICHOST)) puts(ip);
        }
        freeaddrinfo(list);
        return 0;
    }
    if(!strcmp(name,"tn-guard") && strcmp(argv[1],"session")&&strcmp(argv[1],"serve")&&strcmp(argv[1],"boot")&&strcmp(argv[1],"api")&&strcmp(argv[1],"service"))
        return client(argc,argv);
    mkdir("run",0700);mkdir("tmp",0700);
    setenv("HOME","/data/adb/tailscale/",1);
    setenv("TMPDIR","/data/adb/tailscale/tmp",1);
    setenv("TS_MOD_DIR","/data/adb/modules/tailnova",0);
    setenv("TS_DROP_DIR","/data/adb/tailscale/incoming",0);
    if(!strcmp(name,"tailscaled.update")){
        const char* op=!strcmp(argv[1],"run")?"update":!strcmp(argv[1],"rollback")?"rollback":
                       !strcmp(argv[1],"check")?"update-check":!strcmp(argv[1],"status")?"update-status":nullptr;
        if(!op)return 1;
        return api(1,&op);
    }
    if(!strcmp(name,"tailscaled.service")){
        if(!strcmp(argv[1],"status")){
            const char* report[]={"report",argc>2?argv[2]:"summary"};
            return api(2,report);
        }
        if(!strcmp(argv[1],"log")){
            if(argc>2&&!strcmp(argv[2],"service")) execl("/system/bin/tail","tail","-n","120","run/runs.log",nullptr);
            else execl("/system/bin/tail","tail","-f","run/tailscaled.log",nullptr);
            return 1;
        }
        if(!strcmp(argv[1],"help")){puts("start | stop | restart | status [summary|peer|exit-node|all] | log [daemon|service]");return 0;}
        return lifecycle(argv[1])?0:1;
    }
    if(!strcmp(argv[1],"session"))return session()?2:0;
    if(!strcmp(argv[1],"api")) return api(argc-2,argv+2);
    if(!strcmp(argv[1],"service") && argc==3){
        if(strcmp(argv[2],"shutdown")) return lifecycle(argv[2])?0:1;
        Fd update(open("run/update.lock",O_CREAT|O_WRONLY|O_CLOEXEC,0600));
        Fd owner(open("run/supervisor.lock",O_CREAT|O_WRONLY|O_CLOEXEC,0600));
        if(update<0||owner<0||flock(update,LOCK_EX|LOCK_NB)) return 1;
        if(!flock(owner,LOCK_EX|LOCK_NB)) return 0;
        if(!lifecycle("stop")||query({1,Shutdown,0})!=1) return 1;
        alarm(10);
        return flock(owner,LOCK_EX)?1:0;
    }
#ifdef __ANDROID__
    if(!strcmp(argv[1],"boot")){
        signal(SIGHUP,SIG_IGN);
        waitForBoot();
        return supervise();
    }
#endif
    if(!strcmp(argv[1],"serve")) return supervise();
    return client(argc,argv);
}
