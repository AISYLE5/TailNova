// SPDX-License-Identifier: BSD-3-Clause
#include "modern-prompt.hpp"
#include "core.hpp"
#include "flyout.hpp"
#include "queue.hpp"
#include "receiver.hpp"
#include "shortcuts.hpp"
#include "tray-registration.hpp"
#include "backend-events.hpp"
#include "../common/workspace.hpp"
#include "progress-window.hpp"
#include "process.hpp"
#include "transport.hpp"
#include "../common/ui.hpp"
#include <wtsapi32.h>
#include <shobjidl.h>
#include <optional>

namespace tn {
static void enqueue(Payload item,HWND owner,SendMode mode,const PeerKeys& selection);
namespace {
SendQueue& queue() {static SendQueue pending;return pending;}
Handle reading;
std::optional<Payload> captured;
HWND readingOwner=nullptr;
PeerKeys readingSelection;
SendMode readingMode=SendMode::ChooseEachTime;
bool choosingFiles=false;
IFileOpenDialog* activeFileDialog=nullptr;
void cancelFileDialog(){if(activeFileDialog)activeFileDialog->Close(HRESULT_FROM_WIN32(ERROR_CANCELLED));}
ProgressWindow* receiverProgress=nullptr;
bool send(Job& job) {
    try{
        if(job.allCancelled())return false;
        if(job.progress&&!job.progress->preparing()){job.progress->fail({});return false;}
        auto& item=job.item;
        require(unlocked());
        if(!item.png.empty()||item.bitmap)encodeImage(item); // one captured image for every recipient
        return job.deliver();
    }catch(const Error& e){
        job.failAll(e.hasMessage()?e.why:ui::transferFailed.get());
        if(job.allCancelled())return false;
        throw;
    }catch(...){
        job.failAll(ui::transferFailed.get());
        if(job.allCancelled())return false;
        throw;
    }
}
void sender(bool text) {
    check(OleInitialize(nullptr));
    Finally done{[]{OleUninitialize();}};
    Job job;
    while (!stopped() && queue().pop(job,text)) {
        try { send(job); }
        catch (Error& e) { if (!stopped()&&!receiverProgress) notify(e.why); }
        catch (...) { if (!stopped()&&!receiverProgress) notify(nullptr); }
        job={};
        queue().finish(text);
    }
}
// Empty checked mode is a distinct handled refusal, never a fallback to the
// temporary chooser. Do not even capture the clipboard in this case.
bool hasRecipientSelection(SendMode mode,const PeerKeys& selection,const std::function<void()>& missing={}){
    if(mode!=SendMode::Checked||!selection.empty())return true;
    if(missing)missing();else notify(ui::noCheckedRecipients.get());
    return false;
}
// Start reading on the hotkey, not after the device picker closes. Only the
// worker writes captured, and the receiver reads it after the thread signals.
bool beginClipboardCapture(HWND owner,DWORD sequence,SendMode mode,PeerKeys selection,
                           std::function<Payload()> capture,const std::function<void()>& missing={}){
    if(reading||choosingFiles)return false;
    if(!hasRecipientSelection(mode,selection,missing))return true;
    try {
        readingOwner=owner;
        readingMode=mode;readingSelection=std::move(selection);
        reading=worker([sequence,capture=std::move(capture)]{
            try {
                check(OleInitialize(nullptr));
                Finally ole{[]{OleUninitialize();}};
                if (sequence && sequence!=GetClipboardSequenceNumber())
                    throw Error{tr(L"剪贴板已更改，本次未发送。请重新复制后再试。",L"Clipboard changed. Nothing was sent. Copy the item again.")};
                captured.emplace(capture());
            } catch (Error& e) {
                if (!stopped()) notify(e.why?e.why:tr(L"无法读取剪贴板。",L"Cannot read the clipboard."));
            } catch (...) { if (!stopped()) notify(nullptr); }
        });
        return true;
    } catch (...) { return false; }
}
bool readyToSend(){
    // The receiver may have missed a session unlock notification while it was
    // starting or behind a modal menu. A user-triggered send rechecks actual
    // WTS state rather than remaining permanently locked; OpenInputDesktop
    // remains the final guard, and a failed WTS query fails closed.
    locked=!sessionAvailable();
    return unlocked();
}
bool sendClipboardInteractive(HWND owner,DWORD requestedSequence=0) {
    if(!readyToSend())return false;
    try{return beginClipboardCapture(owner,requestedSequence?requestedSequence:GetClipboardSequenceNumber(),
        sendMode(),selectedPeers(),[]{return captureClipboardPayload();});}
    catch(...){return false;}
}
string chooseRecipient(HWND owner){
    auto model=ui::Devices::load();
    if(!model.available()){notify(model.unavailableReason());return {};}
    POINT pt{};GetCursorPos(&pt);
    int choice=flyout::show(owner,pt,flyout::devices(model));
    if(auto key=model.onlineChoice(choice-1))return *key;
    return {};
}
// Each action snapshots its mode and remembered keys. ChooseEachTime ignores
// every remembered recipient and uses one explicitly chosen temporary key;
// Checked mode never opens a chooser or substitutes another recipient.
std::optional<Job> recipientJob(Payload item,HWND owner,SendMode mode,PeerKeys selected,
                                ProgressWindow* progress,const std::function<string()>& choose={},
                                const std::function<void()>& missing={}){
    if(!hasRecipientSelection(mode,selected,missing))return {};
    if(mode==SendMode::ChooseEachTime){
        auto key=choose?choose():chooseRecipient(owner);
        if(key.empty())return {};
        selected={std::move(key)};
    }
    Job job;job.item=std::move(item);
    // Use the saved stable keys directly. Delivery revalidates each peer
    // against live status; a disappeared/offline peer fails separately.
    for(const auto& key:selected){
        auto task=progress?progress->add(job.item):std::shared_ptr<SendProgress>{};
        if(task)task->target(wide(key));
        job.recipients.push_back({key,std::move(task)});
    }
    return job;
}
constexpr UINT trayMessage=WM_APP+6;
constexpr UINT_PTR sessionRetryTimer=72;
std::atomic_bool sessionNotifications=false;
HANDLE coreRebind=nullptr,fileRebind=nullptr,driveChanged=nullptr;
std::atomic_bool coreAttached=false;
Backend lastBackend=Backend::Unavailable;
std::optional<bool> lastConflict;
// The upstream Windows file server deliberately runs under the desktop user's
// token, never LocalSystem. Keep it only for a private core with actual shares.
// SCM, WTS, IPN and child-exit events drive the lifecycle; no healthy-state poll.
class DrivePublisher {
    std::atomic_bool wanted=false;
    ChildProcess child;
    ULONGLONG retryAt=0,started=0;
    DWORD retry=1000;
    const bool unprivileged=[]{
        HANDLE token{};
        if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return false;
        Handle closeToken(token);TOKEN_ELEVATION elevation{};DWORD size=0;
        return GetTokenInformation(token,TokenElevation,&elevation,sizeof elevation,&size)
            && !elevation.TokenIsElevated;
    }();
    void fail(){
        if(started&&nowMs()-started>=30000)retry=1000;
        child={};started=0;retryAt=nowMs()+retry;retry=std::min<DWORD>(retry*2,30000);
    }
public:
    Handle signal{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    void request(bool publish){
        if(wanted.exchange(publish)!=publish)SetEvent(signal);
    }
    HANDLE process()const{return child.process.h;}
    DWORD timeout()const{
        if(!retryAt)return INFINITE;
        auto now=nowMs();return now>=retryAt?0:DWORD(retryAt-now);
    }
    void stop(){child={};retryAt=started=0;retry=1000;}
    void dispatch(bool exited){
        if(exited)fail();
        try{
            if(!wanted.load()||!unprivileged||!sessionNotifications||!sessionActive()
                ||activeBackend()!=Backend::Private||stopped()){
                stop();return;
            }
            if(child.process|| (retryAt&&timeout()!=0))return;
            retryAt=0;
            auto exe=known(FOLDERID_ProgramFilesX64)+L"\\TailNova\\core\\tailscaled.exe";
            child=launch(exe,L"tailnova-drive-server",true,true);
            started=nowMs();
        }catch(...){fail();}
    }
};
void backendChanged(HWND hwnd){
    Backend current=Backend::Unavailable;
    try{current=activeBackend();}catch(...){}
    bool conflict=false;
    try{conflict=officialServiceConflict();}catch(...){}
    if(!lastConflict.has_value()||*lastConflict!=conflict){
        lastConflict=conflict;
        if(auto gui=FindWindowW(L"TailNova.UI",nullptr))PostMessageW(gui,conflictChangedMessage,conflict,0);
        if(conflict)try{worker([]{
            conflictPrompt(nullptr,title);
        });}catch(...){}
    }
    if(lastBackend!=current){
        lastBackend=current;
        if(coreRebind)SetEvent(coreRebind);
        if(fileRebind)SetEvent(fileRebind);
        if(driveChanged)SetEvent(driveChanged);
        auto changed=reinterpret_cast<HANDLE>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(changed)SetEvent(changed);
        if(auto gui=FindWindowW(L"TailNova.UI",nullptr))PostMessageW(gui,backendChangedMessage,0,0);
    }else if(current!=Backend::Unavailable&&!coreAttached.load()&&coreRebind)SetEvent(coreRebind);
}
void registerSession(HWND hwnd){
    if(WTSRegisterSessionNotification(hwnd,NOTIFY_FOR_THIS_SESSION)){
        sessionNotifications=true;locked=!sessionAvailable();KillTimer(hwnd,sessionRetryTimer);
        auto changed=reinterpret_cast<HANDLE>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        if(changed)SetEvent(changed);
        if(driveChanged)SetEvent(driveChanged);
    }else {locked=true;SetTimer(hwnd,sessionRetryTimer,10000,nullptr);}
}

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
    try{
        ui::activate(choice,launchGui,[&]{sendClipboardInteractive(hwnd);},
            [&]{chooseFilesAndSend(nullptr);},[&]{openReceiveFolder(nullptr);},
            []{if(receiverProgress)receiverProgress->show();},[]{cancelFileDialog();quitDesktop();});
    }catch(...){notify(tr(L"无法完成操作。",L"Could not complete the action."));}
}
LRESULT CALLBACK messages(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    static Shortcuts binding;
    switch (msg) {
    case WM_TIMER:
        if(wp==sessionRetryTimer&&!sessionNotifications)registerSession(hwnd);
        return 0;
    case setupQuitMessage: cancelFileDialog();if(stopping)SetEvent(stopping); return 1;
    case WM_WTSSESSION_CHANGE:
        if (wp==WTS_SESSION_LOCK || wp==WTS_CONSOLE_DISCONNECT || wp==WTS_REMOTE_DISCONNECT)
            {locked=true;cancelFileDialog();}
        else if (wp==WTS_SESSION_UNLOCK || wp==WTS_CONSOLE_CONNECT || wp==WTS_REMOTE_CONNECT)
            locked=!sessionAvailable();
        else return 0;
        SetEvent(reinterpret_cast<HANDLE>(GetWindowLongPtrW(hwnd,GWLP_USERDATA)));
        if(driveChanged)SetEvent(driveChanged);
        return 0;
    case backendChangedMessage: backendChanged(hwnd);return 0;
    case receiveDirChangedMessage: if(fileRebind)SetEvent(fileRebind);return 0;
    case WM_APP+1: return binding.apply(hwnd,hotkey());
    case trayMessage: {
        int event=int(lp);
        if (event==WM_LBUTTONUP || event==WM_LBUTTONDBLCLK) launchGui();
        else if (event==WM_RBUTTONUP || event==WM_CONTEXTMENU) trayMenu(hwnd);
        return 0;
    }
    case WM_APP+8: return sendClipboardInteractive(hwnd,DWORD(wp));
    case WM_APP+9: if(receiverProgress)receiverProgress->show();return 0;
    case WM_APP+10:
        try{chooseFilesAndSend(nullptr);}catch(const Error& e){notify(e.why);}catch(...){notify(nullptr);}
        return 0;
    case WM_HOTKEY:
        if (!binding.key || int(wp)!=binding.id || DWORD(lp)!=binding.key ||
            GetTickCount()-DWORD(GetMessageTime())>1000) return 0;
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

static HWND receiverForAction(){
    ensureReceiver();
    auto receiver=FindWindowExW(HWND_MESSAGE,nullptr,L"TailNova.Receiver",shortcutName);
    require(receiver,tr(L"后台接收器未启动。",L"The background receiver is not ready."));
    DWORD pid=0;GetWindowThreadProcessId(receiver,&pid);
    if(pid)AllowSetForegroundWindow(pid);
    return receiver;
}
static void postReceiverAction(UINT action){
    require(PostMessageW(receiverForAction(),action,0,0));
}
static void requestClipboardCapture(HWND receiver,DWORD sequence){
    // Require the receiver to acknowledge capture; merely posting a message
    // was falsely reported as success when the receiver refused it.
    DWORD_PTR accepted=0;
    require(SendMessageTimeoutW(receiver,WM_APP+8,sequence,0,SMTO_ABORTIFHUNG|SMTO_BLOCK,2000,&accepted)&&accepted,
        tr(L"无法开始发送剪贴板；请确认会话已解锁且没有其他剪贴板或文件选择操作。",L"Could not start clipboard sending. Unlock your session and close any pending selection."));
}
void requestClipboardSend(){
    auto sequence=GetClipboardSequenceNumber();
    requestClipboardCapture(receiverForAction(),sequence);
}
#ifdef TN_RESIZE_TEST
namespace {
HRESULT WINAPI fixtureClipboard(IDataObject** result){
    ComPtr<IDataObject> obj;
    auto hr=SHCreateDataObject(nullptr,0,nullptr,nullptr,IID_PPV_ARGS(&obj));
    if(FAILED(hr))return hr;
    constexpr wchar_t text[]=L"multi-target clipboard fixture";
    FORMATETC fmt{CF_UNICODETEXT,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    STGMEDIUM med{};med.tymed=TYMED_HGLOBAL;med.hGlobal=GlobalAlloc(GHND,sizeof text);
    if(!med.hGlobal)return E_OUTOFMEMORY;
    auto bytes=GlobalLock(med.hGlobal);if(!bytes){GlobalFree(med.hGlobal);return E_OUTOFMEMORY;}
    memcpy(bytes,text,sizeof text);GlobalUnlock(med.hGlobal);
    hr=obj->SetData(&fmt,&med,TRUE);if(FAILED(hr)){GlobalFree(med.hGlobal);return hr;}
    return obj.CopyTo(result);
}
struct FixtureCapture {
    SendMode mode;
    PeerKeys selection;
    int missing=0;
};
LRESULT CALLBACK fixtureClipboardReceiver(HWND h,UINT m,WPARAM w,LPARAM l){
    if(m==WM_APP+8){
        auto* request=reinterpret_cast<FixtureCapture*>(GetWindowLongPtrW(h,GWLP_USERDATA));
        return request&&beginClipboardCapture(h,0,request->mode,request->selection,
            []{return captureClipboardPayload(fixtureClipboard);},[&]{++request->missing;});
    }
    return DefWindowProcW(h,m,w,l);
}
}
void verifyClipboardBatchDispatch(SendMode mode,const PeerKeys& selected){
    require(!reading);
    WNDCLASSW wc{};wc.lpfnWndProc=fixtureClipboardReceiver;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"TailNova.Fixture.ClipboardReceiver";
    require(RegisterClassW(&wc)!=0||GetLastError()==ERROR_CLASS_ALREADY_EXISTS);
    HWND receiver=CreateWindowW(wc.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,wc.hInstance,nullptr);require(receiver);
    Finally destroy{[&]{DestroyWindow(receiver);}};
    FixtureCapture intercepted{mode,selected};SetWindowLongPtrW(receiver,GWLP_USERDATA,(LONG_PTR)&intercepted);
    requestClipboardCapture(receiver,0);
    int choices=0,missing=0;
    auto chooser=[&]{++choices;return string("42:temporary");};
    auto empty=[&]{++missing;};
    Payload files;files.paths={L"C:\\fixture\\not-read.txt"};
    if(mode==SendMode::Checked&&selected.empty()){
        // The actual acknowledged capture path refuses before reading. Files
        // use the same resolver and must likewise never invoke the chooser.
        require(intercepted.missing==1&&!reading&&!captured);
        require(!recipientJob(std::move(files),receiver,mode,selected,nullptr,chooser,empty));
        require(choices==0&&missing==1);return;
    }
    // Changing both settings after the acknowledged click must not alter the
    // saved capture. Test an isolated OLE data object, never the real clipboard.
    intercepted.selection.clear();intercepted.mode=mode==SendMode::Checked?SendMode::ChooseEachTime:SendMode::Checked;
    require(WaitForSingleObject(reading,5000)==WAIT_OBJECT_0);
    Finally clear{[]{captured.reset();readingSelection.clear();readingMode=SendMode::ChooseEachTime;reading.close();}};
    require(captured&&captured->text=="multi-target clipboard fixture");
    require(readingMode==mode&&readingSelection==selected);
    auto expected=mode==SendMode::Checked?selected:PeerKeys{"42:temporary"};
    auto job=recipientJob(std::move(*captured),receiver,readingMode,readingSelection,nullptr,chooser,empty);
    require(job&&job->item.text=="multi-target clipboard fixture"&&job->recipients.size()==expected.size());
    for(size_t i=0;i<expected.size();++i)require(job->recipients[i].key==expected[i]);
    SendQueue isolated;isolated.push(std::move(*job));Job queued;
    require(isolated.pop(queued,true)&&queued.recipients.size()==expected.size());isolated.finish(true);
    auto fileJob=recipientJob(std::move(files),receiver,mode,selected,nullptr,chooser,empty);
    require(fileJob&&fileJob->item.paths.size()==1&&fileJob->recipients.size()==expected.size());
    for(size_t i=0;i<expected.size();++i)require(fileJob->recipients[i].key==expected[i]);
    require(choices==(mode==SendMode::ChooseEachTime?2:0)&&missing==0);
    if(mode==SendMode::ChooseEachTime){
        Payload cancelled;cancelled.text="not sent";
        require(!recipientJob(std::move(cancelled),receiver,mode,selected,nullptr,[]{return string();},empty));
        require(missing==0);
    }
}
#endif
void requestSendProgress(){postReceiverAction(WM_APP+9);}
void openReceiveFolder(HWND owner){
    auto path=wide(receiveDir());
    int ec=SHCreateDirectoryExW(nullptr,path.c_str(),nullptr);
    require(ec==ERROR_SUCCESS||ec==ERROR_ALREADY_EXISTS||ec==ERROR_FILE_EXISTS);
    require(reinterpret_cast<INT_PTR>(ShellExecuteW(owner,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL))>32);
}
void chooseFilesAndSend(HWND owner){
    // The visible workspace delegates to the already-running receiver. Both
    // Home and tray file sends use its existing queue and progress window.
    if(owner){postReceiverAction(WM_APP+10);return;}
    if(!readyToSend()||choosingFiles||reading)return;
    auto mode=sendMode();auto selection=selectedPeers();
    if(!hasRecipientSelection(mode,selection))return;
    choosingFiles=true;Finally reset{[]{choosingFiles=false;}};
    ComPtr<IFileOpenDialog> dialog;
    check(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)));
    DWORD options=0;check(dialog->GetOptions(&options));
    check(dialog->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_ALLOWMULTISELECT));
    dialog->SetTitle(ui::sendFilesLabel.get());
    activeFileDialog=dialog.Get();Finally clearDialog{[]{activeFileDialog=nullptr;}};
    auto result=dialog->Show(owner);activeFileDialog=nullptr;
    if(result==HRESULT_FROM_WIN32(ERROR_CANCELLED))return;
    check(result);ComPtr<IShellItemArray> items;check(dialog->GetResults(&items));
    DWORD count=0;check(items->GetCount(&count));if(!count)return;
    Payload payload;payload.paths.reserve(count);
    for(DWORD i=0;i<count;++i){
        ComPtr<IShellItem> item;check(items->GetItemAt(i,&item));PWSTR path=nullptr;
        check(item->GetDisplayName(SIGDN_FILESYSPATH,&path));
        Finally free{[&]{CoTaskMemFree(path);}};
        payload.paths.emplace_back(path);
    }
    if(unlocked())enqueue(std::move(payload),nullptr,mode,selection);
}
int sendFiles(wchar_t** first,wchar_t** last) {
    auto mode=sendMode();auto selection=selectedPeers();
    if(!hasRecipientSelection(mode,selection))return 1;
    ensureReceiver();
    Payload item;item.paths.assign(first,last);
    ProgressWindow progress(true);
    auto job=recipientJob(std::move(item),nullptr,mode,std::move(selection),&progress);
    if(!job)return 1;
    Handle sending=worker([job=std::move(*job)]() mutable {
        try{check(OleInitialize(nullptr));Finally ole{[]{OleUninitialize();}};require(send(job));}
        catch(...){job.failAll(ui::transferFailed.get());throw;}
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

static void enqueue(Payload item,HWND owner,SendMode mode,const PeerKeys& selection) {
    require(unlocked());
    auto job=recipientJob(std::move(item),owner,mode,selection,receiverProgress);
    if(!job)return;
    if(!unlocked()){job->failAll(tr(L"会话已锁定，未发送。",L"Session locked; not sent."));return;}
    // Keep progress references before moving the single shared snapshot.
    vector<std::shared_ptr<SendProgress>> tasks;
    for(const auto& r:job->recipients)tasks.push_back(r.progress);
    try{queue().push(std::move(*job));}
    catch(const Error& e){for(auto& task:tasks)if(task)task->fail(e.hasMessage()?e.why:ui::transferFailed.get());throw;}
    catch(...){for(auto& task:tasks)if(task)task->fail(ui::transferFailed.get());throw;}
}
void notify(const wchar_t* details) {
    // The original pointer may reference a temporary status/model/exception.
    wstring message=details?details:ui::transferFailed.get();
    try { worker([message=std::move(message)]{ modernPrompt(nullptr,message.c_str(),title,MB_SETFOREGROUND|MB_ICONERROR); }); }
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
    ClipboardListener listener([]{return sessionNotifications.load()&&sessionActive()&&!stopped();});
    BackendEvents serviceEvents;
    DrivePublisher drive;require(bool(drive.signal));driveChanged=drive.signal;
    SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(listener.changes.h));
    // WTS can be unavailable early at sign-in. Keep the tray alive, but treat
    // the session as locked until notifications are registered successfully.
    registerSession(hwnd);
    SendMessageW(hwnd,WM_APP+1,0,0);
    Handle rebind(CreateEventW(nullptr,TRUE,FALSE,nullptr)),inbox(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    require(rebind&&inbox);
    coreRebind=rebind;fileRebind=inbox;
    // Subscribe before the first read; an initial signal also handles races.
    serviceEvents.arm();backendChanged(hwnd);
    Handle lease=worker([h=rebind.h,f=inbox.h,&drive]{
        maintainCoreSession(h,coreAttached,f,[&drive](bool publish){drive.request(publish);});
    });
    Handle texts,outgoing,files=worker([h=inbox.h]{collectFiles(h);});
    while (!stopped()) {
        // Each lane waits for work or its existing sender, never both.
        HANDLE events[9]={stopping,listener.changes,outgoing?outgoing.h:queue().ready(false),
            texts?texts.h:queue().ready(true),listener.ready(),serviceEvents.signal,drive.signal};
        DWORD count=7,readIndex=MAXDWORD,driveIndex=MAXDWORD;
        if(reading){readIndex=count;events[count++]=reading.h;}
        if(auto active=drive.process()){driveIndex=count;events[count++]=active;}
        DWORD result=MsgWaitForMultipleObjectsEx(count,events,
            std::min({listener.timeout(),serviceEvents.timeout(),drive.timeout()}),QS_ALLINPUT,MWMO_INPUTAVAILABLE);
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
        } else if(result==5 || (result==WAIT_TIMEOUT&&serviceEvents.timeout()==0)){
            serviceEvents.refresh();backendChanged(hwnd);
        } else if (result==1 || result==4 || (result==WAIT_TIMEOUT&&listener.timeout()==0)) {
            listener.dispatch(result!=4,hwnd,putClipboard);
        } else if(result==6 || result==driveIndex || (result==WAIT_TIMEOUT&&drive.timeout()==0)){
            drive.dispatch(result==driveIndex);
        } else if (result==readIndex && reading) {
            // Keep reading set during the modal picker to guard against reentry.
            Finally clear{[&]{captured.reset();readingSelection.clear();readingMode=SendMode::ChooseEachTime;reading.close();}};
            try { if (captured && unlocked()) enqueue(std::move(*captured),readingOwner,readingMode,readingSelection); }
            catch (Error& e) { if (!stopped()) notify(e.why); }
            catch (...) { if (!stopped()) notify(nullptr); }
        }
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
    }
    SetEvent(stop);
    drive.stop();
    if (sessionNotifications) WTSUnRegisterSessionNotification(hwnd);
    icon.close();
    DestroyWindow(hwnd);
    HANDLE workers[6]{};
    DWORD count=0;
    for (HANDLE h:{lease.h,listener.client.h,outgoing.h,texts.h,reading.h,files.h}) if (h) workers[count++]=h;
    if (count && WaitForMultipleObjects(count,workers,TRUE,2500)!=WAIT_OBJECT_0) ExitProcess(0);
    reading.close();receiverProgress=nullptr;coreRebind=fileRebind=driveChanged=nullptr;
    stopping=nullptr;
    return 0;
}
} // namespace tn
