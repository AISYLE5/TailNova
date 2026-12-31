// SPDX-License-Identifier: BSD-3-Clause
#include "../common/protocol.hpp"
#include "../common/progress.hpp"

namespace tn {
Stream::Stream(SocketId socket, Deadline deadline,SendProgress* task) : fd(socket), until(deadline),progress(task) {}

void Stream::wait(short events) { waitFd(fd, events, until,progress?progress->cancelEvent():-1); }

ClipReceipt sendConnected(const Adapter& local, const Peer& peer, const string& text, Deadline until,SendProgress* progress,const string& identity,const string& session) {
    Fd client(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_TCP));
    require(bool(client));
    bindSocket(client.get(), local, 0);
    return Stream(client.get(), until,progress).sendClipboard(peer, text,identity,session);
}
} // namespace tn
