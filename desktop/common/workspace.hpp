// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "ui.hpp"
namespace tn::ui {
enum class Page { Transfer, Shares, Settings };
inline constexpr Label sections[]={{TN_TEXT("传输"),TN_TEXT("Transfer")},{TN_TEXT("共享"),TN_TEXT("Shares")},{TN_TEXT("设置"),TN_TEXT("Settings")}};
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
