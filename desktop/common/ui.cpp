// SPDX-License-Identifier: BSD-3-Clause
#include "ui.hpp"
#include <algorithm>

namespace tn::ui {
Text appVersion() { static const auto value=nativeString(TN_APP_VERSION); return value.c_str(); }

Devices Devices::load(bool withPrefs) {
    try {
        auto net=status();
        if(withPrefs&&net.hasAccount&&!net.identity.empty()){
            try{net.prefs=localNetworkPrefs(net.official,nowMs()+5000);}catch(...){}
        }
        return from(std::move(net));
    } catch (...) {
        Devices result;
        result.state = State::Failed;
        try {
            auto source=activeBackend();
            result.backendKnown=source!=Backend::Unavailable;
            result.official=source==Backend::Official;
        } catch(...) {}
        if(result.official)
            result.subtitle=tr(TN_TEXT("无法连接官方 Tailscale，请检查登录状态或访问权限。"),TN_TEXT("Cannot reach the official Tailscale service. Check sign-in and access."));
        else result.subtitle=tr(TN_TEXT("暂时无法连接内核"),TN_TEXT("Core unavailable"));
        return result;
    }
}

Devices Devices::switching(bool official) {
    Devices result;
    result.subtitle=official?tr(TN_TEXT("正在切换到官方 Tailscale…"),TN_TEXT("Switching to official Tailscale…")):
        tr(TN_TEXT("正在切换到自带内核…"),TN_TEXT("Switching to bundled core…"));
    return result;
}
Devices Devices::from(Network net) {
    Devices result;
    result.backendKnown=true;
    result.coreVersion=nativeString(net.coreVersion);
    result.identity=std::move(net.identity);result.ipv4=net.pc;result.ipv6=std::move(net.ipv6);
    result.exitNodes=std::move(net.exitNodes);result.prefs=std::move(net.prefs);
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
    if(!net.pc.empty()){result.subtitle+=TN_TEXT(" · ");result.subtitle+=nativeString(net.pc);}
    result.devices.reserve(net.peers.size());
    for (auto& peer : net.peers) {
        auto address = nativeString(peer.ip);
        auto label = peer.name + nativeString(" · ") + address;
        result.devices.push_back({std::move(peer.key), std::move(label), std::move(peer.name), std::move(address), peer.android});
    }
    return result;
}

NativeString Devices::exitPeerLabel(const ExitPeer& node){
    auto text=node.name+nativeString(" · ")+nativeString(node.address());
    if(!node.online)text+=tr(TN_TEXT(" · 离线"),TN_TEXT(" · offline"));
    return text;
}
NativeString Devices::exitLabel() const {
    if(!prefs)return unavailable.get();
    if(!prefs->autoExit.empty())return NativeString(tr(TN_TEXT("自动 · "),TN_TEXT("Automatic · ")))+nativeString(prefs->autoExit);
    for(auto& node:exitNodes)if((!prefs->exitID.empty()&&node.id==prefs->exitID)||
            (!prefs->exitIP.empty()&&(node.ipv4==prefs->exitIP||node.ipv6==prefs->exitIP)))return exitPeerLabel(node);
    if(!prefs->usingExit())return noExit.get();
    return NativeString(tr(TN_TEXT("不可用 · "),TN_TEXT("Unavailable · ")))+nativeString(prefs->exitID.empty()?prefs->exitIP:prefs->exitID);
}
NativeString Devices::routeLabel() const {
    if(!prefs)return unavailable.get();
    return prefs->routes.empty()?NativeString(noRoutes.get()):nativeString(prefs->routes);
}

NativeString Devices::bypassLabel() const {
    if(official)return tr(TN_TEXT("官方内核不支持"),TN_TEXT("Official core does not support bypass"));
    if(!prefs)return unavailable.get();
    if(!prefs->bypassRoutes)return tr(TN_TEXT("此内核不支持"),TN_TEXT("Unsupported by this core"));
    const auto& rules=*prefs->bypassRoutes;
    size_t count=rules.empty()?0:1+std::count(rules.begin(),rules.end(),',');
    auto label=NativeString(tr(TN_TEXT("已配置 "),TN_TEXT("Configured: ")))+nativeString(std::to_string(count))+tr(TN_TEXT(" 条"),TN_TEXT(" rules"));
    if(!prefs->usingExit())label+=tr(TN_TEXT(" · 未选出口节点"),TN_TEXT(" · No exit node"));
    return label;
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
