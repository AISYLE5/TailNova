// SPDX-License-Identifier: BSD-3-Clause
// Real desktop sockets and protocol, with loopback peers and an in-memory clipboard.
#include "../desktop/common/protocol.hpp"
#include "../desktop/common/progress.hpp"
#include <cstdio>
#include <future>
#ifdef _WIN32
#include <iphlpapi.h>
#endif

namespace tn {
thread_local bool receiving = false;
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
    return {receiving ? "127.0.0.2" : "127.0.0.1", index};
}

#ifdef _WIN32
Backend activeBackend() {return Backend::Private;}
#endif

// These fixtures must never read or change a real daemon's network preferences.
string localRequest(bool,string_view,Deadline){throw Error{};}
void watchOutgoing(bool,WatchCancel,const OutgoingConsumer&){throw Error{};}
void runNetworkSet(bool,const string&,const string&){throw Error{};}
Network localStatus(Deadline until) {
    require(nowMs() < until);
    return receiving
        ? parseStatus(R"({"BackendState":"Running","Self":{"ID":"b","UserID":42,"Online":true,"TailscaleIPs":["127.0.0.2"]},"Peer":{"a":{"ID":"a","UserID":42,"OS":"windows","Online":true,"TailscaleIPs":["127.0.0.1"]}}})")
        : parseStatus(R"({"BackendState":"Running","Self":{"ID":"a","UserID":42,"Online":true,"TailscaleIPs":["127.0.0.1"]},"Peer":{"b":{"ID":"b","UserID":42,"OS":"linux","Online":true,"TailscaleIPs":["127.0.0.2"]}}})");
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

void receive(std::promise<void>& ready,std::promise<void>* pending=nullptr) {
    receiving = true;
    SocketId server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    require(server != SocketId(-1));
    Finally cleanup{[&] { closeSocket(server); }};
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(clipPort);
    addr.sin_addr.s_addr = htonl(0x7f000002);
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
    if(pending){
        // Read only the request header. The sender must cancel while waiting for
        // permission to transmit the clipboard body, and close the connection.
        Stream io(client,nowMs()+clipTimeoutMs);
        require(io.header()==clipHeader("42:b","127.0.0.2",message.size()));
        pending->set_value();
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
    receiveText(client, tailAdapter(), "127.0.0.1", [&](const string& text) {
        ++writes;
        return text == message;
    });
    require(writes == 1);
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    WSADATA sockets{};
    if (WSAStartup(MAKEWORD(2, 2), &sockets)) return 1;
    Finally cleanup{[] { WSACleanup(); }};
#else
int main(int argc, char** argv) {
#endif
    try {
        NativeString mode = argc > 1 ? argv[1] : TN_TEXT("");
        std::promise<void> ready;
        if (mode == TN_TEXT("--receive")) {
            receive(ready);
        } else {
            std::future<void> receiver;
            if (mode.empty()) {
                auto listening = ready.get_future();
                receiver = std::async(std::launch::async, [p = std::move(ready)]() mutable { receive(p); });
                require(listening.wait_for(std::chrono::seconds(3)) == std::future_status::ready);
                listening.get();
            }
            ProgressBook book;Payload item;item.text=message;
            auto task=book.add(item);task->preparing();
            require(sendText("42:b",message,task.get()));
            task->complete();
            require(task->snapshot().sent==message.size()&&task->snapshot().measured&&task->snapshot().phase==SendPhase::Complete);
            if (receiver.valid()) receiver.get();
            if(mode.empty()){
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
        }
        puts("PASS desktop-transfer");
        return 0;
    } catch (...) {
        fputs("FAIL desktop-transfer\n", stderr);
        return 1;
    }
}
