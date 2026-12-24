// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <functional>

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
    void sendClipboard(const Peer& peer, const string& text);
};

sockaddr_in address(const string& ip, unsigned short port);
void bindSocket(SocketId fd, const Adapter& local, unsigned short port);
void sendConnected(const Adapter& local, const Peer& peer, const string& text, Deadline until,SendProgress* progress=nullptr);
void receiveText(SocketId fd, const Adapter& binding, const string& remote,
                 const std::function<bool(const string&)>& commit);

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
