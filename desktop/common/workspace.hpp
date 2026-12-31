// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "ui.hpp"
#include <span>
namespace tn::ui {
enum class Page { Home, Network, Shares, Settings };
inline constexpr Label sections[]={{TN_TEXT("主页"),TN_TEXT("Home")},{TN_TEXT("网络"),TN_TEXT("Network")},{TN_TEXT("共享"),TN_TEXT("Shares")},{TN_TEXT("设置"),TN_TEXT("Settings")}};
inline constexpr int homeDeviceHeight=60,homeQuickHeight=38;
inline constexpr int homeConnectionHeight=60,homeModeHeight=78;
struct HomeLayout {
    int connection,clipboard,files,mode,devices,bottom;
};
constexpr HomeLayout homeLayout(int count,int identityHeight){
    const int clipboard=sectionTop+identityHeight+12;
    const int files=clipboard+homeQuickHeight+8;
    const int mode=files+homeQuickHeight+12;
    const int devices=mode+homeModeHeight;
    return {sectionTop,clipboard,files,mode,devices,devices+std::max(1,count)*homeDeviceHeight+16};
}
constexpr int homeHeight(int count){
    return homeLayout(count,homeConnectionHeight).bottom;
}
// A pending edit never replaces the last confirmed preference. Approval
// of advertised routes is not exposed by NetworkPrefs.
struct NetworkFeedback {
    std::optional<NetworkSetting> target;
    string scope;
    bool failed=false;
    NativeString reason;
    void begin(NetworkSetting edit,const string& identity){target=edit;scope=identity;failed=false;reason.clear();}
    void complete(bool success,const NativeString& error={}){
        if(success)*this={};else {failed=true;reason=error;}
    }
    bool matches(const Devices& model,Control control)const{
        return target&&scope==model.identity&&networkControl(control)&&control<=Control::WebClient&&setting(control)==*target;
    }
    NativeString detail(const Devices& model,Control control)const{
        if(matches(model,control)&&failed&&!reason.empty())return reason;
        if(matches(model,control))return failed?tr(TN_TEXT("应用失败，请检查设置后重试"),TN_TEXT("Apply failed. Check and retry.")):
            tr(TN_TEXT("正在应用…"),TN_TEXT("Applying…"));
        return model.networkHint(control);
    }
};

// Shared information architecture. System pickers remain native.
namespace share {
inline constexpr auto policyUrl=TN_TEXT("https://console.tailscale.com/admin/acls/file");
inline constexpr auto webdavAddress=TN_TEXT("http://100.100.100.100:8080/");
inline constexpr Label webdavLabel{TN_TEXT("WebDAV 地址"),TN_TEXT("WebDAV address")};
inline constexpr Label accessEnabled{TN_TEXT("访问已开通"),TN_TEXT("Access enabled")};
inline constexpr Label copyWebdav{TN_TEXT("复制地址"),TN_TEXT("Copy address")};
inline constexpr Label webdavCopied{TN_TEXT("WebDAV 地址已复制。"),TN_TEXT("WebDAV address copied.")};
inline constexpr Label confirmStop{TN_TEXT("确认停止共享"),TN_TEXT("Confirm stop sharing")};
inline constexpr Label stopHint{TN_TEXT("停止共享只撤销共享，不会删除本地文件。"),TN_TEXT("Devices will lose access. Local files will stay on this computer.")};
inline constexpr Label add{TN_TEXT("添加文件夹"),TN_TEXT("Add folder")},
    noFolders{TN_TEXT("还没有共享文件夹"),TN_TEXT("No shared folders yet")},
    emptyHint{TN_TEXT("添加一个文件夹，让网络中的设备访问它。"),TN_TEXT("Add a folder to make it available on your network.")},
    rename{TN_TEXT("重命名"),TN_TEXT("Rename")}, stop{TN_TEXT("停止共享"),TN_TEXT("Stop sharing")},
    firstRun{TN_TEXT("首次设置"),TN_TEXT("First-time setup")},
    checking{TN_TEXT("正在检查共享权限…"),TN_TEXT("Checking sharing permissions…")},
    permissionsUnknown{TN_TEXT("暂时无法确认共享权限。请检查网络连接及内核状态，然后刷新。"),TN_TEXT("Could not confirm sharing permissions. Check your connection and core status, then refresh.")},
    setupNote{TN_TEXT("打开配置文件，保留现有规则，合并下方的 Taildrive 配置。此规则允许同一 Tailscale 网络内的设备读取、修改或删除已共享的文件。"),TN_TEXT("Open the policy file and merge the Taildrive settings below, keeping your existing rules. Devices in this tailnet will be able to read, change, or delete files in shared folders.")},
    copyGrant{TN_TEXT("复制授权"),TN_TEXT("Copy rule")};
}
inline constexpr int pageCount=sizeof(sections)/sizeof(sections[0]);
inline constexpr const char* pageKeys[pageCount]={"home","network","shares","settings"};
// Only an actually active official service blocks our private core. The
// settings and identity of the official client are never changed.
inline constexpr Label conflictWarning{
    TN_TEXT("检测到官方 Tailscale 服务正在运行。为避免冲突，TailNova 网络服务将停止。"),
    TN_TEXT("The official Tailscale service is active. TailNova will stop its own network service to avoid a conflict.")
};
inline constexpr Label copyStopCommand{TN_TEXT("复制停止命令"),TN_TEXT("Copy stop command")};
inline constexpr Label copyStartCommand{TN_TEXT("复制启动命令"),TN_TEXT("Copy start command")};
inline constexpr Label commandCopied{TN_TEXT("命令已复制。"),TN_TEXT("Command copied.")};
#ifdef _WIN32
inline constexpr auto stopOfficialCommand=TN_TEXT("Stop-Service -Name Tailscale");
inline constexpr auto startCoreCommand=TN_TEXT("Start-Service -Name TailNovaCore");
inline constexpr Label conflictAdvice{
    TN_TEXT("如需使用 TailNova，请在管理员 PowerShell 中依次执行：\nStop-Service -Name Tailscale\nStart-Service -Name TailNovaCore"),
    TN_TEXT("To use TailNova, run in elevated PowerShell, in order:\nStop-Service -Name Tailscale\nStart-Service -Name TailNovaCore")
};
inline constexpr Label coreStartAdvice{
    TN_TEXT("若 TailNova 服务未启动，请在管理员 PowerShell 中执行：\nStart-Service -Name TailNovaCore"),
    TN_TEXT("If the TailNova service has not started, run in elevated PowerShell:\nStart-Service -Name TailNovaCore")
};
#else
inline constexpr auto stopOfficialCommand=TN_TEXT("sudo systemctl stop tailscaled.service");
inline constexpr auto startCoreCommand=TN_TEXT("sudo systemctl start tailnova-core.service");
inline constexpr Label conflictAdvice{
    TN_TEXT("如需使用 TailNova，请在终端依次执行：\nsudo systemctl stop tailscaled.service\nsudo systemctl start tailnova-core.service"),
    TN_TEXT("To use TailNova, run in a terminal, in order:\nsudo systemctl stop tailscaled.service\nsudo systemctl start tailnova-core.service")
};
inline constexpr Label coreStartAdvice{
    TN_TEXT("若 TailNova 服务未启动，请在终端执行：\nsudo systemctl start tailnova-core.service"),
    TN_TEXT("If the TailNova service has not started, run in a terminal:\nsudo systemctl start tailnova-core.service")
};
#endif
inline NativeString conflictMessage(){
    return NativeString(conflictWarning.get())+TN_TEXT("\n\n")+conflictAdvice.get();
}
// Shared content order and geometry, used by both native settings surfaces.
// Keep row definitions in one place, not in separate Windows and GTK layouts.
struct Group {Label title;std::span<const Control> controls;};
inline constexpr Control accountGroup[]={Control::Account,Control::IPv4,Control::IPv6,Control::Autostart};
inline constexpr Control transferGroup[]={Control::Folder,Control::Shortcut};
inline constexpr Control updateGroup[]={Control::AppUpdate,Control::CoreUpdate};
inline constexpr Control exitGroup[]={Control::ExitNode,Control::ExitLAN,Control::BypassRoutes,Control::AdvertiseExit};
inline constexpr Control subnetGroup[]={Control::AcceptRoutes,Control::AdvertiseRoutes};
inline constexpr Control securityGroup[]={Control::AcceptDNS,Control::ShieldsUp,Control::SSH,Control::WebClient};
inline constexpr Control managementGroup[]={Control::AdminConsole,Control::DNSConsole};
inline constexpr Group settingsGroups[]={
    {{TN_TEXT("账号与启动"),TN_TEXT("Account & startup")},accountGroup},
    {{TN_TEXT("文件与剪贴板"),TN_TEXT("Files & clipboard")},transferGroup},
    {{TN_TEXT("版本与更新"),TN_TEXT("Versions & updates")},updateGroup},
};
inline constexpr Group networkGroups[]={
    {{TN_TEXT("出口节点"),TN_TEXT("Exit node")},exitGroup},
    {{TN_TEXT("子网路由"),TN_TEXT("Subnet routes")},subnetGroup},
    {{TN_TEXT("DNS 与安全"),TN_TEXT("DNS & security")},securityGroup},
    {{TN_TEXT("管理控制台"),TN_TEXT("Administration")},managementGroup},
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
constexpr int sectionHeight(std::span<const Group> items,bool compact){
    int height=sectionTop;
    for(auto& group:items)height+=groupTitleHeight+groupHeight(group,compact)+groupGap;
    return height;
}
constexpr int sectionHeight(Page page,bool compact){return sectionHeight(groups(page),compact);}
constexpr int rowTop(Page page,Control control,bool compact){
    int y=sectionTop;
    for(auto& group:groups(page)){
        y+=groupTitleHeight;
        for(auto item:group.controls){if(item==control)return y;y+=rowHeight(rowFor(item),compact);}
        y+=groupGap;
    }
    return y;
}
template<class View> void section(View& view,std::span<const Group> items,bool compact=false,int y=sectionTop){
    for(auto& group:items){
        view.group(group.title,y);y+=groupTitleHeight;
        view.card(y,groupHeight(group,compact));
        for(auto control:group.controls){
            auto row=rowFor(control);row.height=rowHeight(row,compact);
            view.row(row,y);y+=row.height;
        }
        y+=groupGap;
    }
}

}
