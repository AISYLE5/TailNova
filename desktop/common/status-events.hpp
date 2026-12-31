// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "base.hpp"
namespace tn {
// Only state, preferences, peer, health or share changes invalidate display
// snapshots. Transfer notifications must not trigger full status reloads.
struct ReceiverNotification {
    bool session=false,status=false,shares=false;
    std::optional<bool> running,publishing;
};
ReceiverNotification receiverNotification(string_view json);
enum class StatusEvent { Changed, Session, Current, Disconnected };
inline constexpr string_view statusWatchRequest=
    "GET /localapi/v0/watch-ipn-bus?mask=18 HTTP/1.0\r\nHost: local-tailscaled.sock\r\nConnection: close\r\n\r\n";
}
