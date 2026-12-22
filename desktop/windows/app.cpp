// SPDX-License-Identifier: BSD-3-Clause
#include "queue.hpp"
#include "../common/ui.hpp"
#include <cstring>
#include <wtsapi32.h>
#include <iphlpapi.h>
namespace tn {
std::atomic_bool locked=false;
HANDLE stopping=nullptr;
wstring cli() { return known(FOLDERID_ProgramFiles)+L"\\Tailscale\\tailscale.exe"; }
Adapter tailAdapter() {
    ULONG size=16384;
    vector<BYTE> storage(size);
    auto flags=GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_SKIP_DNS_SERVER;
    for (;;) {
        auto list=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
        auto result=GetAdaptersAddresses(AF_INET,flags,nullptr,list,&size);
        if (result==ERROR_BUFFER_OVERFLOW) { storage.resize(size); continue; }
        if (result!=NO_ERROR) return {};
        for (auto a=list;a;a=a->Next) {
            if (!a->IfIndex || a->OperStatus!=IfOperStatusUp || !a->FriendlyName ||
                _wcsicmp(a->FriendlyName,L"Tailscale")) continue;
            for (auto p=a->FirstUnicastAddress;p;p=p->Next) {
                auto addr=reinterpret_cast<sockaddr_in*>(p->Address.lpSockaddr);
                if (addr->sin_family!=AF_INET || !tailnetAddress(ntohl(addr->sin_addr.s_addr))) continue;
                char ip[INET_ADDRSTRLEN];
                if (InetNtopA(AF_INET,&addr->sin_addr,ip,sizeof ip)) return {ip,a->IfIndex};
            }
        }
        return {};
    }
}
bool unlocked() {
    if (stopped() || locked) return false;
    auto desktop=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
    if (!desktop) return false;
    CloseDesktop(desktop);
    return true;
}
namespace {
constexpr auto settings=L"Software\\TailNova\\Clipboard";
constexpr auto runPath=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr auto runName=L"TailNova Clipboard";
constexpr auto hotName=L"sendHotKey";
constexpr auto peerName=L"defaultPeer";
wstring exe() {
    wstring path(32768,0);
    auto n=GetModuleFileNameW(nullptr,path.data(),path.size());
    require(n && n<path.size()); path.resize(n); return path;
}
wstring receiverCommand() { return L"\""+exe()+L"\" --receive"; }
wstring readString(LPCWSTR path,LPCWSTR name) {
    wstring buf(32768,0);
    DWORD size=buf.size()*2;
    if (RegGetValueW(HKEY_CURRENT_USER,path,name,RRF_RT_REG_SZ,nullptr,buf.data(),&size)) return {};
    buf.resize(wcslen(buf.data()));
    return buf;
}
void writeString(LPCWSTR path,LPCWSTR name,const wstring& value) {
    require(RegSetKeyValueW(HKEY_CURRENT_USER,path,name,REG_SZ,value.c_str(),(value.size()+1)*2)==ERROR_SUCCESS);
}
void stopReceiver() {
    Handle stop(OpenEventW(EVENT_MODIFY_STATE,FALSE,stopName));
    if (!stop) return;
    require(SetEvent(stop));
    stop.close();
    for (int i=0;i<100;++i) {
        Handle active(OpenMutexW(SYNCHRONIZE,FALSE,guardName));
        Handle other(OpenEventW(SYNCHRONIZE,FALSE,stopName));
        if (!active && !other) return;
        active.close();
        other.close();
        Sleep(50);
    }
    throw Error{tr(L"旧接收器尚未退出，请稍后重试。",L"Previous receiver is still stopping. Try again shortly.")};
}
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
struct Binding {
    DWORD key=0;
    int id=0;
    bool apply(HWND w,DWORD code) {
        if (key==code) return true;
        int next=id==1?2:1;
        if (code && !RegisterHotKey(w,next,LOWORD(code)|MOD_NOREPEAT,HIWORD(code))) return false;
        if (key) UnregisterHotKey(w,id);
        key=code; id=next; return true;
    }
};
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
constexpr DWORD clipDestinationMagic=0x544E4353;
NOTIFYICONDATAW trayData{};

bool activateGui() {
    auto window=FindWindowW(L"TailNova.UI",nullptr);
    if (!window) return false;
    ShowWindow(window,SW_RESTORE);
    SetForegroundWindow(window);
    return true;
}
void launchGui() {
    if (activateGui()) return;
    auto command=L"\""+exe()+L"\" --menu";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe().c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi)) {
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
bool sessionAvailable() {
    LPWSTR data=nullptr;
    DWORD bytes=0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,WTS_CURRENT_SESSION,
            WTSSessionInfoEx,&data,&bytes)) return false;
    Finally free{[&]{WTSFreeMemory(data);}};
    auto info=reinterpret_cast<WTSINFOEXW*>(data);
    if (bytes<sizeof(*info) || info->Level!=1) return false;
    const auto& session=info->Data.WTSInfoExLevel1;
    return session.SessionState==WTSActive && session.SessionFlags==WTS_SESSIONSTATE_UNLOCK;
}
LRESULT CALLBACK messages(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    static Binding binding;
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
    case WM_COPYDATA: {
        auto data=reinterpret_cast<const COPYDATASTRUCT*>(lp);
        if (!data || data->dwData!=clipDestinationMagic || !data->cbData || data->cbData>256) return 0;
        auto owner=reinterpret_cast<HWND>(wp);
        wchar_t kind[64]{};
        if (!owner || owner!=GetForegroundWindow() || !GetClassNameW(owner,kind,64) ||
            wcscmp(kind,L"TailNova.UI")) return 0;
        auto raw=static_cast<const char*>(data->lpData);
        if (!raw || std::memchr(raw,0,data->cbData)) return 0;
        return queueClipboardSend(string(raw,data->cbData));
    }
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
string defaultPeer() {
    auto value=utf8(readString(settings,peerName));
    return validPeerKey(value)?value:string();
}
void setPeer(const string& key) { writeString(settings,peerName,wide(key)); }
DWORD hotkey() {
    DWORD key=0,size=sizeof key;
    auto result=RegGetValueW(HKEY_CURRENT_USER,settings,hotName,RRF_RT_REG_DWORD,nullptr,&key,&size);
    if (result==ERROR_FILE_NOT_FOUND || result==ERROR_PATH_NOT_FOUND) return defaultKey;
    return !result && validKey(key)?key:0;
}
bool saveKey(DWORD code) {
    if (!validKey(code)) return false;
    DWORD old=hotkey();
    auto window=FindWindowExW(HWND_MESSAGE,nullptr,L"TailNova.Receiver",shortcutName);
    if (!window && code) {
        if (!RegisterHotKey(nullptr,93,LOWORD(code)|MOD_NOREPEAT,HIWORD(code))) return false;
        UnregisterHotKey(nullptr,93);
    }
    if (RegSetKeyValueW(HKEY_CURRENT_USER,settings,hotName,REG_DWORD,&code,sizeof code)) return false;
    DWORD_PTR result=0;
    if (!window || (SendMessageTimeoutW(window,WM_APP+1,0,0,SMTO_ABORTIFHUNG,1000,&result) && result)) return true;
    RegSetKeyValueW(HKEY_CURRENT_USER,settings,hotName,REG_DWORD,&old,sizeof old);
    PostMessageW(window,WM_APP+1,0,0);
    return false;
}
string receiveDir() {
    auto value=readString(settings,L"receiveDir");
    return value.empty()?utf8(known(FOLDERID_Downloads)+L"\\TailNova"):utf8(value);
}
bool autostartEnabled() {
    return !_wcsicmp(readString(runPath,runName).c_str(),receiverCommand().c_str());
}
bool requestClipboard(HWND owner,const string& destination) {
    auto receiver=FindWindowExW(HWND_MESSAGE,nullptr,L"TailNova.Receiver",shortcutName);
    if (!receiver) return false;
    DWORD_PTR accepted=0;
    if (destination.empty() || destination.size()>256) return false;
    COPYDATASTRUCT data{clipDestinationMagic,DWORD(destination.size()),const_cast<char*>(destination.data())};
    return SendMessageTimeoutW(receiver,WM_COPYDATA,WPARAM(owner),LPARAM(&data),SMTO_ABORTIFHUNG,1200,&accepted) && accepted;
}
bool receiverRunning() {
    return FindWindowExW(HWND_MESSAGE,nullptr,L"TailNova.Receiver",shortcutName)!=nullptr;
}
void startReceiver() {
    stopReceiver();
    auto cmd=receiverCommand();
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    require(CreateProcessW(exe().c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi));
    Handle process(pi.hProcess),thread(pi.hThread);
    for (int i=0;i<60;++i) {
        auto window=FindWindowExW(HWND_MESSAGE,nullptr,L"TailNova.Receiver",shortcutName);
        DWORD pid=0;
        if (window && GetWindowThreadProcessId(window,&pid) && pid==pi.dwProcessId) return;
        if (WaitForSingleObject(process,25)!=WAIT_TIMEOUT) break;
    }
    throw Error{tr(L"后台接收器未能启动。",L"Background receiver did not start.")};
}
void restartIfRunning() {
    if (receiverRunning()) startReceiver();
}
void ensureReceiver() {
    if (!receiverRunning()) startReceiver();
}
void setReceiveDir(const string& dir) {
    require(!dir.empty() && dir.size()<30000,tr(L"收件文件夹无效。",L"Invalid receive folder."));
    writeString(settings,L"receiveDir",wide(dir));
    restartIfRunning();
}
void setAutostart(bool enabled) {
    if (enabled) {
        writeString(runPath,runName,receiverCommand());
    } else {
        auto result=RegDeleteKeyValueW(HKEY_CURRENT_USER,runPath,runName);
        require(result==ERROR_SUCCESS || result==ERROR_FILE_NOT_FOUND,
            ui::autostartFailed.get());
    }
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
    Listener listener;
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
int run(int argc,wchar_t** argv) {
    WSADATA sockets{};
    if (WSAStartup(MAKEWORD(2,2),&sockets)) return 1;
    Finally cleanup{[]{WSACleanup();}};
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(OleInitialize(nullptr))) return 1;
    Finally ole{[]{OleUninitialize();}};
    auto mode=command(argc,argv);
    try {
        if (argc>1 && NativeView(argv[1])==L"--receive") return receive();
        if (mode==Command::Background) ensureReceiver();
        else if (mode==Command::Window) {
            if (activateGui()) return 0;
            ensureReceiver();
            dialog();
        } else if (mode==Command::SendClipboard) {
            ensureReceiver();
            auto receiver=FindWindowExW(HWND_MESSAGE,nullptr,L"TailNova.Receiver",shortcutName);
            require(receiver && PostMessageW(receiver,WM_APP+8,0,0),
                tr(L"后台接收器未就绪。",L"The background receiver is not ready."));
        } else if (mode==Command::SendFiles) {
            Job job;
            job.destination=chooseDestination(nullptr);
            if (job.destination.empty()) return 1;
            job.item.paths.assign(argv+2,argv+argc);
            send(job);
        } else if (mode==Command::Quit) {
            stopReceiver();
        } else if (mode==Command::Check) {
            require(connected(status(),tailAdapter()));
        } else return 2;
        return 0;
    } catch (...) {
        if (mode==Command::Window || mode==Command::SendFiles)
            MessageBoxW(nullptr,tr(L"操作失败，请检查文件、设备和 Tailscale。",L"Check your files, devices and Tailscale."),title,MB_ICONERROR);
        return 1;
    }
}
}
