// SPDX-License-Identifier: BSD-3-Clause
#include "../common/protocol.hpp"

namespace tn {
Stream::Stream(SocketId socket, Deadline deadline) : fd(socket), until(deadline) {}

void Stream::wait(short events) { waitFd(fd, events, until); }

void sendConnected(const Adapter& local, const Peer& peer, const string& text, Deadline until) {
    Fd client(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_TCP));
    require(bool(client));
    bindSocket(client.get(), local, 0);
    Stream(client.get(), until).sendClipboard(peer, text);
}
} // namespace tn
