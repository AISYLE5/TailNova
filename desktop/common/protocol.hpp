// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <functional>
#include <mutex>
#include <utility>

namespace tn {
#ifdef _WIN32
using SocketId = SOCKET;
constexpr int sendFlags = 0;
inline bool wouldBlock() { return WSAGetLastError() == WSAEWOULDBLOCK; }
inline bool connecting() { return wouldBlock(); }
#else
using SocketId = int;
constexpr int sendFlags = MSG_NOSIGNAL;
inline bool wouldBlock() { return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK; }
inline bool connecting() { return errno == EINPROGRESS; }
#endif
constexpr unsigned listenerRetryMs = 30000;
constexpr int listenerBacklog = 8;
constexpr Deadline clipTimeoutMs = 12000;
inline constexpr char readyReply[] = "HTTP/1.1 100 Continue\r\n\r\n";
inline constexpr char acceptedReply[] = "HTTP/1.1 202 Accepted\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
inline constexpr char writtenReply[] = "HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n";

string clipHeader(const string& id, const string& ip, size_t size);
Adapter checkedAdapter(const Network& net, const Peer& peer);

struct Stream {
    SocketId fd;
    Deadline until;
    string pending;
    SendProgress* progress;
#ifdef _WIN32
    Handle socketEvent;
    ~Stream();
#endif
    Stream(SocketId socket, Deadline deadline,SendProgress* task=nullptr);
    void wait(short events);
    void connectTo(const sockaddr* addr, socklen_t length);
    size_t read(char* data, int size);
    void sendAll(string_view data,bool measure=false);
    void fill();
    string header();
    ClipReceipt sendClipboard(const Peer& peer, const string& text);
};

sockaddr_in address(const string& ip, unsigned short port);
void bindSocket(SocketId fd, const Adapter& local, unsigned short port);
ClipReceipt sendConnected(const Adapter& local, const Peer& peer, const string& text, Deadline until,SendProgress* progress=nullptr);

// The peer is authorized before accepting its bytes. Retain the receiving
// account and core so a pending clipboard cannot cross an account switch.
struct ClipboardMessage {
    string text,identity;
    bool official=false;
};
bool ownsClipboard(const ClipboardMessage& message);
using ClipboardCommit=std::function<ClipReceipt(ClipboardMessage)>;
void receiveText(SocketId fd,const Adapter& binding,const string& remote,
                 const ClipboardCommit& commit,const std::function<bool()>& available);

// A clipboard has one current value, not an unbounded clipboard history.
class DeferredClipboard {
    std::mutex lock;
    std::optional<ClipboardMessage> message;
public:
    void put(ClipboardMessage value){std::lock_guard guard(lock);message=std::move(value);}
    void clear(){std::lock_guard guard(lock);message.reset();}
    std::optional<ClipboardMessage> take(){std::lock_guard guard(lock);return std::exchange(message,{});}
};

// Both LocalAPI transports ask for an HTTP/1.0 close-delimited response.
template<class Read>
string readLocalBody(Read read) {
    string response;
    char buffer[16384];
    bool headers = false;
    while (auto count = read(buffer, sizeof buffer)) {
        require(response.size() + count <= bodyLimit + headerLimit + 4);
        response.append(buffer, count);
        if (!headers) {
            headers = response.find("\r\n\r\n") != string::npos;
            require(headers || response.size() <= headerLimit + 3);
        }
    }
    return decodeLocalBody(std::move(response));
}
template<class Read> Network readLocalStatus(Read read) {
    return parseStatus(readLocalBody(read));
}
} // namespace tn
