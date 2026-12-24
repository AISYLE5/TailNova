// SPDX-License-Identifier: BSD-3-Clause
#include "modern-prompt.hpp"
#include "core.hpp"
#include "flyout.hpp"
#include "queue.hpp"
#include "receiver.hpp"
#include "shortcuts.hpp"
#include "tray-registration.hpp"
#include "progress-window.hpp"
#include "transport.hpp"
#include "../common/ui.hpp"
#include <wtsapi32.h>
#include <optional>

namespace tn {
namespace {
SendQueue& queue(bool text) { static SendQueue files, texts; return text?texts:files; }
Handle reading;
std::optional<Payload> captured;
HWND readingOwner=nullptr;
ProgressWindow* receiverProgress=nullptr;
bool send(Job& job) {
    try{
        if(job.progress&&!job.progress->preparing()){job.progress->fail({});return false;}
        auto& item=job.item;
        require(unlocked());
        if(!item.png.empty()||item.bitmap)encodeImage(item);
        return job.deliver();
    }catch(const Error& e){
        if(job.progress){job.progress->fail(e.hasMessage()?e.why:ui::transferFailed.get());
            if(job.progress->snapshot().phase==SendPhase::Cancelled)return false;}
        throw;
    }catch(...){
        if(job.progress){job.progress->fail(ui::transferFailed.get());
            if(job.progress->snapshot().phase==SendPhase::Cancelled)return false;}
        throw;
    }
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
// Start reading on the hotkey, not after the device picker closes. Only the
// worker writes captured, and the receiver reads it after the thread signals.
bool sendClipboardInteractive(HWND owner) {
    if (!unlocked() || reading) return false;
    const auto sequence=GetClipboardSequenceNumber();
    try {
        readingOwner=owner;
        reading=worker([sequence]{
            try {
                check(OleInitialize(nullptr));
                Finally ole{[]{OleUninitialize();}};
                if (sequence && sequence!=GetClipboardSequenceNumber())
                    throw Error{tr(L"剪贴板已更改，本次未发送。请重新复制后再试。",L"Clipboard changed. Nothing was sent. Copy the item again.")};
                captured.emplace(captureClipboardPayload());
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
    POINT pt{};
    GetCursorPos(&pt);
    int choice=flyout::show(owner,pt,flyout::devices(model));
    if (auto key=model.choice(choice-1,true)) return *key;
    return {};
}
constexpr UINT trayMessage=WM_APP+6;
constexpr UINT_PTR policyTimer=72;
bool sessionNotifications=false;
HANDLE coreRebind=nullptr;
std::atomic_bool coreAttached=false;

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
void trayMenu(HWND hwnd) {
    POINT pt{};
    GetCursorPos(&pt);
    int choice=flyout::show(hwnd,pt,flyout::tray(hotkey()));
    ui::activate(choice,launchGui,[&]{sendClipboardInteractive(hwnd);},
        []{if(receiverProgress)receiverProgress->show();},quitDesktop);
}
LRESULT CALLBACK messages(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    static Shortcuts binding;
    static Backend last=Backend::Unavailable;
    switch (msg) {
    case WM_TIMER:
        if (wp==policyTimer) {
            bool rebind=false;
            if (!sessionNotifications && WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION)) {
                sessionNotifications=true;
                locked=!sessionAvailable();
                rebind=true;
            }
            auto current=activeBackend();
            if(coreRebind&&(last!=current||(current!=Backend::Unavailable&&!coreAttached.load())))SetEvent(coreRebind);
            if (last!=current) {
                last=current;
                rebind=true;
            }
            auto changed=reinterpret_cast<HANDLE>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
            if (rebind && changed) SetEvent(changed);
        }
        return 0;
    case setupQuitMessage: if(stopping)SetEvent(stopping); return 1;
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
    case WM_DESTROY: binding.apply(hwnd,0); return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}

int sendFiles(wchar_t** first,wchar_t** last) {
    ensureReceiver();
    Job job;
    job.destination=chooseDestination(nullptr);
    if (job.destination.empty()) return 1;
    job.item.paths.assign(first,last);
    ProgressWindow progress(true);
    job.progress=progress.add(job.item);
    Handle sending=worker([job=std::move(job)]() mutable {
        try{check(OleInitialize(nullptr));Finally ole{[]{OleUninitialize();}};require(send(job));}
        catch(...){if(job.progress)job.progress->fail(ui::transferFailed.get());throw;}
    });
    DWORD code=1;bool done=false;
    do {
        HANDLE wait[]={sending.h};
        DWORD result=MsgWaitForMultipleObjectsEx(done?0:1,done?nullptr:wait,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        require(result!=WAIT_FAILED);
        if(!done&&result==WAIT_OBJECT_0){
            require(GetExitCodeThread(sending,&code));done=true;sending.close();
        }
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
    }while(!done||progress.visible());
    return code?1:0;
}

static void enqueue(Payload item,HWND owner) {
    require(unlocked());
    routeSnapshot(std::move(item),[&]{return chooseDestination(owner);},[](Job job){
        if(!unlocked())return;
        auto progress=receiverProgress?receiverProgress->add(job.item):std::shared_ptr<SendProgress>{};
        job.progress=progress;
        try{queue(!job.item.text.empty()).push(std::move(job));}
        catch(const Error& e){if(progress)progress->fail(e.hasMessage()?e.why:ui::transferFailed.get());throw;}
        catch(...){if(progress)progress->fail(ui::transferFailed.get());throw;}
    });
}
void notify(const wchar_t* details) {
    if (!details) details=ui::transferFailed.get();
    try { worker([details]{ modernPrompt(nullptr,details,title,MB_SETFOREGROUND|MB_ICONERROR); }); }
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
    ProgressWindow progress;receiverProgress=&progress;
    TrayRegistration icon;
    require(icon.open(hwnd,LoadIconW(cls.hInstance,MAKEINTRESOURCEW(101)),trayMessage,title));
    SetTimer(hwnd,policyTimer,2500,nullptr);
    ClipboardListener listener;
    SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(listener.changes.h));
    // WTS can be unavailable early at sign-in. Keep the tray alive, but treat
    // the session as locked until notifications are registered successfully.
    sessionNotifications=WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION);
    locked=!sessionNotifications || !sessionAvailable();
    SendMessageW(hwnd,WM_APP+1,0,0);
    Handle rebind(CreateEventW(nullptr,TRUE,FALSE,nullptr));require(rebind);
    coreRebind=rebind;
    Handle lease=worker([h=rebind.h]{maintainCoreSession(h,coreAttached);});
    Handle texts,outgoing,files=worker([]{collectFiles();});
    while (!stopped()) {
        // Each lane waits for work or its existing sender, never both.
        HANDLE events[]={stopping,listener.changes,outgoing?outgoing.h:queue(false).ready.h,
            texts?texts.h:queue(true).ready.h,listener.ready(),reading.h};
        DWORD result=MsgWaitForMultipleObjectsEx(reading?6:5,events,listener.timeout(),QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if (result==WAIT_OBJECT_0 || result==WAIT_FAILED) break;
        if (result==2 || result==3) {
            bool text=result==3;
            auto& active=text?texts:outgoing;
            if (!active) active=worker([text]{sender(text);});
            else {
                DWORD code=0;
                if (!GetExitCodeThread(active,&code) || code) {
                    if (WaitForSingleObject(stop,1000)==WAIT_OBJECT_0) break;
                }
                active.close();
            }
        } else if (result==1 || result==4 || result==WAIT_TIMEOUT) {
            listener.dispatch(result!=4,hwnd,putClipboard);
        } else if (result==5 && reading) {
            // Keep reading set during the modal picker to guard against reentry.
            Finally clear{[&]{captured.reset();reading.close();}};
            try { if (captured && unlocked()) enqueue(std::move(*captured),readingOwner); }
            catch (Error& e) { if (!stopped()) notify(e.why); }
            catch (...) { if (!stopped()) notify(nullptr); }
        }
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
    }
    SetEvent(stop);
    if (sessionNotifications) WTSUnRegisterSessionNotification(hwnd);
    icon.close();
    DestroyWindow(hwnd);
    HANDLE workers[6]{};
    DWORD count=0;
    for (HANDLE h:{lease.h,listener.client.h,outgoing.h,texts.h,reading.h,files.h}) if (h) workers[count++]=h;
    if (count && WaitForMultipleObjects(count,workers,TRUE,2500)!=WAIT_OBJECT_0) ExitProcess(0);
    reading.close();receiverProgress=nullptr;coreRebind=nullptr;
    stopping=nullptr;
    return 0;
}
} // namespace tn
