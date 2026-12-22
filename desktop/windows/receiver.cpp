// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <iphlpapi.h>
#include "../common/protocol.hpp"

namespace tn {
namespace {
struct Socket {
    SOCKET fd;
    explicit Socket(SOCKET s):fd(s) { require(fd!=INVALID_SOCKET); }
    Socket(const Socket&)=delete;
    ~Socket() { if (fd!=INVALID_SOCKET) closesocket(fd); }
};

void CALLBACK changed(void* event,PMIB_UNICASTIPADDRESS_ROW,MIB_NOTIFICATION_TYPE) {
    SetEvent(event);
}
}

Stream::Stream(SocketId socket, Deadline deadline) : fd(socket), until(deadline) {
    u_long nonblock=1;
    require(!ioctlsocket(fd,FIONBIO,&nonblock));
}
void Stream::wait(short events) {
    auto now=GetTickCount64();
    require(!stopped() && now<until);
    WSAPOLLFD poll{fd,events,0};
    require(WSAPoll(&poll,1,int(until-now))==1 && (poll.revents&events) && !stopped());
}
void sendConnected(const Adapter& local, const Peer& peer, const string& text, Deadline until) {
    Socket client(socket(AF_INET,SOCK_STREAM,IPPROTO_TCP));
    bindSocket(client.fd,local,0);
    Stream(client.fd, until).sendClipboard(peer, text);
}

Listener::Listener() {
    require(changes && incoming && !NotifyUnicastIpAddressChange(AF_INET,changed,changes,FALSE,&subscription));
}
Listener::~Listener() {
    CancelMibChangeNotify2(subscription);
    if (server!=INVALID_SOCKET) closesocket(server);
}
DWORD Listener::timeout() const {
    auto now=GetTickCount64();
    return !retry?INFINITE:retry<=now?0:DWORD(retry-now);
}
void Listener::dispatch(bool rebind,HWND owner,ClipboardSink sink) {
    if (!rebind && client) {
        client.close();
        return;
    }
    try {
        if (rebind) {
            retry=0;
            if (server!=INVALID_SOCKET) closesocket(std::exchange(server,INVALID_SOCKET));
            ResetEvent(incoming);
            // The port is machine-wide, while each desktop has its own receiver.
            if (locked) return;
            local=tailAdapter();
            if (!local.index) return;
            Socket listener(socket(AF_INET,SOCK_STREAM,IPPROTO_TCP));
            bindSocket(listener.fd,local,clipPort);
            require(!WSAEventSelect(listener.fd,incoming,FD_ACCEPT|FD_CLOSE) && !listen(listener.fd,listenerBacklog));
            server=std::exchange(listener.fd,INVALID_SOCKET);
            return;
        }
        WSANETWORKEVENTS flags{};
        require(!WSAEnumNetworkEvents(server,incoming,&flags) && !(flags.lNetworkEvents&FD_CLOSE)
            && (flags.lNetworkEvents&FD_ACCEPT) && !flags.iErrorCode[FD_ACCEPT_BIT]);
        sockaddr_in src{};
        int len=sizeof src;
        SOCKET fd=accept(server,reinterpret_cast<sockaddr*>(&src),&len);
        if (fd==INVALID_SOCKET && WSAGetLastError()==WSAEWOULDBLOCK) return;
        auto connection=std::make_unique<Socket>(fd);
        char ip[INET_ADDRSTRLEN];
        require(!WSAEventSelect(fd,nullptr,0) && InetNtopA(AF_INET,&src.sin_addr,ip,sizeof ip));
        // Preserve ordering and backpressure. Wait on the worker instead of FD_ACCEPT until done.
        client=worker([conn=std::move(connection),binding=local,remote=string(ip),owner,sink]{
            receiveText(conn->fd,binding,remote,[&](const string& text) {
                sink(owner,wide(text));
                return true;
            });
        });
    } catch (...) {
        if (server!=INVALID_SOCKET) closesocket(std::exchange(server,INVALID_SOCKET));
        ResetEvent(incoming);
        retry=nowMs()+listenerRetryMs;
    }
}
}
