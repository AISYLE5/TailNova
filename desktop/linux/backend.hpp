// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <string_view>

namespace tn {
enum class Backend { Unavailable, Private };
inline constexpr char officialUnitPath[] = "/org/freedesktop/systemd1/unit/tailscaled_2eservice";
inline constexpr char privateUnitPath[] = "/org/freedesktop/systemd1/unit/tailnova_2dcore_2eservice";

// UnitFileState is only startup policy. A stopped, enabled official service
// cannot conflict with TailNova until it really becomes active/changing.
constexpr bool officialConflict(std::string_view active){
    return active=="active"||active=="activating"||active=="deactivating"||active=="reloading"||
           active=="refreshing"||active=="maintenance";
}
Backend activeBackend();
bool officialServiceConflict();
struct Adapter;
Adapter adapterFor(Backend mode); // listener preparation, never a send authorization

} // namespace tn
