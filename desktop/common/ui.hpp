// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <algorithm>

namespace tn::ui {
using Text = const NativeChar*;
struct Label {
    Text zh, en;
    Text get() const { return tr(zh, en); }
};

inline constexpr Label select{TN_TEXT("选择"), TN_TEXT("Select")};
inline constexpr Label setKey{TN_TEXT("设置"), TN_TEXT("Set")};
inline constexpr Label change{TN_TEXT("更改…"), TN_TEXT("Change…")};
inline constexpr Label chooseFolder{TN_TEXT("选择接收文件夹"), TN_TEXT("Choose the receive folder")};
inline constexpr Label send{TN_TEXT("发送剪贴板"), TN_TEXT("Send clipboard")};
inline constexpr Label sendFilesLabel{TN_TEXT("发送文件"),TN_TEXT("Send files")};
inline constexpr Label sidebarToggle{TN_TEXT("展开或折叠侧栏"),TN_TEXT("Toggle sidebar")};
inline constexpr Label progressLabel{TN_TEXT("发送进度"),TN_TEXT("Send progress")};
inline constexpr Label receiveFolderLabel{TN_TEXT("接收目录"),TN_TEXT("Receive folder")};
inline constexpr Label openFolderLabel{TN_TEXT("打开接收目录"),TN_TEXT("Open receive folder")};
inline constexpr Label onlineLabel{TN_TEXT("在线"),TN_TEXT("Online")};
inline constexpr Label offlineLabel{TN_TEXT("离线"),TN_TEXT("Offline")};
inline constexpr Label sendModeLabel{TN_TEXT("发送方式"),TN_TEXT("Send mode")};
inline constexpr Label sendChooseEachTime{TN_TEXT("每次选择"),TN_TEXT("Choose each time")};
inline constexpr Label sendChecked{TN_TEXT("按勾选"),TN_TEXT("Use selected")};
inline constexpr Label noCheckedRecipients{TN_TEXT("请先在主页设备列表选择至少一台接收设备，或改为每次选择。"),TN_TEXT("Select at least one recipient on Home, or choose recipients each time.")};
inline constexpr Label noDevices{TN_TEXT("没有可用的在线设备。"), TN_TEXT("No online devices available.")};
inline constexpr Label autostartFailed{TN_TEXT("无法更新自动启动设置。"), TN_TEXT("Cannot update autostart.")};
inline constexpr Label transferFailed{
    TN_TEXT("发送失败。请检查设备、文件和 Taildrop，重试前请核对已收到的文件。"),
    TN_TEXT("Send failed. Check the device, files and Taildrop. Check what arrived before retrying.")};

// Logical units. Page margins stay fixed as the viewport grows.
constexpr int defaultWidth = 920, defaultHeight = 690, compactBelow = 500, minWidth = 280, minHeight = 180;
constexpr int compactInset = 10;
constexpr int navWide=176,navNarrow=56,toolbarHeight=48;
constexpr int inset = 24, gap = 12, sectionTop = 12;
constexpr int navCompactBelow = 690, groupTitleHeight = 25, groupGap = 20, actionWidth = 126;
constexpr int sidebarWidth(int width,bool collapsed=false){return collapsed||width<navCompactBelow?navNarrow:navWide;}
inline constexpr Label refreshAll{TN_TEXT("刷新全部"),TN_TEXT("Refresh all")};
inline constexpr Label refreshShort{TN_TEXT("刷新"),TN_TEXT("Refresh")};
inline constexpr Label refreshing{TN_TEXT("正在刷新…"),TN_TEXT("Refreshing…")};
enum class Control { Account, Folder, Drive, Autostart, AppUpdate, CoreUpdate, Shortcut,
    ExitNode, ExitLAN, BypassRoutes, AcceptDNS, AdvertiseRoutes, AdvertiseExit, AcceptRoutes, ShieldsUp, SSH, WebClient, AdminConsole, DNSConsole, IPv4, IPv6 };
inline constexpr int networkFirst=int(Control::ExitNode), networkCount=int(Control::IPv6)-networkFirst+1;
constexpr bool networkControl(Control c){return int(c)>=networkFirst;}
constexpr bool networkToggle(Control c){return c==Control::ExitLAN||c==Control::AcceptDNS||c==Control::AdvertiseExit||c==Control::AcceptRoutes||c==Control::ShieldsUp||c==Control::SSH||c==Control::WebClient;}
constexpr NetworkSetting setting(Control c){
    switch(c){
    case Control::ExitNode:return NetworkSetting::ExitNode;
    case Control::ExitLAN:return NetworkSetting::ExitLAN;
    case Control::BypassRoutes:return NetworkSetting::BypassRoutes;
    case Control::AcceptDNS:return NetworkSetting::AcceptDNS;
    case Control::AdvertiseRoutes:return NetworkSetting::AdvertiseRoutes;
    case Control::AdvertiseExit:return NetworkSetting::AdvertiseExit;
    case Control::AcceptRoutes:return NetworkSetting::AcceptRoutes;
    case Control::SSH:return NetworkSetting::SSH;
    case Control::WebClient:return NetworkSetting::WebClient;
    default:return NetworkSetting::ShieldsUp;
    }
}
inline constexpr auto adminUrl=TN_TEXT("https://login.tailscale.com/admin/machines");
inline constexpr auto dnsUrl=TN_TEXT("https://login.tailscale.com/admin/dns");
inline constexpr Label routeHelp{TN_TEXT("输入 IPv4/IPv6 CIDR 网段，多个用逗号分隔；留空停止发布子网。"),TN_TEXT("Enter comma-separated IPv4/IPv6 CIDR subnets. Leave blank to stop advertising subnets.")};
inline constexpr Label routeApproval{TN_TEXT("发布后需通过管理台批准"),TN_TEXT("Requires admin approval after advertising")};
inline constexpr Label noExit{TN_TEXT("不使用出口节点"),TN_TEXT("No exit node")};
inline constexpr Label noRoutes{TN_TEXT("未发布子网"),TN_TEXT("No subnets advertised")};
inline constexpr Label unavailable{TN_TEXT("暂不可用"),TN_TEXT("Unavailable")};
struct Row {
    Control control;
    Label label;
    int height;
};
constexpr Row settings[] = {
    {Control::Account, {TN_TEXT("账号"), TN_TEXT("Account")}, 62},
    {Control::Folder, {TN_TEXT("接收文件夹"), TN_TEXT("Receive folder")}, 60},
    {Control::Autostart, {TN_TEXT("开机自启动"), TN_TEXT("Start at boot")}, 52},
    {Control::AppUpdate, {TN_TEXT("TailNova 版本"), TN_TEXT("TailNova version")}, 60},
    {Control::CoreUpdate, {TN_TEXT("Tailscale 内核"), TN_TEXT("Tailscale core")}, 60},
    {Control::Shortcut, {TN_TEXT("设置快捷键"), TN_TEXT("Set shortcut")}, 60},
};
constexpr Row networkRows[] = {
    {Control::ExitNode, {TN_TEXT("选择出口节点"),TN_TEXT("Choose exit node")}, 64},
    {Control::ExitLAN, {TN_TEXT("出口节点局域网访问"),TN_TEXT("Exit node LAN access")}, 58},
    {Control::BypassRoutes, {TN_TEXT("绕行规则"),TN_TEXT("Bypass rules")}, 64},
    {Control::AcceptDNS, {TN_TEXT("接受 Tailscale DNS"),TN_TEXT("Accept Tailscale DNS")}, 58},
    {Control::AdvertiseRoutes, {TN_TEXT("发布子网路由"),TN_TEXT("Advertise subnet routes")}, 64},
    {Control::AdvertiseExit, {TN_TEXT("将本机设为出口节点"),TN_TEXT("Run as an exit node")}, 62},
    {Control::AcceptRoutes, {TN_TEXT("接受子网路由"),TN_TEXT("Accept subnet routes")}, 58},
    {Control::ShieldsUp, {TN_TEXT("阻止入站连接"),TN_TEXT("Block incoming connections")}, 58},
    {Control::SSH, {TN_TEXT("Tailscale SSH"),TN_TEXT("Tailscale SSH")}, 58},
    {Control::WebClient, {TN_TEXT("Tailscale Web 客户端"),TN_TEXT("Tailscale web client")}, 58},
    {Control::AdminConsole, {TN_TEXT("管理控制台"),TN_TEXT("Admin console")}, 60},
    {Control::DNSConsole, {TN_TEXT("DNS 控制台"),TN_TEXT("DNS console")}, 60},
    {Control::IPv4, {TN_TEXT("本机 IPv4 地址"),TN_TEXT("This device's IPv4")}, 60},
    {Control::IPv6, {TN_TEXT("本机 IPv6 地址"),TN_TEXT("This device's IPv6")}, 60},
};
static_assert(std::size(networkRows)==networkCount);
// GTK negotiates row heights with the theme. Direct2D uses logical pixels.
constexpr int rowHeight(const Row& row, bool compact) {
    return compact && row.control != Control::Autostart ? (networkToggle(row.control)?76:96) : row.height;
}

enum TrayAction { Open = 1, Send, Separator, Quit, Progress, Files, ReceiveFolder };
struct MenuItem { TrayAction action; Label label; };
constexpr MenuItem tray[] = {
    {Open, {TN_TEXT("打开 TailNova"), TN_TEXT("Open TailNova")}},
    {Send, send},
    {Files, sendFilesLabel},
    {ReceiveFolder, openFolderLabel},
    {Progress, progressLabel},
    {Separator, {TN_TEXT(""), TN_TEXT("")}},
    {Quit, {TN_TEXT("退出 TailNova"), TN_TEXT("Quit TailNova")}},
};
template<class Show, class Capture, class SendFiles, class OpenFolder, class ShowProgress, class Exit>
void activate(int id, Show show, Capture capture, SendFiles files, OpenFolder folder, ShowProgress progress, Exit quit) {
    switch (id) {
    case Open: show(); break;
    case Send: capture(); break;
    case Files: files(); break;
    case ReceiveFolder: folder(); break;
    case Progress: progress(); break;
    case Quit: quit(); break;
    }
}

Text appVersion();

enum class State { Loading, Connected, Offline, Failed };
struct Device {
    string key;
    NativeString label; // compact, single-line presentation
    NativeString name, address;
    bool mobile = false;
    bool online = true;
    bool file=false,text=false;
    int taildropTarget=0;string textReason;
    bool canSend(bool isText)const{return online&&(isText?text:file);}
    bool operator==(const Device&)const=default;
    Text presence()const{
        if(!online)return offlineLabel.get();
        if(file&&text)return onlineLabel.get();
        if(file)return tr(TN_TEXT("在线 · 仅文件"),TN_TEXT("Online · Files only"));
        if(text)return tr(TN_TEXT("在线 · 仅文本"),TN_TEXT("Online · Text only"));
        return tr(TN_TEXT("在线 · 不可接收"),TN_TEXT("Online · Cannot receive"));
    }
    NativeString capabilityLabel()const;
    NativeString fullLabel()const{return label+TN_TEXT(" · ")+capabilityLabel();}
};

// Real sendable peers and display-only offline peers stay separate. The
// temporary picker only uses the online list; remembered keys live in settings.
struct Devices {
    State state = State::Loading;
    NativeString subtitle = tr(TN_TEXT("正在检查 Tailscale…"), TN_TEXT("Checking Tailscale…"));
    vector<Device> devices,offlineDevices;

