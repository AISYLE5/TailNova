// SPDX-License-Identifier: BSD-3-Clause
#include "ui.hpp"

namespace tn::ui {
Devices Devices::load() {
    try {
        return from(status());
    } catch (...) {
        Devices result;
        result.state = State::Failed;
        result.subtitle = tr(TN_TEXT("无法连接 Tailscale"), TN_TEXT("Cannot reach Tailscale"));
        return result;
    }
}

Devices Devices::from(Network net) {
    Devices result;
    if (!net.online) {
        result.state = State::Offline;
        result.subtitle = tr(TN_TEXT("Tailscale 未运行或未登录"), TN_TEXT("Tailscale is stopped or signed out"));
        return result;
    }
    result.state = State::Connected;
    result.subtitle = tr(TN_TEXT("已连接"), TN_TEXT("Connected"));
    result.subtitle += nativeString(" · " + net.pc + " · " + std::to_string(net.peers.size()));
    result.subtitle += tr(TN_TEXT(" 台设备"), net.peers.size() == 1 ? TN_TEXT(" device") : TN_TEXT(" devices"));
    result.devices.reserve(net.peers.size());
    for (auto& peer : net.peers) {
        peer.name += nativeString(" · " + peer.ip);
        result.devices.push_back({std::move(peer.key), std::move(peer.name)});
    }
    return result;
}

void Devices::select(const string& saved) {
    selected = 0;
    if (saved.empty()) return;
    for (const auto& device : devices) {
        ++selected;
        if (device.key == saved) return;
    }
    selected = count() + 1;
}

Text Devices::label(int index, bool sending) const {
    if (!sending && index == 0) return ask.get();
    int i = sending ? index : index - 1;
    return i >= 0 && i < count() ? devices[i].label.c_str() : offline.get();
}

const string* Devices::choice(int index, bool sending) const {
    static const string empty;
    if (busy()) return nullptr;
    if (!sending && index == 0) return &empty;
    int i = sending ? index : index - 1;
    return i >= 0 && i < count() ? &devices[i].key : nullptr;
}
} // namespace tn::ui
