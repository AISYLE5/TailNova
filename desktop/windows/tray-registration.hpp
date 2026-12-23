// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <windows.h>
#include <shellapi.h>

namespace tn {
// Keep the receiver message-only. A separate invisible top-level window can
// receive Explorer's TaskbarCreated broadcast without exposing receiver commands.
class TrayRegistration {
    using Notify=decltype(&Shell_NotifyIconW);
    HWND watcher{};
    UINT shellMessage{};
    NOTIFYICONDATAW icon{};
    Notify notify;
    unsigned interval;
    static constexpr UINT_PTR retryId=1;
    static constexpr wchar_t className[]=L"TailNova.ShellNotifications";
    void refresh() {
        if (notify(NIM_ADD,&icon) || notify(NIM_MODIFY,&icon)) KillTimer(watcher,retryId);
        else SetTimer(watcher,retryId,interval,nullptr);
    }
    static LRESULT CALLBACK windowProc(HWND w,UINT m,WPARAM wp,LPARAM lp) {
        if (m==WM_NCCREATE) {
            auto cs=reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        }
        auto* self=reinterpret_cast<TrayRegistration*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if (self && self->watcher==w && (m==self->shellMessage || (m==WM_TIMER && wp==retryId))) {
            self->refresh(); return 0;
        }
        return DefWindowProcW(w,m,wp,lp);
    }
public:
    explicit TrayRegistration(Notify f=Shell_NotifyIconW,unsigned delay=2500):notify(f),interval(delay) {}
    TrayRegistration(const TrayRegistration&)=delete;
    ~TrayRegistration() {close();}
    bool open(HWND owner,HICON image,UINT callback,const wchar_t* title) {
        if (watcher || !owner || !image) return false;
        icon.cbSize=sizeof icon; icon.hWnd=owner; icon.uID=1; icon.hIcon=image;
        icon.uFlags=NIF_ICON|NIF_TIP|NIF_MESSAGE; icon.uCallbackMessage=callback;
        lstrcpynW(icon.szTip,title,static_cast<int>(sizeof icon.szTip/sizeof(wchar_t)));
        shellMessage=RegisterWindowMessageW(L"TaskbarCreated");
        WNDCLASSW cls{};cls.lpfnWndProc=windowProc;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=className;
        if (!shellMessage || (!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)) return false;
        watcher=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,className,L"",WS_POPUP,
                                0,0,0,0,nullptr,nullptr,cls.hInstance,this);
        if (!watcher) return false;
        refresh();return true;
    }
    void close() {
        if (!watcher) return;
        KillTimer(watcher,retryId); notify(NIM_DELETE,&icon);
        auto w=watcher; watcher=nullptr; DestroyWindow(w);
    }
};
} // namespace tn
