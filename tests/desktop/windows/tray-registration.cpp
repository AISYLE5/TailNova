// SPDX-License-Identifier: BSD-3-Clause
#include "tray-registration.hpp"
#include <cstdio>
namespace {
unsigned adds=0,mods=0,removed=0; bool ready=false,present=false;
BOOL WINAPI shell(DWORD op,PNOTIFYICONDATAW data) {
    if (!data->hWnd || data->uID!=1 || (data->uFlags&NIF_TIP)) return FALSE;
    if (op==NIM_DELETE) {++removed;present=false;return TRUE;}
    if (op==NIM_MODIFY) {++mods;return present;}
    if (op!=NIM_ADD) return FALSE;
    ++adds;
    if (!ready || present) return FALSE;
    present=true;return TRUE;
}
}
int wmain(){
    HWND owner=CreateWindowExW(0,L"STATIC",L"",0,0,0,0,0,HWND_MESSAGE,nullptr,nullptr,nullptr);
    tn::TrayRegistration icon(shell,20);
    if (!owner || !icon.open(owner,LoadIconW(nullptr,IDI_APPLICATION),WM_APP+6) || present || !adds || !mods) return 1;
    ready=true; auto until=GetTickCount64()+2000;
    while (!present && GetTickCount64()<until) {
        MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
        Sleep(5);
    }
    // Simulate Explorer dropping its icons and notifying top-level windows.
    HWND watcher=nullptr;
    EnumThreadWindows(GetCurrentThreadId(),[](HWND w,LPARAM out)->BOOL {
        wchar_t name[64]{};
        if (GetClassNameW(w,name,64) && !lstrcmpW(name,L"TailNova.ShellNotifications")) {
            *reinterpret_cast<HWND*>(out)=w; return FALSE;
        }
        return TRUE;
    },reinterpret_cast<LPARAM>(&watcher));
    if (!present || !watcher || IsWindowVisible(watcher)) return 2;
    present=false;unsigned count=adds;
    SendMessageW(watcher,RegisterWindowMessageW(L"TaskbarCreated"),0,0);
    if (!present || adds!=count+1) return 3;
    icon.close();DestroyWindow(owner);
    if (present || removed!=1 || IsWindow(watcher)) return 4;
    std::puts("PASS: tray retries shell-not-ready, restores icon on TaskbarCreated, cleans up");return 0;
}
