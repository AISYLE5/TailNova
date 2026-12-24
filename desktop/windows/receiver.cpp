// SPDX-License-Identifier: BSD-3-Clause
#include "receiver.hpp"
#include <iphlpapi.h>
#include "transport.hpp"

namespace tn {
namespace {
void CALLBACK changed(void* event,PMIB_UNICASTIPADDRESS_ROW,MIB_NOTIFICATION_TYPE) {
    SetEvent(event);
}
}

ClipboardListener::ClipboardListener(std::function<bool()> session):available(std::move(session)) {
    require(changes && incoming && !NotifyUnicastIpAddressChange(AF_INET,changed,changes,FALSE,&subscription));
}
ClipboardListener::~ClipboardListener() {
    CancelMibChangeNotify2(subscription);
    if (server!=INVALID_SOCKET) closesocket(server);
}
DWORD ClipboardListener::timeout() const {
    auto now=GetTickCount64();
    return !retry?INFINITE:retry<=now?0:DWORD(retry-now);
}
void ClipboardListener::dispatch(bool rebind,HWND owner,ClipboardSink sink) {
    const bool finished=!rebind&&bool(client);
    if(finished)client.close();
    try {
        // Locking is not disconnecting. Only the active, registered desktop
        // may listen on this machine-wide port, even while that desktop is locked.
        if(!available()){
            if(server!=INVALID_SOCKET)closesocket(std::exchange(server,INVALID_SOCKET));
            ResetEvent(incoming);pending->clear();local={};backend=Backend::Unavailable;retry=0;return;
        }
        if(rebind){
            retry=0;
            auto current=activeBackend();
            auto adapter=tailAdapter();
            bool changed=current!=backend;
            if(changed){backend=current;pending->clear();}
            // Desktop lock/unlock alone does not interrupt an existing listener.
            if(changed||adapter!=local||server==INVALID_SOCKET){
                if(server!=INVALID_SOCKET)closesocket(std::exchange(server,INVALID_SOCKET));
                ResetEvent(incoming);local=std::move(adapter);
                if(local.index){
                    Socket listener(socket(AF_INET,SOCK_STREAM,IPPROTO_TCP));
                    bindSocket(listener.fd,local,clipPort);
                    require(!WSAEventSelect(listener.fd,incoming,FD_ACCEPT|FD_CLOSE)&&!listen(listener.fd,listenerBacklog));
                    server=std::exchange(listener.fd,INVALID_SOCKET);
                }
            }
        }
        // Re-use the receiver worker lane for the one deferred write. This
        // serializes it with live arrivals and keeps the tray responsive.
        if(rebind||finished){
            if(!client&&unlocked()){
                if(auto message=pending->take()){
                    client=worker([message=std::move(*message),owner,sink,pending=pending,allowed=available]() mutable {
                        if(!allowed()||!ownsClipboard(message))return;
                        if(!unlocked()){pending->put(std::move(message));return;}
                        try{sink(owner,wide(message.text));}
                        catch(...){if(allowed()&&!unlocked())pending->put(std::move(message));}
                    });
                }
            }
            return;
        }
        if(server==INVALID_SOCKET)return;
        WSANETWORKEVENTS flags{};
        require(!WSAEnumNetworkEvents(server,incoming,&flags)&&!(flags.lNetworkEvents&FD_CLOSE)
            &&(flags.lNetworkEvents&FD_ACCEPT)&&!flags.iErrorCode[FD_ACCEPT_BIT]);
        sockaddr_in src{};
        int len=sizeof src;
        SOCKET fd=accept(server,reinterpret_cast<sockaddr*>(&src),&len);
        if(fd==INVALID_SOCKET&&WSAGetLastError()==WSAEWOULDBLOCK)return;
        auto connection=std::make_unique<Socket>(fd);
        char ip[INET_ADDRSTRLEN];
        require(!WSAEventSelect(fd,nullptr,0)&&InetNtopA(AF_INET,&src.sin_addr,ip,sizeof ip));
        client=worker([conn=std::move(connection),binding=local,remote=string(ip),owner,sink,
                       allowed=available,pending=pending]{
            receiveText(conn->fd,binding,remote,[&](ClipboardMessage message){
                if(!allowed())return ClipReceipt::Rejected;
                if(unlocked()){
                    try{
                        sink(owner,wide(message.text));
                        pending->clear();
                        return ClipReceipt::Written;
                    }catch(...){if(!allowed()||unlocked())return ClipReceipt::Rejected;}
                }
                pending->put(std::move(message));
                return ClipReceipt::Accepted;
            },allowed);
        });
    }catch(...){
        if(server!=INVALID_SOCKET)closesocket(std::exchange(server,INVALID_SOCKET));
        ResetEvent(incoming);
        retry=nowMs()+listenerRetryMs;
    }
}

}
