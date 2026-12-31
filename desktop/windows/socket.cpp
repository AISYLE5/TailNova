// SPDX-License-Identifier: BSD-3-Clause
#include "transport.hpp"
#include "../common/progress.hpp"

namespace tn {
Stream::Stream(SocketId socket, Deadline deadline,SendProgress* task) : fd(socket), until(deadline),progress(task) {
    if(progress){
        socketEvent=Handle(WSACreateEvent());
        require(socketEvent&&!WSAEventSelect(fd,socketEvent,FD_CONNECT|FD_READ|FD_WRITE|FD_CLOSE));
    }else{
        u_long nonblock=1;
        require(!ioctlsocket(fd,FIONBIO,&nonblock));
    }
}
Stream::~Stream(){if(socketEvent)WSAEventSelect(fd,nullptr,0);}
void Stream::wait(short events) {
    for(;;){
        auto now=GetTickCount64();
        require(!stopped()&&now<until);
        WSAPOLLFD poll{fd,events,0};
        if(!progress){
            require(WSAPoll(&poll,1,int(until-now))==1&&(poll.revents&events)&&!stopped());
            return;
        }
        progress->checkCancelled();
        int result=WSAPoll(&poll,1,0);
        require(result>=0);
        if(result){require(poll.revents&(events|POLLERR|POLLHUP));return;}
        HANDLE wait[]={socketEvent,progress->cancelEvent(),stopping};
        require(WaitForMultipleObjects(stopping?3:2,wait,FALSE,DWORD(until-now))==WAIT_OBJECT_0);
        WSANETWORKEVENTS occurred{};
        require(!WSAEnumNetworkEvents(fd,socketEvent,&occurred));
    }
}
ClipReceipt sendConnected(const Adapter& local, const Peer& peer, const string& text, Deadline until,SendProgress* progress,const string& identity,const string& session) {
    Socket client(socket(AF_INET,SOCK_STREAM,IPPROTO_TCP));
    bindSocket(client.fd,local,0);
    return Stream(client.fd, until,progress).sendClipboard(peer, text,identity,session);
}
} // namespace tn
