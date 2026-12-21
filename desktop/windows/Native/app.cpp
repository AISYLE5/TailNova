// SPDX-License-Identifier: BSD-3-Clause
#include "queue.hpp"
#include "archive.hpp"
#include <wtsapi32.h>
#include <iphlpapi.h>
namespace tb {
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
                if (addr->sin_family!=AF_INET || (ntohl(addr->sin_addr.s_addr)>>22)!=0x191) continue;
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
constexpr auto legacySettings=L"Software\\TailBridge\\Clipboard";
constexpr auto runPath=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr auto runName=L"TailNova Clipboard";
constexpr auto legacyRunName=L"TailBridge Clipboard";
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
void stopNamed(LPCWSTR guard,LPCWSTR stopEvent) {
    Handle stop(OpenEventW(EVENT_MODIFY_STATE,FALSE,stopEvent));
    if (!stop) return;
    require(SetEvent(stop));
    stop.close();
    for (int i=0;i<100;++i) {
        Handle active(OpenMutexW(SYNCHRONIZE,FALSE,guard));
        Handle other(OpenEventW(SYNCHRONIZE,FALSE,stopEvent));
        if (!active && !other) return;
        active.close();
        other.close();
        Sleep(50);
    }
    throw Error{tr(L"旧接收器尚未退出，请稍后重试。",L"Previous receiver is still stopping. Try again shortly.")};
}
void stopReceiver() {
    stopNamed(guardName,stopName);
    // Stop a receiver left behind by an older TailBridge install as well.
    stopNamed(L"Local\\TailBridge.Clipboard",L"Local\\TailBridge.Clipboard.Stop");
}
SendQueue& queue(bool text) { static SendQueue files, texts; return text?texts:files; }
Handle reading;
void send(Job& job) {
    auto& item=job.item;
    require(unlocked());
    if (!item.png.empty() || item.bitmap) encodeImage(item);
    auto deliver=[&](const string& key) {
        require(unlocked());
        return item.text.empty()?sendFiles(item,key):sendText(key,item.text);
    };
    routeJob(job,deliver,[&](const string& key)->std::optional<bool> {
        auto net=status();
        auto peer=net.find(key);
        if (!peer) return std::nullopt;
        auto message=wstring(tr(L"要把这项剪贴板内容发送到 ",L"Send this clipboard item to "))+
            peer->name+L"?\r\n\r\n"+clipboardLabel(item);
        return MessageBoxW(nullptr,message.c_str(),title,MB_OKCANCEL|MB_ICONQUESTION|MB_DEFBUTTON1|MB_SETFOREGROUND)==IDOK;
    },[](const Payload& candidate) { return dialog(&candidate); });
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
// Both entry points take a read-only snapshot; only the manual settings
// action opens the content confirmation or offers a different device.
bool queueClipboardSend(SendMode mode,HWND settingsOwner=nullptr) {
    auto allowed=[settingsOwner] {
        return unlocked() && (!settingsOwner || GetForegroundWindow()==settingsOwner);
    };
    if (!allowed() || (reading && WaitForSingleObject(reading,0)==WAIT_TIMEOUT)) return false;
    try {
        reading=worker([allowed,mode,destination=defaultPeer()]() mutable {
            try {
                check(OleInitialize(nullptr));
                Finally ole{[]{OleUninitialize();}};
                if (!allowed()) return;
                auto job=captureClipboardJob(mode,std::move(destination));
                if (allowed()) queue(!job.item.text.empty()).push(std::move(job));
            } catch (Error& e) {
                if (!stopped()) notify(e.why?e.why:tr(L"无法读取剪贴板。",L"Cannot read the clipboard."));
            } catch (...) { if (!stopped()) notify(nullptr); }
        });
        return true;
    } catch (...) { return false; }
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
    case WM_APP+3: return binding.key==hotkey();
    case WM_APP+4: {
        auto owner=reinterpret_cast<HWND>(wp);
        wchar_t kind[64]{};
        if (!owner || owner!=GetForegroundWindow() || !GetClassNameW(owner,kind,64) ||
            wcscmp(kind,L"TailNova.UI")) return 0;
        return queueClipboardSend(SendMode::ClipboardButton,owner);
    }
    case WM_HOTKEY:
        if (!binding.key || int(wp)!=binding.id || DWORD(lp)!=binding.key ||
            GetTickCount()-DWORD(GetMessageTime())>1000 || !unlocked()) return 0;
        if (auto editor=(HWND)GetPropW(GetForegroundWindow(),fieldName)) {
            PostMessageW(editor,WM_APP+2,binding.key,0); return 0;
        }
        queueClipboardSend(SendMode::ClipboardHotkey);
        return 0;
    case WM_DESTROY: binding.apply(hwnd,0); return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}
string defaultPeer() {
    auto value=readString(settings,peerName);
    return value.find(L':')==wstring::npos?string():utf8(value);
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
    auto window=FindWindowExW(HWND_MESSAGE,nullptr,nullptr,shortcutName);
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
bool requestClipboard(HWND owner) {
    auto receiver=FindWindowExW(HWND_MESSAGE,nullptr,L"TailNova.Receiver",shortcutName);
    DWORD_PTR accepted=0;
    return receiver && SendMessageTimeoutW(receiver,WM_APP+4,WPARAM(owner),0,SMTO_ABORTIFHUNG,1200,&accepted) && accepted;
}
bool installed() {
    if (!_wcsicmp(readString(runPath,runName).c_str(),receiverCommand().c_str())) return true;
    return readString(runPath,legacyRunName).find(L"--receive")!=wstring::npos;
}
void install(bool enable) {
    if (enable) {
        stopReceiver();
        RegDeleteKeyValueW(HKEY_CURRENT_USER,runPath,legacyRunName);
        auto cmd=receiverCommand();
        writeString(runPath,runName,cmd);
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
        throw Error{tr(L"接收器未能启动。",L"Receiver did not start.")};
    } else {
        stopReceiver();
        RegDeleteKeyValueW(HKEY_CURRENT_USER,runPath,runName);
        RegDeleteKeyValueW(HKEY_CURRENT_USER,runPath,legacyRunName);
        RegDeleteTreeW(HKEY_CURRENT_USER,settings);
        RegDeleteTreeW(HKEY_CURRENT_USER,legacySettings);
    }
}
void enqueue(Payload item) {
    require(unlocked());
    queue(!item.text.empty()).push({std::move(item),defaultPeer()});
}
void notify(const wchar_t* details) {
    if (!details) details=tr(L"发送失败。请检查设备、文件和 Taildrop，重试前请核对已收到的文件。",
        L"Send failed. Check the device, files and Taildrop. Check what arrived before retrying.");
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
    Listener listener;
    SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(listener.changes.h));
    require(WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION));
    locked=!sessionAvailable();
    SendMessageW(hwnd,WM_APP+1,0,0);
    Handle texts,outgoing,drop=worker(tray),files;
    if (readString(settings,L"collectFiles")==L"1") files=worker([]{collectFiles(true);});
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
            drop=worker(tray);
        }
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
    }
    SetEvent(stop);
    WTSUnRegisterSessionNotification(hwnd);
    DestroyWindow(hwnd);
    HANDLE workers[6]={drop};
    DWORD count=1;
    for (HANDLE h:{listener.client.h,outgoing.h,texts.h,reading.h,files.h}) if (h) workers[count++]=h;
    if (WaitForMultipleObjects(count,workers,TRUE,2500)!=WAIT_OBJECT_0) ExitProcess(0);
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
    wstring mode=argc==1?L"--menu":argv[1];
    try {
        if (mode==L"--receive") return receive();
        if (mode==L"--get-files") collectFiles(false);
        else if (mode==L"--auto-files" && argc==3) {
            wstring value=argv[2];
            require(value==L"on" || value==L"off");
            writeString(settings,L"collectFiles",value==L"on"?L"1":L"0");
            if (installed()) install(true);
        }
        else if (mode==L"--install") install(true);
        else if (mode==L"--uninstall") install(false);
        else if (mode==L"--stop") { require(installed()); stopReceiver(); }
        else if (mode==L"--menu") dialog();
        else if (mode==L"--check") {
            auto adapter=tailAdapter();
            require(adapter.index && status().pc==adapter.ip);
        } else if (mode==L"--sendfiles" && argc>2) {
            Job job;
            job.destination=defaultPeer();
            for (int i=2;i<argc;++i) job.item.paths.push_back(absolute(argv[i]));
            send(job);
        } else return 2;
        return 0;
    } catch (...) {
        if (mode==L"--menu" || mode==L"--sendfiles")
            MessageBoxW(nullptr,tr(L"操作失败，请检查文件、设备和 Tailscale。",L"Check your files, devices and Tailscale."),title,MB_ICONERROR);
        return 1;
    }
}
}
