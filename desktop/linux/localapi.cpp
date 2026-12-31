// SPDX-License-Identifier: BSD-3-Clause
#include "../common/protocol.hpp"
#include <sys/un.h>
#include <sys/stat.h>
#include "process.hpp"
#include "../common/progress.hpp"
#include "../common/local_http.hpp"
#include "../common/status-events.hpp"

namespace tn {

namespace {
Fd openLocal(Deadline until,WatchCancel cancel=noLocalCancel){
    require(!stopped() && nowMs() < until, "Tailscale 请求超时。");
    Fd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    require(bool(fd), "无法连接 Tailscale 服务，请确认TailNova 核心服务已启动并登录。");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    // The root-owned non-writable runtime directory and kernel peer credentials
    // authenticate each actual LocalAPI connection; no systemd RPC per read.
    struct stat dir{},endpoint{};
    string path="/run/tailnova-core/tailscaled.sock";
    require(!lstat("/run/tailnova-core",&dir)&&S_ISDIR(dir.st_mode)&&dir.st_uid==0&&!(dir.st_mode&0022)&&
            !lstat(path.c_str(),&endpoint)&&S_ISSOCK(endpoint.st_mode)&&endpoint.st_uid==0);

    require(path.size() < sizeof address.sun_path, "Tailscale 套接字路径过长。");
    memcpy(address.sun_path, path.data(), path.size());
    if(::connect(fd.get(),reinterpret_cast<const sockaddr*>(&address),sizeof address)!=0){
        require(connecting());waitFd(fd.get(),POLLOUT,until,cancel);
        int error=0;socklen_t size=sizeof error;
        require(!getsockopt(fd.get(),SOL_SOCKET,SO_ERROR,&error,&size)&&!error);
    }
    struct ucred credentials{};socklen_t credentialSize=sizeof credentials;
    require(!getsockopt(fd.get(),SOL_SOCKET,SO_PEERCRED,&credentials,&credentialSize)&&credentialSize==sizeof credentials&&credentials.uid==0&&credentials.pid>0);
    return fd;
}
}
void localExchange(string_view request,Deadline until,WatchCancel cancel,
                   unsigned expected,const LocalProducer& produce,const LocalSink& consume,
                   std::optional<uint64_t> length){
    ExchangeDeadline clock{until,bool(produce)||length.has_value()};
    auto fd=openLocal(clock.next(nowMs(),true),cancel);
    auto write=[&](string_view data){
        while(!data.empty()){
            waitFd(fd.get(),POLLOUT,clock.next(nowMs()),cancel);
            auto n=::send(fd.get(),data.data(),std::min<size_t>(data.size(),65536),MSG_NOSIGNAL);
            if(n<0&&wouldBlock())continue;
            require(n>0);data.remove_prefix(size_t(n));
        }
    };
    write(request);if(produce)produce(write);
    readLocalResponse([&](char* data,size_t size)->size_t{
        for(;;){
            waitFd(fd.get(),POLLIN,clock.next(nowMs()),cancel);
            auto n=::recv(fd.get(),data,size,0);
            if(n<0&&wouldBlock())continue;
            require(n>=0);return size_t(n);
        }
    },expected,consume,length);
}
void watchOutgoing(WatchCancel cancel,const OutgoingConsumer& consume){
    auto until=nowMs()+2000;
    auto fd=openLocal(until,cancel);
    Stream io(fd.get(),until);io.sendAll(outgoingWatchRequest);
    readOutgoingWatch([&](char* data,int size)->size_t{
        for(;;){
            pollfd fds[]={{fd.get(),POLLIN,0},{cancel,POLLIN,0},{stopFd(),POLLIN,0}};
            int n=::poll(fds,3,-1);
            if(n<0&&errno==EINTR)continue;
            require(n>0);
            if(fds[1].revents||fds[2].revents)return 0;
            require(fds[0].revents&(POLLIN|POLLHUP));
            auto count=::recv(fd.get(),data,size,0);
            if(count<0&&wouldBlock())continue;
            require(count>=0);return size_t(count);
        }
    },consume);
}
void watchStatus(int cancel,const std::function<void(StatusEvent,bool)>& changed){
    bool connected=false;
    {
        auto until=nowMs()+5000;auto fd=openLocal(until,cancel);
        string_view wire=statusWatchRequest;
        while(!wire.empty()){
            waitFd(fd.get(),POLLOUT,until,cancel);
            auto n=::send(fd.get(),wire.data(),wire.size(),MSG_NOSIGNAL);
            if(n<0&&wouldBlock())continue;
            require(n>0);wire.remove_prefix(size_t(n));
        }
        readLocalNotifications([&](char* data,size_t size)->size_t{
            for(;;){
                waitFd(fd.get(),POLLIN,connected?0:until,cancel);
                auto n=::recv(fd.get(),data,size,0);
                if(n<0&&wouldBlock())continue;
                require(n>=0);return size_t(n);
            }
        },[&](string_view raw){
            if(!connected){connected=true;changed(StatusEvent::Current,true);}
            else {
                auto notice=receiverNotification(raw);
                if(notice.status)changed(notice.session?StatusEvent::Session:StatusEvent::Changed,notice.shares);
            }
        });
    }
}
#include "../common/local-status.inc"
namespace {
void boundMutation(string request,const string& account,const string& session,vector<string> args){
    try{(void)localRequest(request,nowMs()+10000);return;}
    catch(const LocalStatusError& e){if(e.status!=403)throw;}
    auto current=identityStatus();
    require(current.protocol==tailnovaProtocol&&current.identity==account&&current.session==session);
    args.insert(args.begin(),{"--disable-internal-agent",cli()});
    auto child=spawn("/usr/bin/pkexec",args,false,false);
    require(child.wait(-1,nowMs()+120000,[](string_view){})==0,tr("操作未完成。","Operation not completed."));
}
}
void runBoundLogout(const string& account,const string& session){
    require(validPeerKey(account)&&validSession(session));
    auto body="{\"account\":\""+account+"\",\"session\":\""+session+"\"}";
    boundMutation(localHttpRequest("POST","/localapi/v0/tailnova-logout",body),account,session,
        {"tailnova-logout",account,session});
}
void runBoundPreference(const string& account,const string& session,const string& key,const string& value){
    boundMutation(localHttpRequest("POST","/localapi/v0/tailnova-prefs",preferenceBody(account,session,key,value)),account,session,
        {"tailnova-pref",account,session,key,value});
}
void runNetworkSet(const string& identity,const string& flag){
    auto check=[&]{auto net=identityStatus();require(net.identity==identity&&net.hasAccount,
        tr("内核或账号已切换，请刷新重试。","Backend or account changed. Refresh and try again."));};
    const string exe=cli();
    auto run=[&](bool elevated,string& output){
        require(activeBackend()==Backend::Private);
        auto child=elevated?spawn("/usr/bin/pkexec",{"--disable-internal-agent",exe,"set",flag},false,false):
                            spawn(exe,{"set",flag},false,false);
        return child.wait(-1,nowMs()+(elevated?120000:30000),[&](string_view text){
            if(output.size()<4096)output.append(text.substr(0,4096-output.size()));
        });
    };
    string output;
    auto code=run(false,output);
    // Retry only an explicit permission rejection, never an uncertain write.
    // The exact upstream CLI and single validated flag are the only elevated action.
    if(code&&(output.find("Access denied:")!=string::npos||output.find("prefs write access denied")!=string::npos||
              output.find("checkprefs access denied")!=string::npos)){
        check();output.clear();code=run(true,output);
    }
    require(code==0,!output.empty()&&validUtf8(output)?output:tr("Tailscale 未应用设置，请检查系统授权和设置冲突。","Tailscale did not apply the setting. Check authorization and conflicting settings."));
    require(activeBackend()==Backend::Private);
}

} // namespace tn
