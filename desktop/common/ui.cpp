// SPDX-License-Identifier: BSD-3-Clause
#include "ui.hpp"
#include "bypass.hpp"
#include <algorithm>

namespace tn::ui {
Text appVersion() { static const auto value=nativeString(TN_APP_VERSION); return value.c_str(); }

namespace {
// The status response already contains authoritative capability reasons.
// Unrecognized values (including "ready" when the local check rejected a
// peer) must not imply that a particular policy or protocol caused rejection.
Text textCapabilityReason(string_view reason){
    if(reason=="identity")return tr(TN_TEXT("身份不可用"),TN_TEXT("identity unavailable"));
    if(reason=="stopped")return tr(TN_TEXT("核心未运行"),TN_TEXT("core not running"));
    if(reason=="offline")return tr(TN_TEXT("离线"),TN_TEXT("offline"));
    if(reason=="tagged")return tr(TN_TEXT("标签设备"),TN_TEXT("tagged device"));
    if(reason=="other-account")return tr(TN_TEXT("不同账号"),TN_TEXT("different account"));
    if(reason=="unsupported-os")return tr(TN_TEXT("系统不支持"),TN_TEXT("unsupported OS"));
    if(reason=="unsupported-protocol")return tr(TN_TEXT("对端核心协议不兼容"),TN_TEXT("peer core protocol mismatch"));
    if(reason=="no-ipv4")return tr(TN_TEXT("无可用 IPv4 地址"),TN_TEXT("no usable IPv4 address"));
    return tr(TN_TEXT("不可用"),TN_TEXT("unavailable"));
}
Text fileCapabilityReason(int reason){
    // ipnstate.TaildropTargetStatus, not a capability bitmask.
    switch(reason){
    case 2:return tr(TN_TEXT("网络状态不可用"),TN_TEXT("network state unavailable"));
    case 3:return tr(TN_TEXT("核心未运行"),TN_TEXT("core not running"));
    case 4:return tr(TN_TEXT("策略不允许"),TN_TEXT("policy disallows transfer"));
    case 5:return tr(TN_TEXT("离线"),TN_TEXT("offline"));
    case 6:return tr(TN_TEXT("身份不可用"),TN_TEXT("identity unavailable"));
    case 7:return tr(TN_TEXT("系统不支持"),TN_TEXT("unsupported OS"));
    case 8:return tr(TN_TEXT("接收接口不可用"),TN_TEXT("peer API unavailable"));
    case 9:return tr(TN_TEXT("不同账号"),TN_TEXT("different account"));
    default:return tr(TN_TEXT("不可用"),TN_TEXT("unavailable"));
    }
}
}
NativeString Device::capabilityLabel()const{
    if(!online)return offlineLabel.get();
    if(file&&text)return tr(TN_TEXT("文件 · 文本"),TN_TEXT("Files · text"));
    NativeString result=file?tr(TN_TEXT("仅文件"),TN_TEXT("Files only")):
        text?tr(TN_TEXT("仅文本"),TN_TEXT("Text only")):tr(TN_TEXT("不可接收"),TN_TEXT("Cannot receive"));
    if(!file){result+=tr(TN_TEXT(" · 文件："),TN_TEXT(" · Files: "));result+=fileCapabilityReason(taildropTarget);}
    if(!text){result+=tr(TN_TEXT(" · 文本："),TN_TEXT(" · Text: "));result+=textCapabilityReason(textReason);}
    return result;
}

Devices Devices::load(bool withPrefs) {
    try {
        auto net=status(0,true,withPrefs);
        return from(std::move(net));
    } catch (...) {
        Devices result;
        result.state = State::Failed;
        result.subtitle=tr(TN_TEXT("暂时无法连接内核"),TN_TEXT("Core unavailable"));
        return result;
    }
}

Devices Devices::from(Network net) {
    Devices result;
    result.coreVersion=nativeString(net.coreVersion);
    result.bypassRunning=net.backend=="Running";
    result.sshSupported=net.sshSupported;result.webClientSupported=net.webClientSupported;
    result.bypassStates=std::move(net.bypassStates);
    try{if(!net.bypassSnapshot.empty())result.bypassSnapshot=normalizeBypassRoutes(net.bypassSnapshot);}catch(const Error&){}
    result.session=std::move(net.session);result.protocol=net.protocol;
    result.identity=std::move(net.identity);result.ipv4=net.pc;result.ipv6=std::move(net.ipv6);
    result.exitNodes=std::move(net.exitNodes);result.prefs=std::move(net.prefs);
    result.signedIn=net.hasAccount;
    if(result.signedIn)result.accountEmail=nativeString(net.accountEmail);
    result.serviceReady=!net.backend.empty();
    if (!net.online) {
        result.state = State::Offline;
        result.subtitle = net.backend=="NeedsLogin" ? tr(TN_TEXT("等待登录"),TN_TEXT("Not signed in")) :
            net.backend=="NeedsMachineAuth" ? tr(TN_TEXT("等待设备审批"),TN_TEXT("Device approval required")) :
            tr(TN_TEXT("网络未连接"),TN_TEXT("Network disconnected"));
    }else{
        result.state = State::Connected;
        result.subtitle = tr(TN_TEXT("已连接"), TN_TEXT("Connected"));
        if(!net.pc.empty()){result.subtitle+=TN_TEXT(" · ");result.subtitle+=nativeString(net.pc);}
    }
    auto append=[&](Peer& peer,bool online){
        auto address=nativeString(peer.ip);
        auto label=peer.name;
        if(!address.empty())label+=nativeString(" · ")+address;
        (online?result.devices:result.offlineDevices).push_back({std::move(peer.key),std::move(label),
            std::move(peer.name),std::move(address),peer.android,online,online&&peer.file,online&&peer.text,peer.taildropTarget,std::move(peer.textReason)});
    };
    if(net.online){
        result.devices.reserve(net.peers.size());
        for(auto& peer:net.peers)append(peer,true);
    }
    // On an unavailable local connection never offer a remote as sendable,
    // even if a cached remote status reported Online.
    if(net.hasAccount){
        result.offlineDevices.reserve(net.offlinePeers.size()+(net.online?0:net.peers.size()));
        for(auto& peer:net.offlinePeers)append(peer,false);
        if(!net.online)for(auto& peer:net.peers)append(peer,false);
    }else if(net.online){
        for(auto& peer:net.offlinePeers)append(peer,false);
    }
    return result;
}

PeerKeys Devices::onlineSelection(const PeerKeys& selected,std::optional<bool> isText) const {
    PeerKeys keys;
    if(state!=State::Connected)return keys;
    for(const auto& key:selected){
        if(std::count_if(devices.begin(),devices.end(),[&](const Device& d){return d.key==key&&(isText?d.canSend(*isText):d.online&&(d.file||d.text));})==1)
            togglePeerKey(keys,key,true);
    }
    return keys;
}

NativeString Devices::emptyMessage() const {
    if(busy())return refreshing.get();
    if(state==State::Connected)return tr(TN_TEXT("没有其他 Tailnet 设备"),TN_TEXT("No other tailnet devices"));
    if(serviceReady&&!signedIn)return tr(TN_TEXT("在设置中登录以查看设备"),TN_TEXT("Sign in from Settings to see devices"));
    return tr(TN_TEXT("连接网络后查看设备"),TN_TEXT("Connect to see devices"));
}
bool Devices::canChange(Control c) const {
    if(!networkEditable()||!networkControl(c)||c>Control::WebClient)return false;
    switch(c){
    case Control::ExitLAN:return prefs->usingExit();
    case Control::ExitNode:return !prefs->advertiseExit||prefs->usingExit();
    case Control::AdvertiseExit:return !prefs->usingExit()||prefs->advertiseExit;
    case Control::BypassRoutes:return bypassEditable();
    case Control::SSH:return sshSupported;
    case Control::WebClient:return webClientSupported;
    default:return true;
    }
}
NativeString Devices::networkHint(Control c) const {
    if((c==Control::SSH&&!sshSupported)||(c==Control::WebClient&&!webClientSupported))return tr(TN_TEXT("当前核心不支持"),TN_TEXT("Unsupported by this core"));
    if(!networkEditable())return unavailable.get();
    switch(c){
    case Control::ExitNode:
        if(!canChange(c))return tr(TN_TEXT("请先关闭本机出口"),TN_TEXT("Stop offering this device as an exit first"));
        return exitLabel();
    case Control::ExitLAN:
        if(!canChange(c))return tr(TN_TEXT("需先选择出口节点"),TN_TEXT("Choose an exit node first"));
        break;
    case Control::BypassRoutes:return bypassLabel();
    case Control::AdvertiseExit:
        if(!canChange(c))return tr(TN_TEXT("请先取消所选出口节点"),TN_TEXT("Clear the selected exit node first"));
        if(prefs->advertiseExit)return tr(TN_TEXT("已发布 · 请在管理台检查审批"),TN_TEXT("Advertised · Check approval in admin"));
        return tr(TN_TEXT("未启用 · 发布后需审批"),TN_TEXT("Off · Requires admin approval"));
    case Control::AdvertiseRoutes:
        if(!prefs->routes.empty())return NativeString(tr(TN_TEXT("请核对审批 · "),TN_TEXT("Check approval · ")))+routeLabel();
        return routeLabel();
    default:break;
    }
    return prefs->enabled(setting(c))?tr(TN_TEXT("已启用"),TN_TEXT("On")):tr(TN_TEXT("未启用"),TN_TEXT("Off"));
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
    if(!prefs)return unavailable.get();
    if(!prefs->bypassRoutes)return tr(TN_TEXT("此内核不支持"),TN_TEXT("Unsupported by this core"));
    auto rules=bypassRules(*prefs->bypassRoutes);
    if(rules.empty())return tr(TN_TEXT("未配置"),TN_TEXT("No rules"));
    size_t off=0,active=0;
    for(size_t i=0;i<rules.size();++i){
        if(!rules[i].enabled)++off;
        else if(bypassState(i)=="active")++active;
    }
    auto count=[](size_t n){return nativeString(std::to_string(n));};
    auto label=count(active)+tr(TN_TEXT(" 生效 · "),TN_TEXT(" active · "))+count(rules.size()-active-off)
        +tr(TN_TEXT(" 等待 · "),TN_TEXT(" pending · "))+count(off)+tr(TN_TEXT(" 关闭"),TN_TEXT(" off"));
    return label;
}

} // namespace tn::ui