    string identity, ipv4, ipv6,session;
    int protocol=0;
    bool bypassRunning=false, sshSupported=false, webClientSupported=false;
    vector<string> bypassStates;
    string bypassSnapshot;
    vector<ExitPeer> exitNodes;
    std::optional<NetworkPrefs> prefs;
    bool operator==(const Devices&)const=default;
    bool networkEditable() const { return signedIn&&!identity.empty()&&prefs.has_value(); }
    NativeString emptyMessage() const;
    bool canChange(Control) const;
    NativeString networkHint(Control) const;
    NativeString exitLabel() const;
    NativeString routeLabel() const;
    string_view bypassState(size_t i)const{ if(!bypassRunning)return "stopped"; return prefs&&prefs->bypassRoutes&&*prefs->bypassRoutes==bypassSnapshot&&i<bypassStates.size()?string_view(bypassStates[i]):string_view{}; }
    NativeString bypassLabel() const;
    bool bypassEditable() const {return networkEditable()&&prefs->bypassRoutes.has_value();}
    static NativeString exitPeerLabel(const ExitPeer&);
    static Devices load(bool withPrefs=false);
    static Devices from(Network net);
    Text unavailableReason(std::optional<bool> text={}) const {
        if(state==State::Connected&&!devices.empty()&&text)
            return *text?tr(TN_TEXT("在线设备均无法接收文本。"),TN_TEXT("No online device can receive text.")):
                tr(TN_TEXT("在线设备均无法接收文件。"),TN_TEXT("No online device can receive files."));
        return state == State::Connected ? noDevices.get() : subtitle.c_str();
    }
    NativeString coreVersion, accountEmail;
    Text accountLabel() const {
        if(signedIn)return accountEmail.empty()?tr(TN_TEXT("已登录"),TN_TEXT("Signed in")):accountEmail.c_str();
        return serviceReady?tr(TN_TEXT("未登录"),TN_TEXT("Not signed in")):tr(TN_TEXT("核心不可用"),TN_TEXT("Core unavailable"));
    }
    Text coreVersionLabel() const { return coreVersion.empty() ? tr(TN_TEXT("版本暂不可用"),TN_TEXT("Version unavailable")) : coreVersion.c_str(); }
    bool signedIn=false;
    bool serviceReady=false;
    bool busy() const { return state == State::Loading; }
    bool available() const { return state==State::Connected&&std::any_of(devices.begin(),devices.end(),[](auto& d){return d.file||d.text;}); }
    bool available(bool isText)const{return state==State::Connected&&std::any_of(devices.begin(),devices.end(),[&](auto& d){return d.canSend(isText);});}
    int count() const { return int(devices.size()); }
    int totalCount() const {return count()+int(offlineDevices.size());}
    const Device* device(int index) const {
        if(index<0||index>=totalCount())return nullptr;
        return index<count()?&devices[index]:&offlineDevices[index-count()];
    }
    NativeString recipientName(const string& key)const{
        for(const auto& d:devices)if(d.key==key)return d.name.empty()?d.label:d.name;
        return nativeString(key);
    }
    PeerKeys onlineSelection(const PeerKeys&,std::optional<bool> isText={}) const;
    const string* onlineChoice(int index,bool isText) const {
        return state==State::Connected&&index>=0&&index<count()&&devices[index].canSend(isText)?&devices[index].key:nullptr;
    }
};
} // namespace tn::ui
