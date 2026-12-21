// SPDX-License-Identifier: BSD-3-Clause
// One owner for the daemon. All service transitions still take service.lock.
#include <dirent.h>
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
constexpr char service[]="scripts/tailscaled.service";
enum Op { Ping, Start, Child, Delivery, Stop };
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
        if(n<=0) return false;
        len-=n;
        data+=n;
    }
    return true;
}
// Fixed protocol only. Keep the APK's stdin open for the duration of a watch.
int relay(const char* op) {
    constexpr sockaddr_un core{AF_UNIX,"/data/adb/tailscale/run/core.sock"};
    Fd fd(socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0));
    if(connect(fd,reinterpret_cast<const sockaddr*>(&core),sizeof core) || !root(fd)) return 1;
    if(!copyAll(fd,"TN3 ",4) || !copyAll(fd,op,strlen(op)) || !copyAll(fd,"\n",1)) return 1;
    pollfd fds[]={{fd,POLLIN,0},{0,POLLIN,0}};
    char data[32768];
    const bool watch=!strcmp(op,"watch");
    int timeout=!strcmp(op,"file")?-1:
        (!strcmp(op,"enqueue") || !strcmp(op,"status"))?115000:
        !strcmp(op,"account")?24000:10000;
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
int client(int argc,char** argv) {
    for(const char* op : {"watch","file","enqueue","status","snapshot","health","policy","account"})
        if(!strcmp(argv[1],op)) return relay(op);
    Fd s(socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0));
    if(connect(s,reinterpret_cast<const sockaddr*>(&endpoint),sizeof endpoint) || !root(s)) return 1;
    Request req{1,Ping,0};
    if(!strcmp(argv[1],"start") && argc==3) req={1,Start,atoi(argv[2])};
    else if(!strcmp(argv[1],"child")) req.op=Child;
    else if(!strcmp(argv[1],"stop") && argc==3) req={1,Stop,atoi(argv[2])};
    else if(strcmp(argv[1],"ping")) return 1;
    int pid=0;
    if(send(s,&req,sizeof req,MSG_NOSIGNAL)!=sizeof req || !readable(s,req.op==Stop?7000:2000) ||
       recv(s,&pid,sizeof pid,0)!=sizeof pid || pid<=0) return 1;
    if(req.op!=Ping) printf("%d\n",pid);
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
    constexpr char query[]="TN3 health\n";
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
    } else execl(path,path,arg,extra,nullptr);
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
int supervise() {
    Fd lock(open("run/supervisor.lock",O_WRONLY|O_CREAT|O_CLOEXEC,0600));
    if(lock<0) return 1;
    if(flock(lock,LOCK_EX|LOCK_NB)) return errno==EWOULDBLOCK?0:1;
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
    if(module<0 || run<0) return 1;
    mkdir("inbox",0700);
    int inbox=-1,direct=-1;
    sockaddr_un tmp=endpoint;
    // Keep the endpoint private and replace a stale socket atomically.
    snprintf(tmp.sun_path,sizeof tmp.sun_path,"run/guard.%d.sock",getpid());
    if(bind(server,reinterpret_cast<sockaddr*>(&tmp),sizeof tmp) || listen(server,8) ||
       rename(tmp.sun_path,endpoint.sun_path)) return 1;
    {
        Fd pidfile(open("run/guard.pid",O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0600));
        if(pidfile<0 || dprintf(pidfile,"%d\n",getpid())<0) return 1;
    }
    Fd stopping(-1);
    long force=0;
    pid_t child=0,control=0,delivery=0,update=0;
    bool disabled=access(disable,F_OK)==0,pending=false,pull=false;
    auto scanDeliveries=[&](){
        if(inbox<0) inbox=inotify_add_watch(files,"inbox",changes);
        if(direct<0) direct=inotify_add_watch(files,drop,changes);
        if(waiting("files",true)) pending=pull=true;
        else if(waiting("inbox") || waiting(drop)) pending=true;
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
            if(pending && !delivery && !control && child) {
                delivery=spawn("scripts/tailscaled.receive",pull?"pull":"event");
                if(delivery) pending=pull=false;
            }
            if(automatic && !update) {
                if(t>=upgrade) {
                    update=spawn("scripts/tailscaled.update","run","--scheduled");
                    upgrade=t+3600;
                }
                schedule(upgrade);
            }
        } else {
            pending=pull=false;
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
            if(req.op==Start && !child && req.port>=0 && req.port<=65535 && wanted() && access(disable,F_OK)) {
                char port[8];
                snprintf(port,sizeof port,"%d",req.port);
                child=spawn(daemonPath,port);
                started=now();
                check=started+interval;
                if(child) scanDeliveries();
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
                if(sig.ssi_signo!=SIGCHLD) return 0;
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
                        if(now()-started>60) delay=1;
                        recover=now()+delay;
                        if(delay<60) delay*=2;
                    } else if(pid==control) {
                        control=0;
                        if(status && !child) recover=now()+30;
                    } else if(pid==delivery) delivery=0;
                    else if(pid==update) {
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
                if(ev->wd==direct || ev->wd==inbox) {
                    if(ev->mask&(IN_IGNORED|IN_MOVE_SELF|IN_DELETE_SELF)) {
                        if(ev->mask&IN_MOVE_SELF) inotify_rm_watch(files,ev->wd);
                        if(ev->wd==direct) direct=-1;
                        else inbox=-1;
                    }
                    const char* ext=ev->len?strrchr(ev->name,'.'):nullptr;
                    if(ev->len && !(ev->mask&IN_ISDIR) && (!ext || strcmp(ext,".partial"))) pending=true;
                }
            }
        }
    }
}
}
int main(int argc,char** argv) {
    if(getuid()!=0 || argc<2 || chdir("/data/adb/tailscale")) return 1;
    umask(077);
    if(strcmp(argv[1],"serve")) return client(argc,argv);
    return supervise();
}
