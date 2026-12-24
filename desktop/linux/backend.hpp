// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <string_view>

namespace tn {
enum class Backend { Unavailable, Private, Official };
enum class CoreUnit { Unknown, Blocked, Stopped, Running, Changing };
inline constexpr char officialUnitPath[] = "/org/freedesktop/systemd1/unit/tailscaled_2eservice";
inline constexpr char privateUnitPath[] = "/org/freedesktop/systemd1/unit/tailnova_2dcore_2eservice";
inline constexpr char officialClient[] = "/usr/bin/tailscale";

constexpr CoreUnit classifyUnit(std::string_view load,std::string_view active,std::string_view policy) {
    const bool idle=active=="inactive"||active=="failed";
    if(load=="not-found"&&idle&&policy.empty())return CoreUnit::Blocked;
    if(load=="masked"&&policy=="masked"&&idle)return CoreUnit::Blocked;
    if(load!="loaded"||(policy!="enabled"&&policy!="disabled"))return CoreUnit::Unknown;
    if(active=="active")return CoreUnit::Running;
    if(idle)return CoreUnit::Stopped;
    if(active=="activating"||active=="deactivating"||active=="reloading")return CoreUnit::Changing;
    return CoreUnit::Unknown;
}
constexpr Backend classifyBackend(CoreUnit official,CoreUnit priv) {
    if(official==CoreUnit::Running&&priv==CoreUnit::Blocked)return Backend::Official;
    if(priv==CoreUnit::Running&&official==CoreUnit::Blocked)return Backend::Private;
    return Backend::Unavailable;
}
Backend activeBackend();
struct Adapter;
Adapter adapterFor(Backend mode); // listener preparation, never a send authorization

} // namespace tn
