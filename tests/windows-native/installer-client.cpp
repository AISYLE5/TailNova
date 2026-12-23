// SPDX-License-Identifier: BSD-3-Clause
// Tiny window-only fixture: no network, clipboard, registry, services or global events.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>
static std::wstring base;
static HWND mainWindow;
static void mark(const wchar_t *n) {
    auto f=CreateFileW((base+n).c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,0,nullptr);
    if(f!=INVALID_HANDLE_VALUE)CloseHandle(f);
}
static LRESULT CALLBACK modal(HWND h,UINT m,WPARAM w,LPARAM l) {
    if(m==WM_CLOSE) {mark(L"modal.closed");DestroyWindow(h);EnableWindow(mainWindow,TRUE);return 0;}
    return DefWindowProcW(h,m,w,l);
}
static LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l) {
    if(m==WM_APP+93) {mark(L"receiver.closed");PostQuitMessage(0);return 1;}
    if(m==WM_CLOSE) {mark(L"settings.closed");PostQuitMessage(0);return 0;}
    return DefWindowProcW(h,m,w,l);
}
int WINAPI wWinMain(HINSTANCE app,HINSTANCE,wchar_t *args,int) {
    wchar_t path[32768]{};GetModuleFileNameW(nullptr,path,32768);base=path;base.resize(base.find_last_of(L"\\/")+1);
    bool receiver=std::wstring(args)==L"--receive"; bool headless=!receiver && GetFileAttributesW((base+L"headless.mode").c_str())!=INVALID_FILE_ATTRIBUTES;
    if(headless){mark(L"headless.ready");Sleep(40000);return 8;}
    WNDCLASSW cls{};cls.hInstance=app;cls.lpfnWndProc=proc;cls.lpszClassName=receiver?L"TailNova.Receiver":L"TailNova.UI";
    if(!RegisterClassW(&cls))return 2;
    mainWindow=CreateWindowW(cls.lpszClassName,L"TailNova test",receiver?0:WS_OVERLAPPEDWINDOW,0,0,80,80,receiver?HWND_MESSAGE:nullptr,nullptr,app,nullptr);
    if(!mainWindow)return 3;
    if(!receiver) {
        auto d=CreateWindowW(L"#32770",L"Fixture modal",WS_POPUP,0,0,70,70,mainWindow,nullptr,app,nullptr);
        if(!d)return 4;
        SetWindowLongPtrW(d,GWLP_WNDPROC,(LONG_PTR)modal);EnableWindow(mainWindow,FALSE);
    }
    mark(receiver?L"receiver.ready":L"settings.ready");
    MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    return 0;
}
