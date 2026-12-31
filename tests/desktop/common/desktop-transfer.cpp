// SPDX-License-Identifier: BSD-3-Clause
// Real desktop sockets and protocol, with loopback peers and an in-memory clipboard.
#include "../../../desktop/common/protocol.hpp"
#include "../../../desktop/common/progress.hpp"
#include "../../../desktop/common/jobs.hpp"
#include "mock-daemon.hpp"
#include <cstdio>
#include <future>
#ifdef _WIN32
#include <iphlpapi.h>
#endif

namespace tn {
thread_local bool receiving = false;
thread_local unsigned receiverIndex=2;
std::atomic_bool revokePeer=false;
#ifdef _WIN32
std::atomic_bool locked = false;
HANDLE stopping = nullptr;
bool unlocked() { return !stopped() && !locked; }
#else
string cli() { throw Error{}; }
#endif

Adapter tailAdapter() {
    uint32_t index = 1;
#ifdef _WIN32
    ULONG loopback = 0;
    require(GetBestInterface(htonl(INADDR_LOOPBACK), &loopback) == NO_ERROR);
    index = loopback;
#endif
    return {receiving ? "127.0.0."+std::to_string(receiverIndex) : "127.0.0.1", index};
}

#ifdef _WIN32
Backend activeBackend() {return Backend::Private;}
#endif

Network peerStatus(const string& selector,bool byIP,Deadline until) {
    auto net=localStatus(until,true,false);
    std::erase_if(net.peers,[&](const Peer& p){return (byIP?p.ip:p.key)!=selector;});
    if(!receiving&&revokePeer)for(auto& peer:net.peers)peer.text=false;
    return net;
}
Network localStatus(Deadline until,bool peers,bool) {
    auto fixtureStatus=[&](const string& raw){auto n=parseStatus(raw);n.session=receiving?string(32,receiverIndex==2?'b':'c'):string(32,'a');if(!peers)n.peers.clear();for(auto& p:n.peers){p.file=true;p.text=true;}return n;};
    require(nowMs() < until);
    if(receiving){
        if(receiverIndex==3)return fixtureStatus(R"({"TailNovaProtocol":1,"BackendState":"Running","Self":{"ID":"c","UserID":42,"Online":true,"TailscaleIPs":["127.0.0.3"]},"Peer":{"a":{"ID":"a","UserID":42,"OS":"windows","Online":true,"TailscaleIPs":["127.0.0.1"]}}})");
        return fixtureStatus(R"({"TailNovaProtocol":1,"BackendState":"Running","Self":{"ID":"b","UserID":42,"Online":true,"TailscaleIPs":["127.0.0.2"]},"Peer":{"a":{"ID":"a","UserID":42,"OS":"windows","Online":true,"TailscaleIPs":["127.0.0.1"]}}})");
    }
    return fixtureStatus(R"({"TailNovaProtocol":1,"BackendState":"Running","Self":{"ID":"a","UserID":42,"Online":true,"TailscaleIPs":["127.0.0.1"]},"Peer":{"b":{"ID":"b","UserID":42,"OS":"linux","Online":true,"TailscaleIPs":["127.0.0.2"]},"c":{"ID":"c","UserID":42,"OS":"android","Online":true,"TailscaleIPs":["127.0.0.3"]},"d":{"ID":"d","HostName":"Offline test","UserID":42,"OS":"linux","Online":false,"TailscaleIPs":["127.0.0.4"]}}})");
}
} // namespace tn

