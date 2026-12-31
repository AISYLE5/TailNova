// SPDX-License-Identifier: BSD-3-Clause
#include "receiver.hpp"
#include "../common/protocol.hpp"
#include <cstring>
#include <algorithm>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <sys/socket.h>

namespace tn {
ClipboardListener::ClipboardListener(ClipboardCommit commit,
                                     std::function<void(const string&)> onError)
    : commit(std::move(commit)), onError(std::move(onError)) {}

ClipboardListener::~ClipboardListener() { stop(); }

void ClipboardListener::cancelRetry() {
    if (retryId) {
        g_source_remove(retryId);
        retryId = 0;
    }
}

void ClipboardListener::closeServer() {
    if (watch) {
        g_source_remove(watch);
        watch = 0;
    }
    server.close();
    binding = {};
}

void ClipboardListener::start() { rebind(); }
void ClipboardListener::pause() { cancelRetry();closeServer();interruptClients(); }

void ClipboardListener::rebind() {
    if(stopped_flag||stopped()){rebind({});return;}
    rebind(tailAdapter());
}

void ClipboardListener::rebind(const Adapter& current) {
    cancelRetry();
    if(current!=binding)interruptClients();
    closeServer();
    if (stopped_flag || stopped()) return;
    if (!current.index) return;
    Fd socket(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_TCP));
    try {
        require(bool(socket));
        bindSocket(socket.get(), current, clipPort);
        require(!::listen(socket.get(), listenerBacklog));
    } catch (const Error&) {
        retryLater();
        return;
    }
    server = std::move(socket);
    binding = current;
    watchServer();
}

void ClipboardListener::watchServer() {
    if (stopped_flag || !server || watch || clients.size()>=clipboardClientLimit) return;
    watch = g_unix_fd_add(server.get(), static_cast<GIOCondition>(G_IO_IN | G_IO_ERR | G_IO_HUP),
                          [](gint fd, GIOCondition condition, gpointer data) -> gboolean {
                              return static_cast<ClipboardListener*>(data)->onAccept(fd, condition);
                          }, this);
}

void ClipboardListener::retryLater() {
    closeServer();
    if (retryId || stopped_flag || stopped()) return;
    retryId = g_timeout_add_seconds(listenerRetryMs / 1000, [](gpointer data) -> gboolean {
        auto self = static_cast<ClipboardListener*>(data);
        self->retryId = 0;
        self->rebind();
        return G_SOURCE_REMOVE;
    }, this);
    if (onError)
        onError(tr("无法监听剪贴板端口 43821，将自动重试。", "Cannot listen on clipboard port 43821; retrying."));
}

gboolean ClipboardListener::onAccept(gint, GIOCondition condition) {
    if (stopped_flag || !server) {
        watch = 0;
        return G_SOURCE_REMOVE;
    }
    if (!(condition & G_IO_IN)) {
        watch = 0;
        retryLater();
        return G_SOURCE_REMOVE;
    }
    sockaddr_in remoteAddress{};
    socklen_t length = sizeof remoteAddress;
    int fd = ::accept4(server.get(), reinterpret_cast<sockaddr*>(&remoteAddress), &length, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (fd < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return G_SOURCE_CONTINUE;
        watch = 0;
        retryLater();
        return G_SOURCE_REMOVE;
    }
    Fd connection(fd);
    char ip[INET_ADDRSTRLEN]{};
    if (!inet_ntop(AF_INET, &remoteAddress.sin_addr, ip, sizeof ip)) return G_SOURCE_CONTINUE;
    in_addr parsed{},localIP{};
    if(!parseIp(ip,parsed)||!parseIp(binding.ip,localIP)||(tailnetAddress(ntohl(localIP.s_addr))&&!tailnetAddress(ntohl(parsed.s_addr)))||string_view(ip)==binding.ip)
        return G_SOURCE_CONTINUE;
    if(std::any_of(clients.begin(),clients.end(),[&](const auto& pair){return pair.second->remote==ip;}))
        return G_SOURCE_CONTINUE;
    auto client=std::make_shared<Client>();client->socket=std::move(connection);client->remote=ip;
    auto id=++nextClient;
    clients.emplace(id,client);
    try{client->worker=std::thread([this,id,client,adapter=binding]{serve(id,client,adapter);});}
    catch(...){clients.erase(id);return G_SOURCE_CONTINUE;}
    if(clients.size()>=clipboardClientLimit){watch=0;return G_SOURCE_REMOVE;}
    return G_SOURCE_CONTINUE;
}

void ClipboardListener::serve(uint64_t id,const std::shared_ptr<Client>& client,Adapter adapter) {
    try {
        receiveText(client->socket.get(),adapter,client->remote,commit,[]{return !stopped();});
    } catch (const Error& exc) {
        if (!exc.why.empty()) g_debug("TailNova: rejected clipboard from %s: %s",client->remote.c_str(),exc.why.c_str());
    } catch (...) {
        g_debug("TailNova: clipboard receive from %s failed",client->remote.c_str());
    }
    struct Done{ClipboardListener* owner;uint64_t id;};
    std::lock_guard guard(stateLock);
    if(!stopped_flag)client->after=g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,[](gpointer data)->gboolean{
        auto done=static_cast<Done*>(data);return done->owner->afterClient(done->id);
    },new Done{this,id},[](gpointer data){delete static_cast<Done*>(data);});
}

