// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "ui.hpp"
#include <span>
namespace tn::ui {
enum class Page { Settings, Network, Shares };
constexpr int pageWidthLimit(Page p){return p==Page::Shares?1000:maxPageWidth;}
inline constexpr Label sections[]={{TN_TEXT("设置"),TN_TEXT("Settings")},{TN_TEXT("网络"),TN_TEXT("Network")},{TN_TEXT("共享"),TN_TEXT("Shares")}};
// Shared information architecture. System pickers, drive letters and mount paths remain native.
enum class ShareArea { Local, Remote };
namespace share {
inline constexpr auto policyUrl=TN_TEXT("https://console.tailscale.com/admin/acls/file");
inline constexpr Label local{TN_TEXT("我共享的"),TN_TEXT("My shares")}, remote{TN_TEXT("共享给我的"),TN_TEXT("Shared with me")},
    add{TN_TEXT("添加文件夹"),TN_TEXT("Add folder")},
    browse{TN_TEXT("浏览共享"),TN_TEXT("Browse shares")}, mounts{TN_TEXT("挂载选项"),TN_TEXT("Mount options")},
    folders{TN_TEXT("共享文件夹"),TN_TEXT("Shared folders")}, networkFolders{TN_TEXT("网络文件夹"),TN_TEXT("Network folders")},
    noFolders{TN_TEXT("还没有共享文件夹"),TN_TEXT("No shared folders yet")},
    emptyHint{TN_TEXT("添加一个文件夹，让网络中的设备访问它。"),TN_TEXT("Add a folder to make it available on your network.")},
    networkHint{TN_TEXT("打开其他设备共享的文件夹。"),TN_TEXT("Open folders shared by other devices.")},
    more{TN_TEXT("更多操作"),TN_TEXT("More actions")},
    rename{TN_TEXT("重命名"),TN_TEXT("Rename")}, stop{TN_TEXT("停止共享"),TN_TEXT("Stop sharing")},
    firstRun{TN_TEXT("首次设置"),TN_TEXT("First-time setup")},
    checking{TN_TEXT("正在检查共享权限…"),TN_TEXT("Checking sharing permissions…")},
    permissionsUnknown{TN_TEXT("暂时无法确认共享权限。请检查网络连接及内核状态，然后刷新。"),TN_TEXT("Could not confirm sharing permissions. Check your connection and core status, then refresh.")},
    setupNote{TN_TEXT("打开配置文件，保留现有规则，合并下方的 Taildrive 配置。此规则允许同一 Tailscale 网络内的设备读取、修改或删除已共享的文件。"),TN_TEXT("Open the policy file and merge the Taildrive settings below, keeping your existing rules. Devices in this tailnet will be able to read, change, or delete files in shared folders.")},
    copyGrant{TN_TEXT("复制授权"),TN_TEXT("Copy rule")};
}
inline constexpr int pageCount=sizeof(sections)/sizeof(sections[0]);
inline constexpr const char* pageKeys[pageCount]={"settings","network","shares"};
inline Text backendResult(int code){
    switch(code){
    case 0:return tr(TN_TEXT("内核已切换。"),TN_TEXT("Backend switched."));
    case 3:return tr(TN_TEXT("请先完成安装或更新，再重试。"),TN_TEXT("Finish installation or updates, then retry."));
    case 4:return tr(TN_TEXT("目标服务未安装或无法验证；原连接未更改。"),TN_TEXT("Target missing or cannot be verified. Connection unchanged."));
    case 6:return tr(TN_TEXT("未能恢复原服务。请检查系统服务状态。"),TN_TEXT("Could not restore the original service. Check system services."));
    case 7:return tr(TN_TEXT("未获系统授权，未切换。"),TN_TEXT("Authorization was not granted. No switch made."));
    case 8:return tr(TN_TEXT("目标内核未就绪，已恢复原服务。"),TN_TEXT("Target not ready; original service restored."));
    default:return tr(TN_TEXT("未能完成切换，请刷新并检查系统服务。"),TN_TEXT("Switch did not complete. Refresh and check system services."));
    }
}
inline Text backendAction(bool official){return official?tr(TN_TEXT("切到自带内核"),TN_TEXT("Use bundled core")):tr(TN_TEXT("切到官方内核"),TN_TEXT("Use official core"));}
inline Text backendName(bool official,bool known=true){if(!known)return tr(TN_TEXT("当前：内核不可用"),TN_TEXT("Current: unavailable"));return official?tr(TN_TEXT("当前：官方 Tailscale"),TN_TEXT("Current: official Tailscale")):tr(TN_TEXT("当前：TailNova 自带内核"),TN_TEXT("Current: bundled TailNova core"));}
inline Text switchWarning(){return tr(TN_TEXT("会短暂断网；账号独立，停用另一内核服务。"),TN_TEXT("Brief disconnect. Separate accounts; the other core service will be disabled."));}
inline Text chooseBackend(){return tr(TN_TEXT("选择内核"),TN_TEXT("Choose core"));}
inline Text confirmSwitch(){return tr(TN_TEXT("确认切换"),TN_TEXT("Confirm switch"));}
inline Text switchTarget(bool official){return official?tr(TN_TEXT("官方 Tailscale"),TN_TEXT("Official Tailscale")):
    tr(TN_TEXT("TailNova 自带内核"),TN_TEXT("Bundled TailNova core"));}
inline bool needsCoreChoice(const Devices& model){return !model.backendKnown||(!model.serviceReady&&!model.official);}
// Shared content order and geometry, used by both native settings surfaces.
// Keep row definitions in one place, not in separate Windows and GTK layouts.
struct Group {Label title;std::span<const Control> controls;};
inline constexpr Control accountGroup[]={Control::Account,Control::Backend};
inline constexpr Control transferGroup[]={Control::Device,Control::Folder,Control::Shortcut};
inline constexpr Control applicationGroup[]={Control::Autostart,Control::AppUpdate,Control::CoreUpdate};
inline constexpr Control routingGroup[]={Control::ExitNode,Control::ExitLAN,Control::AdvertiseExit,Control::AdvertiseRoutes,Control::AcceptRoutes};
inline constexpr Control securityGroup[]={Control::AcceptDNS,Control::ShieldsUp};
inline constexpr Control addressGroup[]={Control::IPv4,Control::IPv6,Control::AdminConsole,Control::DNSConsole};
inline constexpr Group settingsGroups[]={
    {{TN_TEXT("账号与连接"),TN_TEXT("Account & connection")},accountGroup},
    {{TN_TEXT("剪贴板与文件"),TN_TEXT("Clipboard & files")},transferGroup},
    {{TN_TEXT("应用与更新"),TN_TEXT("Application & updates")},applicationGroup},
};
inline constexpr Group networkGroups[]={
    {{TN_TEXT("出口与路由"),TN_TEXT("Exit nodes & routes")},routingGroup},
    {{TN_TEXT("DNS 与安全"),TN_TEXT("DNS & security")},securityGroup},
    {{TN_TEXT("本机地址与管理"),TN_TEXT("Addresses & management")},addressGroup},
};
constexpr auto groups(Page page)->std::span<const Group>{
    if(page==Page::Settings)return settingsGroups;
    if(page==Page::Network)return networkGroups;
    return {};
}
constexpr Row rowFor(Control control){
    if(networkControl(control))return networkRows[int(control)-networkFirst];
    for(auto row:settings)if(row.control==control)return row;
    return {};
}
constexpr int groupHeight(const Group& group,bool compact){
    int height=0;for(auto control:group.controls)height+=rowHeight(rowFor(control),compact);return height;
}
constexpr int sectionHeight(Page page,bool compact){
    int height=headerHeight;
    for(auto& group:groups(page))height+=groupTitleHeight+groupHeight(group,compact)+groupGap;
    return height;
}
constexpr int rowTop(Page page,Control control,bool compact){
    int y=headerHeight;
    for(auto& group:groups(page)){
        y+=groupTitleHeight;
        for(auto item:group.controls){if(item==control)return y;y+=rowHeight(rowFor(item),compact);}
        y+=groupGap;
    }
    return y;
}
template<class View> void section(View& view,Page page,bool compact=false){
    view.header(page);int y=headerHeight;
    for(auto& group:groups(page)){
        view.group(group.title,y);y+=groupTitleHeight;
        view.card(y,groupHeight(group,compact));
        for(auto control:group.controls){
            auto row=rowFor(control);row.height=rowHeight(row,compact);
            view.row(row,y);y+=row.height;
        }
        y+=groupGap;
    }
}
inline NativeString deviceCountLabel(const Devices& model){
    if(model.state!=State::Connected)return {};
    return nativeString(std::to_string(model.count()))+tr(TN_TEXT(" 台可发送设备"),TN_TEXT(" sendable devices"));
}
}
