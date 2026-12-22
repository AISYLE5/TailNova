// SPDX-License-Identifier: BSD-3-Clause
#include "transport.hpp"

namespace tn {
Stream::Stream(SocketId socket, Deadline deadline) : fd(socket), until(deadline) {
    u_long nonblock=1;
    require(!ioctlsocket(fd,FIONBIO,&nonblock));
}
void Stream::wait(short events) {
    auto now=GetTickCount64();
    require(!stopped() && now<until);
    WSAPOLLFD poll{fd,events,0};
    require(WSAPoll(&poll,1,int(until-now))==1 && (poll.revents&events) && !stopped());
}
void sendConnected(const Adapter& local, const Peer& peer, const string& text, Deadline until) {
    Socket client(socket(AF_INET,SOCK_STREAM,IPPROTO_TCP));
    bindSocket(client.fd,local,0);
    Stream(client.fd, until).sendClipboard(peer, text);
}
} // namespace tn
