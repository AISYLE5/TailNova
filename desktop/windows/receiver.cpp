// SPDX-License-Identifier: BSD-3-Clause
#include "receiver.hpp"
#include <iphlpapi.h>
#include <algorithm>
#include "transport.hpp"

namespace tn {
namespace {
void CALLBACK changed(void* event,PMIB_UNICASTIPADDRESS_ROW,MIB_NOTIFICATION_TYPE) {
    SetEvent(event);
}
}

ClipboardListener::ClipboardListener(std::function<bool()> session):available(std::move(session)) {
    require(changes && incoming && *completed && !NotifyUnicastIpAddressChange(AF_INET,changed,changes,FALSE,&subscription));
}
ClipboardListener::~ClipboardListener() {
    CancelMibChangeNotify2(subscription);
    if (server!=INVALID_SOCKET) closesocket(server);
    interrupt();
    for(auto& [fd,c]:clients)if(c.thread)WaitForSingleObject(c.thread,2500);
}
DWORD ClipboardListener::timeout() const {
    auto now=GetTickCount64();
    return !retry?INFINITE:retry<=now?0:DWORD(retry-now);
}
void ClipboardListener::deferRetry(){
    retry=nowMs()+retryDelay;retryDelay=std::min<DWORD>(retryDelay*2,listenerRetryMs);
}
void ClipboardListener::reap(){
    ResetEvent(completed->h);
    for(auto it=clients.begin();it!=clients.end();){
        if(it->second.finished->load())it=clients.erase(it);else ++it;
    }
    if(client&&WaitForSingleObject(client,0)==WAIT_OBJECT_0)client.close();
}
void ClipboardListener::interrupt(){
    ++*generation;
    for(auto& [fd,c]:clients)shutdown(fd,SD_BOTH);
}
void ClipboardListener::dispatch(bool rebind,HWND owner,ClipboardSink sink) {
    reap();
    try {
        // Locking is not disconnecting. Only the active, registered desktop
        // may listen on this machine-wide port, even while that desktop is locked.
        if(!available()){
            if(server!=INVALID_SOCKET)closesocket(std::exchange(server,INVALID_SOCKET));
            ResetEvent(incoming);pending->clear();interrupt();local={};backend=Backend::Unavailable;clearRetry();return;
        }
        if(rebind){
            auto current=cachedBackend();
            auto adapter=current==Backend::Unavailable?Adapter{}:tailAdapter();
            bool changed=current!=backend;
            if(changed){backend=current;pending->clear();interrupt();}
            // Desktop lock/unlock alone does not interrupt an existing listener.
            if(changed||adapter!=local||server==INVALID_SOCKET){
                if(adapter!=local)interrupt();
                if(server!=INVALID_SOCKET)closesocket(std::exchange(server,INVALID_SOCKET));
                ResetEvent(incoming);local=std::move(adapter);
                if(local.index){
                    Socket listener(socket(AF_INET,SOCK_STREAM,IPPROTO_TCP));
                    bindSocket(listener.fd,local,clipPort);
                    require(!WSAEventSelect(listener.fd,incoming,FD_ACCEPT|FD_CLOSE)&&!listen(listener.fd,listenerBacklog));
                    server=std::exchange(listener.fd,INVALID_SOCKET);
                }
            }
            // A service or adapter can become ready after the initiating
            // event. Retry only while an active desktop lacks a listener.
            if(server==INVALID_SOCKET)deferRetry();else clearRetry();
        }
        // Re-use the receiver worker lane for the one deferred write. This
        // serializes it with live arrivals and keeps the tray responsive.
        if(rebind){
            if(!client&&unlocked()&&pending->has()){
                client=worker([owner,sink,pending=pending,allowed=available,lock=commitLock,epoch=generation]() {
                    std::lock_guard guard(*lock);
                    if(!allowed()||!unlocked())return;
                    auto seq=epoch->load();auto message=pending->take();
                    if(!message||!ownsClipboard(*message)||epoch->load()!=seq)return;
                    if(!unlocked()){pending->put(std::move(*message));return;}
                    try{sink(owner,wide(message->text));}
                    catch(...){if(allowed()&&!unlocked())pending->put(std::move(*message));}
                });
            }
            return;
        }
        if(server==INVALID_SOCKET||clients.size()>=clipboardClientLimit)return;
        WSANETWORKEVENTS flags{};
        require(!WSAEnumNetworkEvents(server,incoming,&flags)&&!(flags.lNetworkEvents&FD_CLOSE));
        if(!(flags.lNetworkEvents&FD_ACCEPT))return;
        require(!flags.iErrorCode[FD_ACCEPT_BIT]);
        sockaddr_in src{};
        int len=sizeof src;
        SOCKET fd=accept(server,reinterpret_cast<sockaddr*>(&src),&len);
        if(fd==INVALID_SOCKET&&WSAGetLastError()==WSAEWOULDBLOCK)return;
        auto connection=std::make_shared<Socket>(fd);
        char ip[INET_ADDRSTRLEN]{};
        require(!WSAEventSelect(fd,nullptr,0)&&InetNtopA(AF_INET,&src.sin_addr,ip,sizeof ip));
        in_addr parsed{},localIP{};
        if(!parseIp(ip,parsed)||!parseIp(local.ip,localIP)||(tailnetAddress(ntohl(localIP.s_addr))&&!tailnetAddress(ntohl(parsed.s_addr)))||local.ip==ip||
           std::any_of(clients.begin(),clients.end(),[&](auto& pair){return pair.second.remote==ip;}))return;
        auto done=std::make_shared<std::atomic_bool>(false);
        auto thread=worker([conn=connection,binding=local,remote=string(ip),owner,sink,
                       allowed=available,pending=pending,lock=commitLock,epoch=generation,
                       done,signal=completed]{
            Finally finish{[&]{done->store(true);SetEvent(signal->h);}};
            receiveText(conn->fd,binding,remote,[&](ClipboardMessage message){
                std::lock_guard guard(*lock);
                if(!allowed()||!ownsClipboard(message))return ClipReceipt::Rejected;
                ++*epoch;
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
        clients.emplace(fd,Receive{std::move(connection),std::move(thread),std::move(done),ip});
    }catch(...){
        if(server!=INVALID_SOCKET)closesocket(std::exchange(server,INVALID_SOCKET));
        ResetEvent(incoming);
        deferRetry();
    }
}

}
