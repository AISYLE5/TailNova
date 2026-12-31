// SPDX-License-Identifier: BSD-3-Clause
#include "protocol.hpp"
#include "progress.hpp"
#include "clipboard.hpp"
#include <charconv>

namespace tn {
static string clipPrefix(const string& id, const string& ip) {
    return "PUT /clipboard/" + id + " HTTP/1.1\r\nHost: " + ip + ":" + std::to_string(clipPort) +
           "\r\nContent-Type: text/plain; charset=utf-8\r\nExpect: 100-continue\r\n"
           "Connection: close\r\nContent-Length: ";
}

string clipHeader(const string& id, const string& ip, size_t size) {
    return clipPrefix(id, ip) + std::to_string(size) + "\r\n\r\n";
}

Adapter checkedAdapter(const Network& net, const Peer& peer) {
    auto local = tailAdapter();
    require(connected(net, local) && net.byAddress(peer.ip) == &peer && unlocked(),
            tr(TN_TEXT("Tailscale 未就绪或当前会话已锁定。"),
               TN_TEXT("Tailscale is not ready or the session is locked.")));
    return local;
}

sockaddr_in address(const string& ip, unsigned short port) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    require(parseIp(ip, addr.sin_addr));
    return addr;
}

void bindSocket(SocketId fd, const Adapter& local, unsigned short port) {
    require(local.index != 0);
    auto addr = address(local.ip, port);
    auto option = [&](int level, int name, uint32_t value) {
        require(!setsockopt(fd, level, name, reinterpret_cast<const char*>(&value), sizeof value));
    };
#ifdef _WIN32
    option(IPPROTO_IP, IP_UNICAST_IF, htonl(local.index));
    if (port) {
        option(SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
        option(IPPROTO_IP, IP_IFLIST, 1);
        option(IPPROTO_IP, IP_ADD_IFLIST, local.index);
    }
#else
    if (port) option(SOL_SOCKET, SO_REUSEADDR, 1);
#endif
    require(!::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr));
}

void Stream::connectTo(const sockaddr* addr, socklen_t length) {
    if(progress)progress->checkCancelled();
    if (::connect(fd, addr, length) == 0) return;
    require(connecting());
    wait(POLLOUT);
    int error = 0;
    socklen_t size = sizeof error;
    require(!getsockopt(fd, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) && !error);
}

void Stream::sendAll(string_view data,bool measure) {
    size_t total=data.size();
    if(measure&&progress)progress->bytes(1,0,total,false);
    while (!data.empty()) {
        wait(POLLOUT);
        auto n = ::send(fd, data.data(), int(data.size()), sendFlags);
        if (n < 0 && wouldBlock()) continue;
        require(n > 0);
        data.remove_prefix(size_t(n));
        if(measure&&progress)progress->bytes(1,total-data.size(),total,data.empty());
    }
}

size_t Stream::read(char* data, int size) {
    for (;;) {
        wait(POLLIN);
        auto n = ::recv(fd, data, size, 0);
        if (n < 0 && wouldBlock()) continue;
        require(n >= 0);
        return size_t(n);
    }
}

void Stream::fill() {
    char buffer[8192];
    size_t n = read(buffer, sizeof buffer);
    require(n > 0);
    pending.append(buffer, n);
}

// One request per connection. A body is only allowed after 100 Continue.
string Stream::header() {
    for (;;) {
        auto end = pending.find("\r\n\r\n");
        if (end != string::npos) {
            require(end <= 512 && end + 4 == pending.size());
            return std::exchange(pending, {});
        }
        require(pending.size() < 516);
        fill();
    }
}

ClipReceipt Stream::sendClipboard(const Peer& peer, const string& text,const string& identity,const string& session) {
    auto target = address(peer.ip, clipPort);
    connectTo(reinterpret_cast<const sockaddr*>(&target), sizeof target);
    sendAll(clipHeader(peer.key, peer.ip, text.size()));
    require(header() == readyReply && unlocked());
    auto current=peerStatus(peer.key,false,until);
    auto resolved=current.find(peer.key);
    require(current.protocol==tailnovaProtocol&&current.identity==identity&&current.session==session&&validSession(session)&&
            resolved&&resolved->ip==peer.ip&&current.byAddress(peer.ip)==resolved);
    sendAll(text,true);
    auto reply=header();
    require(reply==writtenReply||reply==acceptedReply);
    return reply==writtenReply?ClipReceipt::Written:ClipReceipt::Accepted;
}

