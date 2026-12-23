// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <string_view>

namespace tn {
enum class Backend { Unavailable, Private, Official };
inline constexpr char officialUnitPath[] = "/org/freedesktop/systemd1/unit/tailscaled_2eservice";
inline constexpr char officialClient[] = "/usr/bin/tailscale";

constexpr Backend classifyBackend(std::string_view load, std::string_view active) {
    if (active == "active" && (load == "loaded" || load == "masked")) return Backend::Official;
    if (active == "inactive" && (load == "not-found" || load == "loaded" || load == "masked"))
        return Backend::Private;
    return Backend::Unavailable;
}
Backend activeBackend();
} // namespace tn