gboolean ClipboardListener::afterClient(uint64_t id){
    auto it=clients.find(id);if(it==clients.end())return G_SOURCE_REMOVE;
    auto client=it->second;
    {std::lock_guard guard(stateLock);client->after=0;}
    if(client->worker.joinable())client->worker.join();
    clients.erase(it);watchServer();return G_SOURCE_REMOVE;
}

void ClipboardListener::interruptClients(){
    for(const auto& [id,client]:clients)if(client->socket)::shutdown(client->socket.get(),SHUT_RDWR);
}

void ClipboardListener::stop() {
    {
        std::lock_guard guard(stateLock);
        stopped_flag = true;
        for(const auto& [id,client]:clients)if(client->after){g_source_remove(client->after);client->after=0;}
    }
    cancelRetry();closeServer();interruptClients();
    for(const auto& [id,client]:clients)if(client->worker.joinable())client->worker.join();
    clients.clear();
}

NetlinkWatcher::NetlinkWatcher(std::function<void()> onChanged) : onChanged(std::move(onChanged)) {
    int fd = ::socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (fd < 0) {
        g_warning("TailNova: netlink watcher unavailable: %s", strerror(errno));
        return;
    }
    sockaddr_nl address{};
    address.nl_family = AF_NETLINK;
    address.nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR | RTMGRP_IPV6_IFADDR;
    if (::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof address) != 0) {
        g_warning("TailNova: netlink bind failed: %s", strerror(errno));
        ::close(fd);
        return;
    }
    sock = Fd(fd);
    source = g_unix_fd_add(sock.get(), static_cast<GIOCondition>(G_IO_IN | G_IO_ERR | G_IO_HUP),
                           [](gint fd, GIOCondition condition, gpointer data) -> gboolean {
                               return static_cast<NetlinkWatcher*>(data)->readable(fd, condition);
                           }, this);
}

NetlinkWatcher::~NetlinkWatcher() { stop(); }

gboolean NetlinkWatcher::readable(gint, GIOCondition) {
    if (sock.get() < 0) return G_SOURCE_REMOVE;
    alignas(nlmsghdr) char buffer[16384];
    bool relevant=false;
    auto tailName=[](const char* name){return !strcmp(name,"tailscale0")||!strcmp(name,"tailnova0");};
    auto tailIndex=[&](unsigned index){
        char name[IF_NAMESIZE]{};
        // A removed or unresolvable interface can race its final address event.
        return !if_indextoname(index,name)||tailName(name);
    };
    for(;;){
        ssize_t n=::recv(sock.get(),buffer,sizeof buffer,MSG_TRUNC);
        if(n<0&&errno==EINTR)continue;
        if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK))break;
        if(n<0&&errno==ENOBUFS){relevant=true;break;}
        if(n<0){source=0;if(onChanged)onChanged();return G_SOURCE_REMOVE;}
        if(!n)break;
        if(size_t(n)>sizeof buffer){relevant=true;continue;}
        int left=int(n);
        for(auto* msg=reinterpret_cast<nlmsghdr*>(buffer);NLMSG_OK(msg,left);msg=NLMSG_NEXT(msg,left)){
            if(msg->nlmsg_type==NLMSG_OVERRUN||msg->nlmsg_type==NLMSG_ERROR){relevant=true;continue;}
            if((msg->nlmsg_type==RTM_NEWLINK||msg->nlmsg_type==RTM_DELLINK)&&msg->nlmsg_len>=NLMSG_LENGTH(sizeof(ifinfomsg))){
                auto* info=static_cast<ifinfomsg*>(NLMSG_DATA(msg));int len=IFLA_PAYLOAD(msg);bool found=false;
                for(auto* attr=IFLA_RTA(info);RTA_OK(attr,len);attr=RTA_NEXT(attr,len)){
                    if(attr->rta_type!=IFLA_IFNAME)continue;
                    auto* name=static_cast<const char*>(RTA_DATA(attr));
                    if(RTA_PAYLOAD(attr)&&memchr(name,0,RTA_PAYLOAD(attr))){found=true;relevant|=tailName(name);}
                }
                if(!found)relevant|=tailIndex(info->ifi_index);
            }else if((msg->nlmsg_type==RTM_NEWADDR||msg->nlmsg_type==RTM_DELADDR)&&msg->nlmsg_len>=NLMSG_LENGTH(sizeof(ifaddrmsg))){
                auto* info=static_cast<ifaddrmsg*>(NLMSG_DATA(msg));relevant|=tailIndex(info->ifa_index);
            }
        }
        if(left)relevant=true; // lost/truncated event: refresh rather than miss a rebind
    }
    if(relevant&&!timer)timer=g_timeout_add(120,fired,this);
    return G_SOURCE_CONTINUE;
}

gboolean NetlinkWatcher::fired(gpointer data) {
    auto* self = static_cast<NetlinkWatcher*>(data);
    self->timer = 0;
    if (self->sock.get() >= 0 && self->onChanged) self->onChanged();
    return G_SOURCE_REMOVE;
}

void NetlinkWatcher::stop() {
    if (timer) {
        g_source_remove(timer);
        timer = 0;
    }
    if (source) {
        g_source_remove(source);
        source = 0;
    }
    sock.close();
}
} // namespace tn
