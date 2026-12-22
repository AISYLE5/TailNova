// SPDX-License-Identifier: BSD-3-Clause
#include "core.hpp"
#include "queue.hpp"
#include "receiver.hpp"
#include "shortcuts.hpp"
#include "tray.hpp"
#include "transport.hpp"
#include "../common/ui.hpp"
#include <wtsapi32.h>

namespace tn {
namespace {
SendQueue& queue(bool text) { static SendQueue files, texts; return text?texts:files; }
Handle reading;
void send(Job& job) {
    auto& item=job.item;
    require(unlocked());
    if (!item.png.empty() || item.bitmap) encodeImage(item);
    job.deliver();
}
void sender(bool text) {
    check(OleInitialize(nullptr));
    Finally done{[]{OleUninitialize();}};
    Job job;
    while (!stopped() && queue(text).pop(job)) {
        try { send(job); }
        catch (Error& e) { if (!stopped()) notify(e.why); }
        catch (...) { if (!stopped()) notify(nullptr); }
        job={};
        queue(text).finish();
    }
}
// Hotkey, settings button and tray menu share one capture path. A destination
// override is used only for the "Ask every time" picker in the UI.
bool queueClipboardSend(string destination) {
    if (!unlocked() || (reading && WaitForSingleObject(reading,0)==WAIT_TIMEOUT)) return false;
    try {
        reading=worker([destination=std::move(destination)]() mutable {
            try {
                check(OleInitialize(nullptr));
                Finally ole{[]{OleUninitialize();}};
                auto job=captureClipboardJob(std::move(destination));
                queue(!job.item.text.empty()).push(std::move(job));
            } catch (Error& e) {
                if (!stopped()) notify(e.why?e.why:tr(L"无法读取剪贴板。",L"Cannot read the clipboard."));
            } catch (...) { if (!stopped()) notify(nullptr); }
        });
        return true;
    } catch (...) { return false; }
}
string chooseDestination(HWND owner) {
    auto key=defaultPeer();
    if (!key.empty()) return key;
    auto model=ui::Devices::load();
    if (!model.available()) {
        notify(model.unavailableReason());
        return {};
    }
    HWND temporary=nullptr;
    if (!owner) {
        temporary=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",nullptr,WS_POPUP,
            0,0,0,0,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        require(temporary);
        owner=temporary;
    }
    Finally closeOwner{[&]{if (temporary) DestroyWindow(temporary);}};
    HMENU menu=CreatePopupMenu();
    if (!menu) return {};
    for (int i=0;i<model.count();++i)
        AppendMenuW(menu,MF_STRING,UINT_PTR(i+1),model.label(i,true));
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(owner);
    int choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,pt.x,pt.y,0,owner,nullptr);
    DestroyMenu(menu);
    PostMessageW(owner,WM_NULL,0,0);
    if (auto key=model.choice(choice-1,true)) return *key;
    return {};
}
bool sendClipboardInteractive(HWND owner) {
    auto key=chooseDestination(owner);
    return !key.empty() && queueClipboardSend(key);
}
constexpr UINT trayMessage=WM_APP+6;
NOTIFYICONDATAW trayData{};

void launchGui() {
    if (activateGui()) return;
    auto command=L"\""+executablePath()+L"\" --menu";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(executablePath().c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
void trayAdd(HWND hwnd) {
    trayData={};
    trayData.cbSize=sizeof trayData;
    trayData.hWnd=hwnd;
    trayData.uID=1;
    trayData.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP;
    trayData.uCallbackMessage=trayMessage;
    trayData.hIcon=LoadIconW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101));
    wcscpy_s(trayData.szTip,title);
    Shell_NotifyIconW(NIM_ADD,&trayData);
}
void trayRemove() {
    if (trayData.hWnd) {
        Shell_NotifyIconW(NIM_DELETE,&trayData);
        trayData={};
    }
}
void trayMenu(HWND hwnd) {
    HMENU menu=CreatePopupMenu();
    if (!menu) return;
    for (auto& item:ui::tray)
        AppendMenuW(menu,item.action==ui::Separator?MF_SEPARATOR:MF_STRING,item.action,item.label.get());
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    int choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,pt.x,pt.y,0,hwnd,nullptr);
    DestroyMenu(menu);
    PostMessageW(hwnd,WM_NULL,0,0);
    ui::activate(choice,launchGui,[&]{sendClipboardInteractive(hwnd);},[]{if (stopping) SetEvent(stopping);});
}
LRESULT CALLBACK messages(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    static Shortcuts binding;
    switch (msg) {
    case WM_WTSSESSION_CHANGE:
        if (wp==WTS_SESSION_LOCK || wp==WTS_CONSOLE_DISCONNECT || wp==WTS_REMOTE_DISCONNECT)
            locked=true;
        else if (wp==WTS_SESSION_UNLOCK || wp==WTS_CONSOLE_CONNECT || wp==WTS_REMOTE_CONNECT)
            locked=!sessionAvailable();
        else return 0;
        SetEvent(reinterpret_cast<HANDLE>(GetWindowLongPtrW(hwnd,GWLP_USERDATA)));
        return 0;
    case WM_APP+1: return binding.apply(hwnd,hotkey());
    case trayMessage: {
        int event=int(lp);
        if (event==WM_LBUTTONUP || event==WM_LBUTTONDBLCLK) launchGui();
        else if (event==WM_RBUTTONUP || event==WM_CONTEXTMENU) trayMenu(hwnd);
        return 0;
    }
    case WM_APP+8: return sendClipboardInteractive(hwnd);
    case WM_HOTKEY:
        if (!binding.key || int(wp)!=binding.id || DWORD(lp)!=binding.key ||
            GetTickCount()-DWORD(GetMessageTime())>1000 || !unlocked()) return 0;
        if (auto editor=(HWND)GetPropW(GetForegroundWindow(),fieldName)) {
            PostMessageW(editor,WM_APP+2,binding.key,0);
            return 0;
        }
        sendClipboardInteractive(hwnd);
        return 0;
    case WM_DESTROY: binding.apply(hwnd,0); trayRemove(); return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}

int sendFiles(wchar_t** first,wchar_t** last) {
    Job job;
    job.destination=chooseDestination(nullptr);
    if (job.destination.empty()) return 1;
    job.item.paths.assign(first,last);
    send(job);
    return 0;
}

void enqueue(Payload item,HWND owner) {
    require(unlocked());
    auto destination=chooseDestination(owner);
    if (destination.empty()) return;
    queue(!item.text.empty()).push({std::move(item),std::move(destination)});
}
void notify(const wchar_t* details) {
    if (!details) details=ui::transferFailed.get();
    try { worker([details]{ MessageBoxW(nullptr,details,title,MB_SETFOREGROUND|MB_ICONERROR); }); }
    catch (...) {}
}
int receive() {
    Handle guard(CreateMutexW(nullptr,FALSE,guardName));
    if (GetLastError()==ERROR_ALREADY_EXISTS) return 0;
    Handle stop(CreateEventW(nullptr,TRUE,FALSE,stopName));
    require(guard && stop);
    stopping=stop;
    WNDCLASSW cls{};
    cls.lpfnWndProc=messages; cls.hInstance=GetModuleHandleW(nullptr); cls.lpszClassName=L"TailNova.Receiver";
    RegisterClassW(&cls);
    HWND hwnd=CreateWindowExW(0,cls.lpszClassName,shortcutName,0,0,0,0,0,HWND_MESSAGE,nullptr,cls.hInstance,nullptr);
    require(hwnd);
    trayAdd(hwnd);
    ClipboardListener listener;
    SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(listener.changes.h));
    require(WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION));
    locked=!sessionAvailable();
    SendMessageW(hwnd,WM_APP+1,0,0);
    Handle texts,outgoing,drop=worker([hwnd]{tray(hwnd);}),files=worker([]{collectFiles();});
    while (!stopped()) {
        // Each lane waits for work or its existing sender, never both.
        HANDLE events[]={stopping,drop,listener.changes,outgoing?outgoing.h:queue(false).ready.h,
            texts?texts.h:queue(true).ready.h,listener.ready()};
        DWORD result=MsgWaitForMultipleObjectsEx(6,events,listener.timeout(),QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if (result==WAIT_OBJECT_0 || result==WAIT_FAILED) break;
        if (result==3 || result==4) {
            bool text=result==4;
            auto& active=text?texts:outgoing;
            if (!active) active=worker([text]{sender(text);});
            else {
                DWORD code=0;
                if (!GetExitCodeThread(active,&code) || code) {
                    if (WaitForSingleObject(stop,1000)==WAIT_OBJECT_0) break;
                }
                active.close();
            }
        } else if (result==2 || result==5 || result==WAIT_TIMEOUT) {
            listener.dispatch(result!=5,hwnd,putClipboard);
        } else if (result==1) {
            if (WaitForSingleObject(stop,1000)==WAIT_OBJECT_0) break;
            drop=worker([hwnd]{tray(hwnd);});
        }
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
    }
    SetEvent(stop);
    WTSUnRegisterSessionNotification(hwnd);
    DestroyWindow(hwnd);
    HANDLE workers[6]{};
    DWORD count=0;
    for (HANDLE h:{drop.h,listener.client.h,outgoing.h,texts.h,reading.h,files.h}) if (h) workers[count++]=h;
    if (count && WaitForMultipleObjects(count,workers,TRUE,2500)!=WAIT_OBJECT_0) ExitProcess(0);
    reading.close();
    stopping=nullptr;
    return 0;
}
} // namespace tn
