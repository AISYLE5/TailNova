// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <bit>
#include <commctrl.h>
#include <dwmapi.h>
namespace tn {
inline HRESULT CALLBACK promptAppearance(HWND w,UINT event,WPARAM,LPARAM,LONG_PTR){
    if(event==TDN_CREATED){DWORD corner=2;DwmSetWindowAttribute(w,33,&corner,sizeof corner);}
    return S_OK;
}
// The WebClient elevation prompt must default to No. Older machines retain
// a system fallback if the modern Common Controls assembly is unavailable.
inline int modernPrompt(HWND owner,const wchar_t* text,const wchar_t* title,UINT style){
    TASKDIALOGCONFIG config{sizeof config};config.hwndParent=owner;config.pszWindowTitle=title;
    config.pszContent=text;config.dwFlags=TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT|TDF_POSITION_RELATIVE_TO_WINDOW;
    bool ask=(style&MB_TYPEMASK)==MB_YESNO;
    config.dwCommonButtons=ask?TDCBF_YES_BUTTON|TDCBF_NO_BUTTON:TDCBF_OK_BUTTON;config.nDefaultButton=ask?IDNO:IDOK;
    config.pszMainIcon=ask?TD_INFORMATION_ICON:(style&MB_ICONMASK)==MB_ICONERROR?TD_ERROR_ICON:TD_WARNING_ICON;
    config.pfCallback=promptAppearance;int result=0;
    // Use the activated comctl32. Do not add an import that would prevent the
    // whole app from loading when Windows has only the legacy assembly.
    auto module=GetModuleHandleW(L"comctl32.dll");using Fn=decltype(&TaskDialogIndirect);
    auto fn=module?std::bit_cast<Fn>(GetProcAddress(module,"TaskDialogIndirect")):nullptr;
    if(fn&&SUCCEEDED(fn(&config,&result,nullptr,nullptr)))return result;
    return MessageBoxW(owner,text,title,style);
}
}