bool sendText(const string& key, const string& text,SendProgress* progress,const string& identity,const string& session) {
    require(validText(text), invalidText());
    if (key.empty()) return false;
    if(progress)progress->checkCancelled();
    auto until = nowMs() + clipTimeoutMs;
    auto net = peerStatus(key,false,until);
    require(net.protocol==tailnovaProtocol&&validSession(net.session)&&(identity.empty()||net.identity==identity)&&(session.empty()||net.session==session),tr(TN_TEXT("账号已切换，任务未发送。"),TN_TEXT("Account changed. Job was not sent.")));
    if(progress)progress->checkCancelled();
    auto peer = net.find(key);
    if (!peer) {
        if(progress)if(auto* display=net.offlineDisplayPeer(key))progress->target(display->name);
        return false;
    }
    auto local = checkedAdapter(net, *peer);
    if(progress){progress->target(peer->name);progress->file(1,tr(TN_TEXT("剪贴板文字"),TN_TEXT("Clipboard text")),text.size());}
    try {
        auto receipt=sendConnected(local,*peer,text,until,progress,net.identity,net.session);
        auto current=identityStatus(until);require(current.protocol==tailnovaProtocol&&current.identity==net.identity&&current.session==net.session);
        if(progress)progress->clipboardResult(receipt);
        return true;
    } catch (const Error&) {
        if (stopped()||(progress&&progress->cancelRequested())) throw;
        throw Error{tr(TN_TEXT("未确认接收，请核对对方剪贴板和 Tailscale TCP 43821 连接。"),
                       TN_TEXT("Delivery unconfirmed. Check the recipient and Tailscale TCP port 43821."))};
    }
}

bool ownsClipboard(const ClipboardMessage& message){
    try{
        auto current=identityStatus(nowMs()+5000);
        return current.protocol==tailnovaProtocol&&current.hasAccount&&validSession(message.session)&&current.identity==message.identity&&current.session==message.session;
    }catch(...){return false;}
}

void receiveText(SocketId fd,const Adapter& binding,const string& remote,
                 const ClipboardCommit& commit,const std::function<bool()>& available) {
    require(validIp(remote) && remote != binding.ip && binding.index && available());
    auto until=nowMs()+clipTimeoutMs;
    Stream io(fd,nowMs()+clipHandshakeMs);
    auto header=io.header();io.until=until;
    require(header.starts_with("PUT /clipboard/"));
    auto net = peerStatus(remote,true,io.until);
    require(net.protocol==tailnovaProtocol&&validSession(net.session)&&connected(net,binding));
    auto sender = net.byAddress(remote);
    require(sender && net.find(sender->key) == sender);
    auto prefix = clipPrefix(net.identity, binding.ip);
    require(header.starts_with(prefix) && header.size() > prefix.size() + 4);
    size_t size = 0;
    auto end = header.data() + header.size() - 4;
    auto result = std::from_chars(header.data() + prefix.size(), end, size);
    require(result.ec == std::errc{} && result.ptr == end && size && size <= textLimit &&
            header == clipHeader(net.identity, binding.ip, size));
    io.sendAll(readyReply);
    io.pending.reserve(size);
    while (io.pending.size() < size) io.fill();
    require(io.pending.size() == size && validText(io.pending));
    auto current = peerStatus(remote,true,io.until);
    auto peer = current.byAddress(remote);
    require(current.protocol==tailnovaProtocol&&current.session==net.session&&connected(current,binding) && current.identity==net.identity  &&
            peer && current.find(sender->key)==peer && tailAdapter()==binding &&
            available() && nowMs()<io.until);
    auto receipt=commit({std::move(io.pending),current.identity,current.session});
    require(receipt!=ClipReceipt::Rejected);
    io.sendAll(receipt==ClipReceipt::Written?writtenReply:acceptedReply);
}
} // namespace tn
