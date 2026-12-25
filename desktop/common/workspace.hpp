// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "ui.hpp"
#include <span>
namespace tn::ui {
enum class Page { Settings, Network, Shares };
constexpr int pageWidthLimit(Page p){return p==Page::Shares?1000:maxPageWidth;}
inline constexpr Label sections[]={{TN_TEXT("设置"),TN_TEXT("Settings")},{TN_TEXT("网络"),TN_TEXT("Network")},{TN_TEXT("共享"),TN_TEXT("Shares")}};
// Shared information architecture. System pickers remain native.
enum class ShareArea { Local, Remote };
namespace share {
inline constexpr auto policyUrl=TN_TEXT("https://console.tailscale.com/admin/acls/file");
inline constexpr auto webdavAddress=TN_TEXT("http://100.100.100.100:8080/");
inline constexpr Label copyWebdav{TN_TEXT("复制 WebDAV 地址"),TN_TEXT("Copy WebDAV address")};
inline constexpr Label local{TN_TEXT("我共享的"),TN_TEXT("My shares")}, remote{TN_TEXT("共享给我的"),TN_TEXT("Shared with me")},
    add{TN_TEXT("添加文件夹"),TN_TEXT("Add folder")},
    folders{TN_TEXT("共享文件夹"),TN_TEXT("Shared folders")},
    noFolders{TN_TEXT("还没有共享文件夹"),TN_TEXT("No shared folders yet")},
    emptyHint{TN_TEXT("添加一个文件夹，让网络中的设备访问它。"),TN_TEXT("Add a folder to make it available on your network.")},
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
inline constexpr Label conflictWarning{TN_TEXT("检测到官方 Tailscale 服务冲突，请自行处理。"),TN_TEXT("Official Tailscale service conflict detected. Resolve it manually.")};
// Shared content order and geometry, used by both native settings surfaces.
// Keep row definitions in one place, not in separate Windows and GTK layouts.
struct Group {Label title;std::span<const Control> controls;};
inline constexpr Control accountGroup[]={Control::Account};
inline constexpr Control transferGroup[]={Control::Device,Control::Folder,Control::Shortcut};
inline constexpr Control applicationGroup[]={Control::Autostart,Control::AppUpdate,Control::CoreUpdate};
inline constexpr Control routingGroup[]={Control::ExitNode,Control::ExitLAN,Control::BypassRoutes,Control::AdvertiseExit,Control::AdvertiseRoutes,Control::AcceptRoutes};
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
