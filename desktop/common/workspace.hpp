// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "ui.hpp"
namespace tn::ui {
enum class Page { Transfer, Shares, Settings };
inline constexpr Label sections[]={{TN_TEXT("传输"),TN_TEXT("Transfer")},{TN_TEXT("共享"),TN_TEXT("Shares")},{TN_TEXT("设置"),TN_TEXT("Settings")}};
// Shared information architecture. System pickers, drive letters and mount paths remain native.
enum class ShareArea { Local, Remote };
namespace share {
inline constexpr Label local{TN_TEXT("我共享的"),TN_TEXT("My shares")}, remote{TN_TEXT("共享给我的"),TN_TEXT("Shared with me")},
    refresh{TN_TEXT("刷新"),TN_TEXT("Refresh")}, add{TN_TEXT("选择文件夹…"),TN_TEXT("Choose folder…")},
    browse{TN_TEXT("浏览共享"),TN_TEXT("Browse shares")}, mounts{TN_TEXT("挂载选项"),TN_TEXT("Mount options")},
    rename{TN_TEXT("重命名"),TN_TEXT("Rename")}, stop{TN_TEXT("停止共享"),TN_TEXT("Stop sharing")},
    firstRun{TN_TEXT("首次设置"),TN_TEXT("First-time setup")}, console{TN_TEXT("打开管理台"),TN_TEXT("Admin console")},
    copyGrant{TN_TEXT("复制授权"),TN_TEXT("Copy rule")};
}
inline constexpr int peerPreviewLimit=4;
inline Text peerHeading(int count){return count>peerPreviewLimit?tr(TN_TEXT("在线设备 · 前 4 台"),TN_TEXT("Online devices · first 4")):tr(TN_TEXT("在线设备"),TN_TEXT("Online devices"));}
inline constexpr const char* pageKeys[]={"transfer","shares","settings"};
inline Text backendResult(int code){
    switch(code){
    case 0:return tr(TN_TEXT("内核已切换。"),TN_TEXT("Backend switched."));
    case 3:return tr(TN_TEXT("请先完成安装或更新，再重试。"),TN_TEXT("Finish installation or updates, then retry."));
    case 4:return tr(TN_TEXT("目标服务未安装或已禁用；原连接未更改。"),TN_TEXT("Target missing or disabled. Connection unchanged."));
    case 6:return tr(TN_TEXT("未能恢复原服务。请检查系统服务状态。"),TN_TEXT("Could not restore the original service. Check system services."));
    case 7:return tr(TN_TEXT("未获系统授权，未切换。"),TN_TEXT("Authorization was not granted. No switch made."));
    default:return tr(TN_TEXT("未能完成切换，请刷新并检查系统服务。"),TN_TEXT("Switch did not complete. Refresh and check system services."));
    }
}
inline Text backendAction(bool official){return official?tr(TN_TEXT("切到自带内核"),TN_TEXT("Use bundled core")):tr(TN_TEXT("切到官方内核"),TN_TEXT("Use official core"));}
inline Text backendName(bool official){return official?tr(TN_TEXT("当前：官方 Tailscale"),TN_TEXT("Current: official Tailscale")):tr(TN_TEXT("当前：TailNova 自带内核"),TN_TEXT("Current: bundled TailNova core"));}
inline Text switchWarning(){return tr(TN_TEXT("会短暂断网；账号独立，不修改系统自启。"),TN_TEXT("Brief disconnect. Separate accounts; startup policy stays unchanged."));}
inline Text confirmSwitch(){return tr(TN_TEXT("确认切换"),TN_TEXT("Confirm switch"));}
constexpr bool onPage(Control c,Page p) {
    if(c==Control::Drive || p==Page::Shares)return false;
    return (c==Control::Device||c==Control::Folder)==(p==Page::Transfer);
}
constexpr int sectionHeight(Page p,bool compact){
    int total=headerHeight+16;
    for(auto r:settings)if(onPage(r.control,p))total+=rowHeight(r,compact);
    return total;
}
template<class View> void section(View& v,Page p,bool compact=false){
    v.header();int y=headerHeight;
    v.card(y,sectionHeight(p,compact)-y-16);
    for(auto r:settings)if(onPage(r.control,p)){
        r.height=rowHeight(r,compact);v.row(r,y);y+=r.height;
    }
}
}
