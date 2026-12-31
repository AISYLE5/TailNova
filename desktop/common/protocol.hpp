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
constexpr size_t clipboardClientLimit=4;
constexpr Deadline clipHandshakeMs=2000;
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
    ClipReceipt sendClipboard(const Peer& peer, const string& text,const string& identity,const string& session);
};

sockaddr_in address(const string& ip, unsigned short port);
void bindSocket(SocketId fd, const Adapter& local, unsigned short port);
ClipReceipt sendConnected(const Adapter& local, const Peer& peer, const string& text, Deadline until,SendProgress* progress,const string& identity,const string& session);

// The peer is authorized before accepting its bytes. Retain the receiving
// account identity so a pending clipboard cannot cross an account switch.
struct ClipboardMessage {
    string text,identity,session;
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
    bool has(){std::lock_guard guard(lock);return message.has_value();}
    std::optional<ClipboardMessage> take(){std::lock_guard guard(lock);return std::exchange(message,{});}
};

} // namespace tn
