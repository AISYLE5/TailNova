// SPDX-License-Identifier: BSD-3-Clause
#include "ui.hpp"

namespace tn::ui {
Text appVersion() { static const auto value=nativeString(TN_APP_VERSION); return value.c_str(); }

Devices Devices::load() {
    try {
        return from(status());
    } catch (...) {
        Devices result;
        result.state = State::Failed;
        if (activeBackend()==Backend::Official) {
            result.official=true;
            result.subtitle=tr(TN_TEXT("无法连接官方 Tailscale，请检查登录状态或访问权限。"),TN_TEXT("Cannot reach the official Tailscale service. Check sign-in and access."));
            return result;
        }
        result.subtitle = tr(TN_TEXT("无法连接 Tailscale"), TN_TEXT("Cannot reach Tailscale"));
        return result;
    }
}

Devices Devices::from(Network net) {
    Devices result;
    result.coreVersion=nativeString(net.coreVersion);
    result.signedIn=net.hasAccount;
    if(result.signedIn)result.accountEmail=nativeString(net.accountEmail);
    result.serviceReady=!net.backend.empty();
    result.official=net.official;
    if (!net.online) {
        result.state = State::Offline;
        result.subtitle = net.backend=="NeedsLogin" ? tr(TN_TEXT("等待登录"),TN_TEXT("Not signed in")) :
            net.backend=="NeedsMachineAuth" ? tr(TN_TEXT("等待设备审批"),TN_TEXT("Device approval required")) :
            tr(TN_TEXT("网络未连接"),TN_TEXT("Network disconnected"));
        return result;
    }
    result.state = State::Connected;
    result.subtitle = tr(TN_TEXT("已连接"), TN_TEXT("Connected"));
    auto sep=tr(TN_TEXT("·"),TN_TEXT(" · "));
    result.subtitle += sep; result.subtitle += nativeString(net.pc); result.subtitle += sep;
    result.subtitle += nativeString(std::to_string(net.peers.size()));
    result.subtitle += tr(TN_TEXT("台设备"), net.peers.size() == 1 ? TN_TEXT(" device") : TN_TEXT(" devices"));
    result.devices.reserve(net.peers.size());
    for (auto& peer : net.peers) {
        auto address = nativeString(peer.ip);
        auto label = peer.name + nativeString(" · ") + address;
        result.devices.push_back({std::move(peer.key), std::move(label), std::move(peer.name), std::move(address), peer.android});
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
