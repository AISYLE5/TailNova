// SPDX-License-Identifier: BSD-3-Clause
#include "../common/protocol.hpp"
#include <sys/un.h>

namespace tn {

Network localStatus(int64_t until) {
    require(!stopped() && nowMs() < until, "Tailscale 请求超时。");
    Fd fd(::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    require(bool(fd), "无法连接 Tailscale 服务，请确认TailNova 核心服务已启动并登录。");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const auto mode = activeBackend();
    require(mode != Backend::Unavailable, "Tailscale service is transitioning or unavailable.");
    string path = mode == Backend::Official ? "/run/tailscale/tailscaled.sock" : "/run/tailnova-core/tailscaled.sock";
    require(path.size() < sizeof address.sun_path, "Tailscale 套接字路径过长。");
    memcpy(address.sun_path, path.data(), path.size());
    Stream io(fd.get(), until);
    io.connectTo(reinterpret_cast<const sockaddr*>(&address), sizeof address);
    io.sendAll(statusRequest);
    auto net = readLocalStatus([&](char* buffer, int size) { return io.read(buffer, size); });
    require(activeBackend() == mode);
    net.official = mode == Backend::Official;
    return net;
}

} // namespace tn
