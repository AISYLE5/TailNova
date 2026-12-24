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
    refresh{TN_TEXT("刷新"),TN_TEXT("Refresh")}, add{TN_TEXT("添加文件夹"),TN_TEXT("Add folder")},
    browse{TN_TEXT("浏览共享"),TN_TEXT("Browse shares")}, mounts{TN_TEXT("挂载选项"),TN_TEXT("Mount options")},
    folders{TN_TEXT("共享文件夹"),TN_TEXT("Shared folders")}, networkFolders{TN_TEXT("网络文件夹"),TN_TEXT("Network folders")},
    noFolders{TN_TEXT("还没有共享文件夹"),TN_TEXT("No shared folders yet")},
    emptyHint{TN_TEXT("添加一个文件夹，让网络中的设备访问它。"),TN_TEXT("Add a folder to make it available on your network.")},
    networkHint{TN_TEXT("打开其他设备共享的文件夹。"),TN_TEXT("Open folders shared by other devices.")},
    more{TN_TEXT("更多操作"),TN_TEXT("More actions")},
    rename{TN_TEXT("重命名"),TN_TEXT("Rename")}, stop{TN_TEXT("停止共享"),TN_TEXT("Stop sharing")},
    firstRun{TN_TEXT("首次设置"),TN_TEXT("First-time setup")},
    setupNote{TN_TEXT("打开配置文件，保留现有规则，合并下方的 Taildrive 配置。此规则允许同一 Tailscale 网络内的设备读取、修改或删除已共享的文件。"),TN_TEXT("Open the policy file and merge the Taildrive settings below, keeping your existing rules. Devices in this tailnet will be able to read, change, or delete files in shared folders.")},
    copyGrant{TN_TEXT("复制授权"),TN_TEXT("Copy rule")};
}
inline constexpr int pageCount=sizeof(sections)/sizeof(sections[0]);
inline constexpr const char* pageKeys[pageCount]={"settings","network","shares"};
inline Text backendResult(int code){
    switch(code){
    case 0:return tr(TN_TEXT("内核已切换。"),TN_TEXT("Backend switched."));
    case 3:return tr(TN_TEXT("请先完成安装或更新，再重试。"),TN_TEXT("Finish installation or updates, then retry."));
    case 4:return tr(TN_TEXT("目标服务未安装或已禁用；原连接未更改。"),TN_TEXT("Target missing or disabled. Connection unchanged."));
    case 6:return tr(TN_TEXT("未能恢复原服务。请检查系统服务状态。"),TN_TEXT("Could not restore the original service. Check system services."));
    case 7:return tr(TN_TEXT("未获系统授权，未切换。"),TN_TEXT("Authorization was not granted. No switch made."));
    case 8:return tr(TN_TEXT("目标内核未就绪，已恢复原服务。"),TN_TEXT("Target not ready; original service restored."));
    default:return tr(TN_TEXT("未能完成切换，请刷新并检查系统服务。"),TN_TEXT("Switch did not complete. Refresh and check system services."));
    }
}
inline Text backendAction(bool official){return official?tr(TN_TEXT("切到自带内核"),TN_TEXT("Use bundled core")):tr(TN_TEXT("切到官方内核"),TN_TEXT("Use official core"));}
inline Text backendName(bool official,bool known=true){if(!known)return tr(TN_TEXT("当前：内核不可用"),TN_TEXT("Current: unavailable"));return official?tr(TN_TEXT("当前：官方 Tailscale"),TN_TEXT("Current: official Tailscale")):tr(TN_TEXT("当前：TailNova 自带内核"),TN_TEXT("Current: bundled TailNova core"));}
inline Text switchWarning(){
#ifdef _WIN32
    return tr(TN_TEXT("会短暂断网；账号独立，停用另一内核服务。"),TN_TEXT("Brief disconnect. Separate accounts; the other core service will be disabled."));
#else
    return tr(TN_TEXT("会短暂断网；账号独立，不修改系统自启。"),TN_TEXT("Brief disconnect. Separate accounts; startup policy stays unchanged."));
#endif
}
inline Text chooseBackend(){return tr(TN_TEXT("选择内核"),TN_TEXT("Choose core"));}
inline Text confirmSwitch(){return tr(TN_TEXT("确认切换"),TN_TEXT("Confirm switch"));}
inline Text switchTarget(bool official){return official?tr(TN_TEXT("官方 Tailscale"),TN_TEXT("Official Tailscale")):
    tr(TN_TEXT("TailNova 自带内核"),TN_TEXT("Bundled TailNova core"));}
inline bool needsCoreChoice(const Devices& model){return !model.backendKnown||(!model.serviceReady&&!model.official);}
constexpr bool onPage(Control c,Page p) {
    return (p==Page::Settings && c!=Control::Drive&&!networkControl(c))||(p==Page::Network&&networkControl(c));
}
constexpr std::span<const Row> rows(Page p){return p==Page::Network?std::span<const Row>(networkRows):std::span<const Row>(settings);}
constexpr int sectionHeight(Page p,bool compact){
    int total=headerHeight+16;
    for(auto r:rows(p))if(onPage(r.control,p))total+=rowHeight(r,compact);
    return total;
}
template<class View> void section(View& v,Page p,bool compact=false){
    v.header();int y=headerHeight;
    v.card(y,sectionHeight(p,compact)-y-16);
    for(auto r:rows(p))if(onPage(r.control,p)){
        r.height=rowHeight(r,compact);v.row(r,y);y+=r.height;
    }
}
}
