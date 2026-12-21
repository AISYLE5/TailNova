// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <iphlpapi.h>
#include <charconv>

namespace tn {
namespace {
constexpr auto ready="HTTP/1.1 100 Continue\r\n\r\n";
constexpr auto written="HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n";
constexpr auto accepted="HTTP/1.1 202 Accepted\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";

sockaddr_in address(const string& ip,unsigned short port) {
    sockaddr_in addr{};
    addr.sin_family=AF_INET;
    addr.sin_port=htons(port);
    require(validIp(ip) && InetPtonA(AF_INET,ip.c_str(),&addr.sin_addr)==1);
    return addr;
}

struct Socket {
    SOCKET fd;
    explicit Socket(SOCKET s):fd(s) { require(fd!=INVALID_SOCKET); }
    Socket(const Socket&)=delete;
    ~Socket() { if (fd!=INVALID_SOCKET) closesocket(fd); }
    void option(int level,int name,DWORD value) {
        require(!setsockopt(fd,level,name,reinterpret_cast<char*>(&value),sizeof value));
    }
    void bindTo(const Adapter& local,unsigned short port) {
        require(local.index!=0);
        auto addr=address(local.ip,port);
        option(IPPROTO_IP,IP_UNICAST_IF,htonl(local.index));
        if (port) {
            option(SOL_SOCKET,SO_EXCLUSIVEADDRUSE,TRUE);
            option(IPPROTO_IP,IP_IFLIST,TRUE);
            option(IPPROTO_IP,IP_ADD_IFLIST,local.index);
        }
        require(!bind(fd,reinterpret_cast<sockaddr*>(&addr),sizeof addr));
    }
};

// One HTTP PUT per connection. A single deadline bounds partial reads and writes.
struct Stream {
    SOCKET fd;
    ULONGLONG until=GetTickCount64()+12000;
    string pending;
    explicit Stream(SOCKET s):fd(s) {
        u_long nonblock=1;
        require(!ioctlsocket(fd,FIONBIO,&nonblock));
    }
    void wait(short events) {
        auto now=GetTickCount64();
        require(!stopped() && now<until);
        WSAPOLLFD poll{fd,events,0};
        require(WSAPoll(&poll,1,int(until-now))==1 && (poll.revents&events) && !stopped());
    }
    void sendAll(const string& data) {
        size_t pos=0;
        while (pos<data.size()) {
            wait(POLLWRNORM);
            int n=send(fd,data.data()+pos,int(data.size()-pos),0);
            require(n>0);
            pos+=n;
        }
    }
    void fill() {
        wait(POLLRDNORM);
        char buf[8192];
        int n=recv(fd,buf,sizeof buf,0);
        require(n>0);
        pending.append(buf,n);
    }
    string header() {
        for (;;) {
            auto end=pending.find("\r\n\r\n");
            if (end!=string::npos) {
                require(end<=512);
                auto result=pending.substr(0,end+4);
                pending.erase(0,end+4);
                return result;
            }
            require(pending.size()<516);
            fill();
        }
    }
};

string prefix(const string& id,const string& ip) {
    return "PUT /clipboard/"+id+" HTTP/1.1\r\nHost: "+ip+":"+std::to_string(clipPort)+
        "\r\nContent-Type: text/plain; charset=utf-8\r\nExpect: 100-continue\r\nConnection: close\r\nContent-Length: ";
}
void receiveText(SOCKET fd,const Adapter& binding,const string& remote,HWND owner,ClipboardSink sink) {
    const auto& local=binding.ip;
    require(unlocked() && remote!=local);
    Stream io(fd);
    auto header=io.header();
    require(header.starts_with("PUT /clipboard/") && io.pending.empty());
    auto net=status(io.until);
    require(net.pc==local && net.online);
    auto sender=net.byAddress(remote);
    require(sender);
    auto start=prefix(net.identity,local);
    require(header.starts_with(start));
    size_t size=0;
    auto end=header.data()+header.size()-4;
    require(std::from_chars(header.data()+start.size(),end,size).ptr==end &&
        size && size<=textLimit && header==start+std::to_string(size)+"\r\n\r\n");
    io.sendAll(ready);
    while (io.pending.size()<size) io.fill();
    require(io.pending.size()==size && io.pending.find('\0')==string::npos);
    auto text=wide(io.pending);
    auto current=status(io.until);
    auto peer=current.byAddress(remote);
    require(current.online && current.pc==local && current.identity==net.identity &&
        peer && peer->key==sender->key && unlocked() && GetTickCount64()<io.until);
    auto currentAdapter=tailAdapter();
    require(currentAdapter.ip==local && currentAdapter.index==binding.index && unlocked());
    sink(owner,text);
    io.sendAll(written);
}
void CALLBACK changed(void* event,PMIB_UNICASTIPADDRESS_ROW,MIB_NOTIFICATION_TYPE) {
    SetEvent(event);
}
}

bool sendText(const string& key,const string& text) {
    require(!text.empty() && text.size()<=textLimit && text.find('\0')==string::npos);
    auto until=GetTickCount64()+12000;
    auto net=status(until);
    auto peer=net.find(key);
    if (!peer) return false;
    auto local=tailAdapter();
    require(net.online && net.pc==local.ip && net.byAddress(peer->ip)==peer && unlocked());
    try {
        Socket client(socket(AF_INET,SOCK_STREAM,IPPROTO_TCP));
        client.bindTo(local,0);
        Stream io(client.fd);
        io.until=until;
        auto addr=address(peer->ip,clipPort);
        if (connect(client.fd,reinterpret_cast<sockaddr*>(&addr),sizeof addr)) {
            require(WSAGetLastError()==WSAEWOULDBLOCK);
            io.wait(POLLWRNORM);
            int error=0,len=sizeof error;
            require(!getsockopt(client.fd,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&error),&len) && !error);
        }
        io.sendAll(prefix(peer->key,peer->ip)+std::to_string(text.size())+"\r\n\r\n");
        require(io.header()==ready && io.pending.empty() && unlocked());
        io.sendAll(text);
        require(io.header()==accepted);
        return true;
    } catch (...) {
        throw Error{tr(L"未确认写入，请核对手机剪贴板和 Tailscale TCP 43821 连接。",
            L"Write unconfirmed. Check the phone clipboard and Tailscale TCP port 43821.")};
    }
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
            listener.bindTo(local,clipPort);
            require(!WSAEventSelect(listener.fd,incoming,FD_ACCEPT|FD_CLOSE) && !listen(listener.fd,8));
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
            receiveText(conn->fd,binding,remote,owner,sink);
        });
    } catch (...) {
        if (server!=INVALID_SOCKET) closesocket(std::exchange(server,INVALID_SOCKET));
        ResetEvent(incoming);
        retry=GetTickCount64()+30000;
    }
}
}
