// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <windows.h>
namespace tn {
// Focus and activation stay native. Only change how focus is painted.
inline void desktopInputCue(HWND root,UINT message,WPARAM keyCode=0){
    INT_PTR mode=0;
    switch(message){
    case WM_KEYDOWN:case WM_SYSKEYDOWN:
        if(keyCode!=VK_TAB && !(keyCode>=VK_PRIOR && keyCode<=VK_DOWN))return;
        mode=2;break;
    case WM_LBUTTONDOWN:case WM_RBUTTONDOWN:case WM_MBUTTONDOWN:case WM_POINTERDOWN:mode=1;break;
    default:return;
    }
    constexpr auto key=L"TailNova.InputCue";
    if((INT_PTR)GetPropW(root,key)==mode)return;
    SetPropW(root,key,(HANDLE)mode);
    auto focus=GetFocus();if(focus && (focus==root || IsChild(root,focus)))InvalidateRect(focus,nullptr,FALSE);
}
inline bool desktopFocusCue(HWND w,UINT state,bool highContrast=false){
    if(!(state&ODS_FOCUS))return false;
    auto mode=(INT_PTR)GetPropW(GetAncestor(w,GA_ROOT),L"TailNova.InputCue");
    return highContrast || mode==2 || (mode!=1 && !(state&ODS_NOFOCUSRECT));
}
}