namespace {
using namespace tn;
const string message = [] {
    string data = "桌面互传 🌐\r\n";
    data.resize(textLimit, 'x');
    return data;
}();

void closeSocket(SocketId fd) {
#ifdef _WIN32
    closesocket(fd);
#else
    ::close(fd);
#endif
}

void receive(std::promise<void>& ready,std::promise<void>* pending=nullptr,unsigned which=2,bool revoke=false) {
    receiving = true;receiverIndex=which;
    SocketId server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    require(server != SocketId(-1));
    Finally cleanup{[&] { closeSocket(server); }};
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(clipPort);
    addr.sin_addr.s_addr = htonl(0x7f000000|which);
    int reuse = 1;
    require(!setsockopt(server, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<char*>(&reuse), sizeof reuse));
    require(!bind(server, reinterpret_cast<sockaddr*>(&addr), sizeof addr) && !listen(server, 1));
    ready.set_value();
    puts("ready");
    fflush(stdout);
    fd_set readSet;
    FD_ZERO(&readSet);
    FD_SET(server, &readSet);
    timeval timeout{12, 0};
    require(select(int(server + 1), &readSet, nullptr, nullptr, &timeout) == 1);
    socklen_t size = sizeof addr;
    SocketId client = accept(server, reinterpret_cast<sockaddr*>(&addr), &size);
    require(client != SocketId(-1));
    Finally done{[&] { closeSocket(client); }};
    require(addr.sin_addr.s_addr == htonl(INADDR_LOOPBACK));
    if(pending||revoke){
        // Read only the request header. The sender must cancel while waiting for
        // permission to transmit the clipboard body, and close the connection.
        Stream io(client,nowMs()+clipTimeoutMs);
        require(io.header()==clipHeader(which==2?"42:b":"42:c","127.0.0."+std::to_string(which),message.size()));
        if(revoke){revokePeer=true;io.sendAll(readyReply);}else pending->set_value();
        fd_set readable,errors;
        FD_ZERO(&readable);FD_SET(client,&readable);
        FD_ZERO(&errors);FD_SET(client,&errors);
        timeval timeout{4,0};
        require(select(int(client+1),&readable,nullptr,&errors,&timeout)>0);
        char byte;
        require(::recv(client,&byte,1,0)<=0); // close/reset is cancellation, never a body
        return;
    }
    int writes = 0;
    receiveText(client, tailAdapter(), "127.0.0.1", [&](ClipboardMessage text) {
        ++writes;
        return text.text == message ? (which==3?ClipReceipt::Accepted:ClipReceipt::Written) : ClipReceipt::Rejected;
    },[]{return !stopped();});
    require(writes == 1);
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t**) {
    WSADATA sockets{};
    if (WSAStartup(MAKEWORD(2, 2), &sockets)) return 1;
    Finally cleanup{[] { WSACleanup(); }};
#else
int main(int argc, char**) {
#endif
    try {
        require(argc==1);
        ProgressBook book;Payload item;item.text=message;
        {
            std::promise<void> revokeReady;auto started=revokeReady.get_future();
            auto rejectedReceiver=std::async(std::launch::async,[p=std::move(revokeReady)]()mutable{receive(p,nullptr,3,true);});
            started.get();
            bool rejected=false;try{sendText("42:c",message);}catch(const Error&){rejected=true;}
            rejectedReceiver.get();revokePeer=false;require(rejected);
        }
        {
            std::promise<void> listening,request;
            auto ready=listening.get_future(),arrived=request.get_future();
            auto peer=std::async(std::launch::async,[&]{receive(listening,&request);});
            require(ready.wait_for(std::chrono::seconds(3))==std::future_status::ready);
            auto cancel=book.add(item);cancel->preparing();
            auto sender=std::async(std::launch::async,[&]{
                try{sendText("42:b",message,cancel.get());cancel->complete();return true;}
                catch(...){cancel->fail({});return false;}
            });
            require(arrived.wait_for(std::chrono::seconds(3))==std::future_status::ready);
            book.cancel(cancel->snapshot().id);
            require(sender.wait_for(std::chrono::seconds(3))==std::future_status::ready&&!sender.get());
            require(cancel->snapshot().phase==SendPhase::Cancelled);
            peer.get();
            puts("ok: cancel closes the pending clipboard connection without sending the body");
        }
        {
            // Two independent real loopback recipients, one offline
            // destination and one cancelled task share a captured snapshot.
            std::promise<void> leftReady,rightReady;
            auto l=leftReady.get_future(),r=rightReady.get_future();
            auto left=std::async(std::launch::async,[&]{receive(leftReady,nullptr,2);});
            auto right=std::async(std::launch::async,[&]{receive(rightReady,nullptr,3);});
            require(l.wait_for(std::chrono::seconds(3))==std::future_status::ready&&
                r.wait_for(std::chrono::seconds(3))==std::future_status::ready);
            l.get();r.get();
            auto offline=book.add(item),first=book.add(item),second=book.add(item),skipped=book.add(item);
            skipped->requestCancel();
            bool staleRejected=false;
            try{sendText("42:b",message,nullptr,"42:a",string(32,'c'));}catch(const Error&){staleRejected=true;}
            require(staleRejected);
            Job batch{item,{{"42:d",offline},{"42:b",first},{"42:e",skipped},{"42:c",second}},"42:a",string(32,'a')};
            bool rejected=false;
            try{
                batch.deliverRecipients([&](const string& key,const std::shared_ptr<SendProgress>& task){
                    if(!task->preparing())return false;
                    try{
                        require(sendText(key,batch.item.text,task.get(),batch.identity,batch.session));
                        task->complete();return true;
                    }catch(const Error&){task->fail(TN_TEXT("Delivery unavailable"));throw;}
                });
            }catch(const Error&){rejected=true;}
            left.get();right.get();
            require(rejected&&offline->snapshot().phase==SendPhase::Failed&&offline->snapshot().target==TN_TEXT("Offline test")&&
               skipped->snapshot().phase==SendPhase::Cancelled&&
               first->snapshot().phase==SendPhase::Complete&&second->snapshot().phase==SendPhase::Complete&&
               first->snapshot().sent==message.size()&&second->snapshot().sent==message.size()&&
               first->snapshot().clipboard==ClipReceipt::Written&&second->snapshot().clipboard==ClipReceipt::Accepted);
            puts("ok: one clipboard snapshot reaches two loopback recipients; offline and cancelled destinations remain independent");
        }
        puts("PASS desktop-transfer");
        return 0;
    } catch (...) {
        fputs("FAIL desktop-transfer\n", stderr);
        return 1;
    }
}
