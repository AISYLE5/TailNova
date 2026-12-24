// SPDX-License-Identifier: BSD-3-Clause
#include "../common/protocol.hpp"
#include <sys/un.h>
#include "process.hpp"
#include "../common/progress.hpp"

namespace tn {

namespace {
Fd openLocal(bool official,Deadline until){
    require(!stopped() && nowMs() < until, "Tailscale 请求超时。");
    Fd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    require(bool(fd), "无法连接 Tailscale 服务，请确认TailNova 核心服务已启动并登录。");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const auto mode=official?Backend::Official:Backend::Private;
    require(activeBackend()==mode, "Tailscale service is transitioning or unavailable.");
    string path = mode == Backend::Official ? "/run/tailscale/tailscaled.sock" : "/run/tailnova-core/tailscaled.sock";
    require(path.size() < sizeof address.sun_path, "Tailscale 套接字路径过长。");
    memcpy(address.sun_path, path.data(), path.size());
    Stream io(fd.get(), until);
    io.connectTo(reinterpret_cast<const sockaddr*>(&address), sizeof address);
    return fd;
}
}
string localRequest(bool official,string_view request,Deadline until) {
    const auto mode=official?Backend::Official:Backend::Private;
    auto fd=openLocal(official,until);
    Stream io(fd.get(),until);
    io.sendAll(request);
    auto body=readLocalBody([&](char* buffer, int size) { return io.read(buffer, size); });
    require(activeBackend() == mode);
    return body;
}
void watchOutgoing(bool official,WatchCancel cancel,const OutgoingConsumer& consume){
    auto until=nowMs()+2000;
    auto fd=openLocal(official,until);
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
Network localStatus(int64_t until) {
    const auto mode=activeBackend();require(mode!=Backend::Unavailable);
    auto net=parseStatus(localRequest(mode==Backend::Official,statusRequest,until));
    net.official=mode==Backend::Official;return net;
}
void runNetworkSet(bool official,const string& identity,const string& flag){
    const auto mode=official?Backend::Official:Backend::Private;
    auto check=[&]{auto net=status();require(net.official==official&&net.identity==identity&&net.hasAccount,
        tr("内核或账号已切换，请刷新重试。","Backend or account changed. Refresh and try again."));};
    const string exe=official?officialClient:cli();
    auto run=[&](bool elevated,string& output){
        require(activeBackend()==mode);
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
    require(code==0,tr("Tailscale 未应用设置，请检查系统授权和设置冲突。","Tailscale did not apply the setting. Check authorization and conflicting settings."));
    require(activeBackend()==mode);
}

} // namespace tn
