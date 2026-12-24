// SPDX-License-Identifier: BSD-3-Clause
#include "receiver.hpp"
#include "../common/protocol.hpp"
#include <cstring>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <sys/socket.h>

namespace tn {
ClipboardListener::ClipboardListener(std::function<bool(const string&)> commit,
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
void ClipboardListener::pause() { cancelRetry();closeServer(); }

void ClipboardListener::rebind() {
    if(stopped_flag||stopped()||locked.load()){rebind({});return;}
    rebind(tailAdapter());
}

void ClipboardListener::rebind(const Adapter& current) {
    cancelRetry();
    closeServer();
    if (stopped_flag || stopped() || locked.load()) return;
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
    if (stopped_flag || !server || watch || serving) return;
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
    watch = 0;
    try {
        worker = std::thread([this, connection = std::move(connection), adapter = binding, remote = string(ip)]() mutable {
            serve(std::move(connection), std::move(adapter), std::move(remote));
        });
        serving = true;
    } catch (...) {
        retryLater();
    }
    return G_SOURCE_REMOVE;
}

void ClipboardListener::serve(Fd connection, Adapter adapter, string remote) {
    try {
        receiveText(connection.get(), adapter, remote, commit);
    } catch (const Error& exc) {
        if (!exc.why.empty()) g_debug("TailNova: rejected clipboard from %s: %s", remote.c_str(), exc.why.c_str());
    } catch (...) {
        g_debug("TailNova: clipboard receive from %s failed", remote.c_str());
    }
    connection.close();
    {
        std::lock_guard guard(stateLock);
        if (!stopped_flag)
            afterId = g_idle_add([](gpointer data) -> gboolean {
                return static_cast<ClipboardListener*>(data)->afterClient();
            }, this);
    }
}

gboolean ClipboardListener::afterClient() {
    afterId = 0;
    serving = false;
    if (worker.joinable()) worker.join();
    watchServer();
    return G_SOURCE_REMOVE;
}

void ClipboardListener::stop() {
    {
        std::lock_guard guard(stateLock);
        stopped_flag = true;
        if (afterId) {
            g_source_remove(afterId);
            afterId = 0;
        }
    }
    cancelRetry();
    closeServer();
    if (worker.joinable()) {
        if (worker.get_id() == std::this_thread::get_id()) worker.detach();
        else worker.join();
    }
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
