// SPDX-License-Identifier: BSD-3-Clause
#include "../common/protocol.hpp"
#include <sys/un.h>

namespace tn {
namespace {
string socketPath() {
    const char* configured = g_getenv("TAILNOVA_SOCKET");
    return configured && *configured ? configured : "/run/tailscale/tailscaled.sock";
}

} // namespace

Network localStatus(int64_t until) {
    require(!stopped() && nowMs() < until, "Tailscale 请求超时。");
    Fd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    require(bool(fd), "无法连接 Tailscale 服务，请确认官方客户端已启动并登录。");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    auto path = socketPath();
    require(path.size() < sizeof address.sun_path, "Tailscale 套接字路径过长。");
    memcpy(address.sun_path, path.data(), path.size());
    Stream io(fd.get(), until);
    io.connectTo(reinterpret_cast<const sockaddr*>(&address), sizeof address);
    io.sendAll(statusRequest);
    return readLocalStatus([&](char* buffer, int size) { return io.read(buffer, size); });
}

} // namespace tn
