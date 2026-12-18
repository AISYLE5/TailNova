// SPDX-License-Identifier: BSD-3-Clause
#include "queue.hpp"
#include "archive.hpp"
#include <wtsapi32.h>
namespace tb {
std::atomic_bool locked=false;
HANDLE stopping=nullptr;
wstring cli() { return known(FOLDERID_ProgramFiles)+L"\\Tailscale\\tailscale.exe"; }
wstring inboxDirectory() { return known(FOLDERID_Downloads); }
wstring recoveryDirectory() {
    wstring dir=L"D:\\DELETE";
    if (GetFileAttributesW(dir.c_str())==INVALID_FILE_ATTRIBUTES) {
        dir=known(FOLDERID_LocalAppData)+L"\\TailBridge\\Consumed";
        SHCreateDirectoryExW(nullptr,dir.c_str(),nullptr);
    }
    return dir;
}
bool unlocked() {
    if (stopped() || locked) return false;
    auto desktop=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
    if (!desktop) return false;
    CloseDesktop(desktop);
    return true;
}
namespace {
constexpr auto settings=L"Software\\TailBridge\\Clipboard2";
constexpr auto runPath=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr auto runName=L"TailBridge Clipboard";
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
void removeMenus() {
    for (auto key:{L"Software\\Classes\\Directory\\Background\\shell\\TailBridgeClip2",
                   L"Software\\Classes\\DesktopBackground\\Shell\\TailBridgeClip2"})
        RegDeleteTreeW(HKEY_CURRENT_USER,key);
}
void stopReceiver() {
    Handle stop(OpenEventW(EVENT_MODIFY_STATE,FALSE,stopName));
    if (!stop) return;
    require(SetEvent(stop));
    stop.close();
    for (int i=0;i<100;++i) {
        Handle guard(OpenMutexW(SYNCHRONIZE,FALSE,guardName));
        Handle other(OpenEventW(SYNCHRONIZE,FALSE,stopName));
        if (!guard && !other) return;
        guard.close();
        other.close();
        Sleep(50);
    }
    throw Error{tr(L"旧接收器尚未退出，请稍后重试。",L"Previous receiver is still stopping. Try again shortly.")};
}
SendQueue& queue() { static SendQueue q; return q; }
Handle reading;
struct CopyRetry {
    HWND window=nullptr,focus=nullptr,hit=nullptr;
    DWORD owner=0,sequence=0;
    ULONGLONG until=0;
};
CopyRetry copyRetry; // Used only by the serialized shortcut worker.
void send(Job& job) {
    auto& item=job.item;
    require(unlocked());
    if (!item.png.empty() || item.bitmap) encodeImage(item);
    auto deliver=[&](const string& key) {
        require(unlocked());
        if (item.text.empty()) return sendFiles(item,key);
        auto net=status();
        auto phone=net.find(key);
        if (!phone) return false;
        sendText(*phone,net.pc,item.text);
        return true;
    };
    if (!job.destination.empty()) {
        if (!item.previewClipboard) {
            if (deliver(job.destination)) return;
        } else {
            auto net=status();
            if (auto peer=net.find(job.destination)) {
                auto message=wstring(tr(L"要把这项剪贴板内容发送到 ",L"Send this clipboard item to "))+
                    peer->name+L"?\r\n\r\n"+clipboardLabel(item);
                if (MessageBoxW(nullptr,message.c_str(),title,MB_OKCANCEL|MB_ICONQUESTION|MB_DEFBUTTON2|MB_SETFOREGROUND)!=IDOK) return;
                if (deliver(job.destination)) return;
            }
        }
        item.defaultUnavailable=true;
    }
    auto key=dialog(&item);
    if (!key.empty()) require(deliver(key));
}
void sender() {
    check(OleInitialize(nullptr));
    Finally done{[]{OleUninitialize();}};
    HANDLE events[]={stopping,queue().ready};
    while (WaitForMultipleObjects(2,events,FALSE,INFINITE)==WAIT_OBJECT_0+1) {
        Job job;
        while (!stopped() && queue().pop(job)) {
            try { send(job); }
            catch (Error& e) { if (!stopped()) notify(e.why); }
            catch (...) { if (!stopped()) notify(nullptr); }
            job={};
        }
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
LRESULT CALLBACK messages(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    static Binding binding;
    switch (msg) {
    case WM_WTSSESSION_CHANGE:
        if (wp==WTS_SESSION_LOCK || wp==WTS_CONSOLE_DISCONNECT || wp==WTS_REMOTE_DISCONNECT) locked=true;
        if (wp==WTS_SESSION_UNLOCK || wp==WTS_CONSOLE_CONNECT || wp==WTS_REMOTE_CONNECT) locked=false;
        return 0;
    case WM_APP+1: return binding.apply(hwnd,hotkey());
    case WM_APP+3: return binding.key==hotkey();
    case WM_APP+4: {
        auto owner=reinterpret_cast<HWND>(wp);
        wchar_t kind[64]{};
        GetClassNameW(owner,kind,64);
        if (!owner || owner!=GetForegroundWindow() || wcscmp(kind,L"TailBridge.UI") ||
            !unlocked() || (reading && WaitForSingleObject(reading,0)==WAIT_TIMEOUT)) return 0;
        try {
            reading=worker([owner] {
                try {
                    check(OleInitialize(nullptr));
                    Finally ole{[]{OleUninitialize();}};
                    if (GetForegroundWindow()!=owner || !unlocked()) return;
                    auto item=shortcutPayload({});
                    if (GetForegroundWindow()==owner && unlocked()) enqueue(std::move(item));
                } catch (Error& e) {
                    if (!stopped()) notify(e.why?e.why:tr(L"无法读取剪贴板。",L"Cannot read the clipboard."));
                } catch (...) { if (!stopped()) notify(nullptr); }
            });
            return 1;
        } catch (...) { return 0; }
    }
    case WM_HOTKEY:
        if (!binding.key || int(wp)!=binding.id || DWORD(lp)!=binding.key ||
            GetTickCount()-DWORD(GetMessageTime())>1000 || !unlocked()) return 0;
        {
            auto foreground=GetForegroundWindow();
            if (auto editor=(HWND)GetPropW(foreground,fieldName)) {
                PostMessageW(editor,WM_APP+2,binding.key,0); return 0;
            }
            if (!foreground || (reading && WaitForSingleObject(reading,0)==WAIT_TIMEOUT)) return 0;
            auto focus=selectionFocus(foreground);
            POINT cursor{};
            const bool haveCursor=GetCursorPos(&cursor);
            const auto hit=haveCursor?WindowFromPoint(cursor):nullptr;
            DWORD owner=0;
            GetWindowThreadProcessId(foreground,&owner);
            const auto sequence=GetClipboardSequenceNumber();
            try {
                reading=worker([foreground,focus,hit,cursor,haveCursor,owner,sequence] {
                    try {
                        const auto changed=tr(L"焦点已切换，未发送。请重新选中内容并按快捷键。",
                            L"Focus changed. Nothing was sent. Select the content and press the shortcut again.");
                        auto stillCurrent=[&]{return GetForegroundWindow()==foreground && selectionFocus(foreground)==focus && unlocked();};
                        require(stillCurrent(),changed);
                        auto prior=std::exchange(copyRetry,CopyRetry{});
                        auto selected=activeSelection(foreground,focus,haveCursor?&cursor:nullptr);
                        require(stillCurrent(),changed);
                        if (selected) {
                            enqueue(std::move(*selected));
                            return;
                        }
                        if (explorerWindow(foreground))
                            throw Error{tr(L"未能确认资源管理器的选区。请重新选中内容再试；未读取剪贴板。",
                                L"Could not confirm the File Explorer selection. Select the content again. The clipboard was not read.")};
                        if (prior.window==foreground && prior.owner==owner && prior.until>=GetTickCount64()) {
                            // The same foreground window can host a renderer in another process.
                            // Only allow native children that still belong to this exact window.
                            auto ownerOf=[&](HWND child) {
                                DWORD pid=0;
                                if (child && GetAncestor(child,GA_ROOT)==foreground)
                                    GetWindowThreadProcessId(child,&pid);
                                return pid;
                            };
                            DWORD seen[5]{};
                            size_t n=0;
                            for (DWORD pid:{owner,ownerOf(prior.focus),ownerOf(prior.hit),ownerOf(focus),ownerOf(hit)}) {
                                if (!pid || std::find(seen,seen+n,pid)!=seen+n) continue;
                                seen[n++]=pid;
                                if (auto item=copiedText(prior.sequence,pid)) {
                                    require(stillCurrent(),changed);
                                    enqueue(std::move(*item));
                                    return;
                                }
                            }
                        }
                        copyRetry={foreground,focus,hit,owner,sequence,GetTickCount64()+45000};
                        throw Error{tr(L"该应用没有提供可读的选区。请在同一窗口按 Ctrl+C 复制选中文字，再按发送快捷键。不会发送旧剪贴板。",
                            L"This app did not expose its selection. Press Ctrl+C to copy the selected text in the same window, then press the send shortcut again. Old clipboard content will not be sent.")};
                    } catch (Error& e) {
                        if (!stopped()) notify(e.why?e.why:tr(L"无法读取当前选区或剪贴板。请先复制内容后重试。",
                            L"Cannot read the selection or clipboard. Copy the content and try again."));
                    } catch (...) { if (!stopped()) notify(nullptr); }
                });
            } catch (...) { notify(nullptr); }
            return 0;
        }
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
    auto receiver=FindWindowExW(HWND_MESSAGE,nullptr,L"TailBridge.Receiver",shortcutName);
    DWORD_PTR accepted=0;
    return receiver && SendMessageTimeoutW(receiver,WM_APP+4,WPARAM(owner),0,SMTO_ABORTIFHUNG,1200,&accepted) && accepted;
}
bool installed() { return !_wcsicmp(readString(runPath,runName).c_str(),receiverCommand().c_str()); }
void install(bool enable) {
    removeMenus();
    if (enable) {
        stopReceiver();
        auto cmd=receiverCommand();
        writeString(runPath,runName,cmd);
        STARTUPINFOW si{sizeof si};
        PROCESS_INFORMATION pi{};
        require(CreateProcessW(exe().c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi));
        Handle process(pi.hProcess),thread(pi.hThread);
        for (int i=0;i<60;++i) {
            auto window=FindWindowExW(HWND_MESSAGE,nullptr,L"TailBridge.Receiver",shortcutName);
            DWORD pid=0;
            if (window && GetWindowThreadProcessId(window,&pid) && pid==pi.dwProcessId) return;
            if (WaitForSingleObject(process,25)!=WAIT_TIMEOUT) break;
        }
        throw Error{tr(L"接收器未能启动。",L"Receiver did not start.")};
    } else if (installed()) {
        stopReceiver();
        require(!RegDeleteKeyValueW(HKEY_CURRENT_USER,runPath,runName));
        RegDeleteTreeW(HKEY_CURRENT_USER,settings);
    }
}
void enqueue(Payload item) {
    require(unlocked());
    queue().push({std::move(item),defaultPeer()});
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
    removeMenus();
    WNDCLASSW cls{};
    cls.lpfnWndProc=messages; cls.hInstance=GetModuleHandleW(nullptr); cls.lpszClassName=L"TailBridge.Receiver";
    RegisterClassW(&cls);
    HWND hwnd=CreateWindowExW(0,cls.lpszClassName,shortcutName,0,0,0,0,0,HWND_MESSAGE,nullptr,cls.hInstance,nullptr);
    require(hwnd);
    WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION);
    SendMessageW(hwnd,WM_APP+1,0,0);
    Handle outgoing=worker(sender),drop=worker(tray),incoming=worker([hwnd]{watch(hwnd,putClipboard);});
    while (!stopped()) {
        HANDLE events[]={stopping,drop,incoming,outgoing};
        DWORD result=MsgWaitForMultipleObjectsEx(4,events,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if (result==WAIT_OBJECT_0 || result==WAIT_FAILED) break;
        if (result>=1 && result<=3) {
            if (WaitForSingleObject(stop,1000)==WAIT_OBJECT_0) break;
            if (result==1) drop=worker(tray);
            if (result==2) incoming=worker([hwnd]{watch(hwnd,putClipboard);});
            if (result==3) outgoing=worker(sender);
        }
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
    }
    SetEvent(stop);
    WTSUnRegisterSessionNotification(hwnd);
    DestroyWindow(hwnd);
    HANDLE workers[]={outgoing,drop,incoming,reading};
    if (WaitForMultipleObjects(reading?4:3,workers,TRUE,2500)!=WAIT_OBJECT_0) ExitProcess(0);
    reading.close();
    stopping=nullptr;
    return 0;
}
int run(int argc,wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(OleInitialize(nullptr))) return 1;
    Finally ole{[]{OleUninitialize();}};
    wstring mode=argc==1?L"--menu":argv[1];
    try {
        if (mode==L"--receive") return receive();
        if (mode==L"--install") install(true);
        else if (mode==L"--uninstall") install(false);
        else if (mode==L"--stop") { require(installed()); stopReceiver(); }
        else if (mode==L"--menu") dialog();
        else if (mode==L"--check") {
            auto dir=known(FOLDERID_Downloads);
            DWORD a=GetFileAttributesW(dir.c_str());
            require(a!=INVALID_FILE_ATTRIBUTES && (a&FILE_ATTRIBUTE_DIRECTORY) && !status().pc.empty());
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
