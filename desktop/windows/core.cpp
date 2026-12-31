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
#include "../common/status-events.hpp"
#include <wtsapi32.h>
#include <shobjidl.h>
#include <optional>
#include <deque>
#include <algorithm>
#include <charconv>

namespace tn {
static void enqueue(Payload item,HWND owner,SendMode mode,const PeerKeys& selection,const string& identity,const string& session,const ui::Devices& model,uint64_t epoch);
namespace {
SendQueue& queue() {static SendQueue pending;return pending;}
Handle reading;
std::optional<Payload> captured;
HWND readingOwner=nullptr;
PeerKeys readingSelection;
string readingIdentity,readingSession;
ui::Devices readingModel;
enum class ReadAction { Clipboard,Files,Enqueued };
ReadAction readingAction=ReadAction::Clipboard;
std::atomic_uint64_t desktopEpoch{0};uint64_t readingEpoch=0;
struct ExternalFiles {Payload payload;string identity,session;SendMode mode;PeerKeys selection;uint64_t epoch=0;};
std::deque<string> recentRequests;
std::deque<uint64_t> recentClipRequests;
std::optional<ExternalFiles> externalFiles;
constexpr ULONG_PTR externalFilesTag=0x544e4630+tailnovaProtocol; // TNF1
constexpr ULONG_PTR interactiveSendTag=0x544e4930+tailnovaProtocol; // TNI1
HANDLE coreRebind=nullptr,fileRebind=nullptr,driveChanged=nullptr;
bool chooseFilesInteractive(const SendScope& expected={});
SendMode readingMode=SendMode::ChooseEachTime;
std::atomic<HWND> activeFileWindow=nullptr,activeRecipientWindow=nullptr;
void cancelFileDialog(){
    if(auto hwnd=activeFileWindow.load())PostMessageW(hwnd,WM_CLOSE,0,0);
    if(auto hwnd=activeRecipientWindow.load())PostMessageW(hwnd,flyout::refreshMessage,0,0);
}
ProgressWindow* receiverProgress=nullptr;
bool send(Job& job) {
    try{
        if(job.allCancelled())return false;
        auto& item=job.item;
        require(unlocked());
        require(validPeerKey(job.identity)&&([&]{auto n=identityStatus();return n.identity==job.identity&&n.session==job.session&&n.protocol==tailnovaProtocol;})(), tr(L"账号已切换，任务未发送。",L"Account changed. Job was not sent."));
        if(!item.validatedImage&&(!item.png.empty()||item.bitmap))encodeImage(item); // one captured image for every recipient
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
// Pin the scope cached at the actual trigger (and, for the GUI, the scope
// displayed at that click). Only an explicitly unbound trigger may discover
// the current authenticated session when the lease has not populated it.
void confirmInteractiveScope(const SendScope& cached,const SendScope& expected){
    auto lockedSession=tr(L"桌面会话已锁定或切换，请解锁后重试。",L"Desktop session locked or changed. Unlock and try again.");
    require(unlocked()&&readingEpoch==desktopEpoch.load(),lockedSession);
    Network now;
    try{now=identityStatus();}
    catch(const Error& e){
        if(e.hasMessage())throw;
        throw Error{tr(L"无法读取 TailNova 核心状态，请重试。",L"Unable to read TailNova core status. Try again.")};
    }
    auto scope=sendScope(now,cached,expected);
    auto current=accountScope(now);
    if(!scope&&validScope(current)&&!emptyScope(cached)&&cached!=current&&coreRebind)SetEvent(coreRebind);
    require(scope.has_value(),tr(L"连接、账号或会话已变化，请重试。",L"Connection, account or session changed. Try again."));
    require(unlocked()&&readingEpoch==desktopEpoch.load(),lockedSession);
    readingIdentity=std::move(scope->first);readingSession=std::move(scope->second);
}
// Start reading on the hotkey, not after the device picker closes. Only the
// worker writes captured, and the receiver reads it after the thread signals.
bool beginClipboardCapture(HWND owner,DWORD sequence,SendMode mode,PeerKeys selection,
                           std::function<Payload()> capture,const std::function<void()>& missing={},
                           bool resolveScope=false,const SendScope& expected={}){
    if(reading||externalFiles)return false;
    if(!resolveScope&&!hasRecipientSelection(mode,selection,missing))return true;
    try {
        readingOwner=owner;
        readingMode=mode;readingSelection=std::move(selection);readingIdentity.clear();readingSession.clear();
        readingAction=ReadAction::Clipboard;readingEpoch=desktopEpoch.load();
        auto cached=resolveScope?receiverScope():SendScope{};
        reading=worker([sequence,capture=std::move(capture),resolveScope,cached=std::move(cached),expected]{
            try {
                check(OleInitialize(nullptr));
                Finally ole{[]{OleUninitialize();}};
                auto clipboardChanged=tr(L"剪贴板已更改，本次未发送。请重新复制后再试。",L"Clipboard changed. Nothing was sent. Copy the item again.");
                require(!sequence||sequence==GetClipboardSequenceNumber(),clipboardChanged);
                if(resolveScope){
                    require(sequence!=0,clipboardChanged);
                    confirmInteractiveScope(cached,expected);
                    readingSelection=selectedPeers(readingIdentity);
                    if(!hasRecipientSelection(readingMode,readingSelection))return;
                    require(sequence==GetClipboardSequenceNumber(),clipboardChanged);
                    require(unlocked()&&readingEpoch==desktopEpoch.load());
                }
                auto payload=capture();
                if(resolveScope){
                    require(sequence==GetClipboardSequenceNumber(),clipboardChanged);
                    require(unlocked()&&readingEpoch==desktopEpoch.load());
                    readingModel=ui::Devices::load();require(readingModel.protocol==tailnovaProtocol&&readingModel.identity==readingIdentity&&readingModel.session==readingSession);
                }
                captured.emplace(std::move(payload));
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
bool sendClipboardInteractive(HWND owner,std::optional<DWORD> requestedSequence={},const SendScope& expected={}) {
    if(!readyToSend())return false;
    try{
        auto sequence=requestedSequence.value_or(0);
        if(!requestedSequence)sequence=GetClipboardSequenceNumber();
        if(!sequence)return false;
        return beginClipboardCapture(owner,sequence,sendMode(),{},[]{return captureClipboardBounded();},{},true,expected);
    }
    catch(...){return false;}
}
string chooseRecipient(HWND owner,const ui::Devices& model,bool isText){
    if(!model.available(isText)){notify(model.unavailableReason(isText));return {};}
    struct Feed {
        Handle cancel{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
        std::mutex lock;HWND host=nullptr;bool invalid=false;
    };
    auto feed=std::make_shared<Feed>();
    // USER32 popup rows stay immutable while mouse/keyboard selection is
    // underway. Session changes close the menu; peer changes are checked
    // against the clicked stable ID before creating any transfer.
    if(feed->cancel)try{worker([feed,id=model.identity,session=model.session]{
        watchStatusEvents(feed->cancel,[&](StatusEvent event,bool){
            if(event==StatusEvent::Changed||WaitForSingleObject(feed->cancel,0)!=WAIT_TIMEOUT)return;
            bool same=false;
            if(event!=StatusEvent::Disconnected)try{
                auto n=identityStatus();same=n.protocol==tailnovaProtocol&&n.online&&n.identity==id&&n.session==session;
            }catch(...){}
            if(same)return;
            std::lock_guard guard(feed->lock);feed->invalid=true;
            if(feed->host)PostMessageW(feed->host,flyout::refreshMessage,0,0);
        });
    });}catch(...){}
    Finally cancel{[&]{if(feed->cancel)SetEvent(feed->cancel);}};
    POINT pt{};GetCursorPos(&pt);
    int choice=flyout::show(owner,pt,flyout::devices(model,isText),[feed](HWND hwnd){
        std::lock_guard guard(feed->lock);feed->host=hwnd;activeRecipientWindow=hwnd;
        if(hwnd&&(feed->invalid||!unlocked()||stopped()))PostMessageW(hwnd,flyout::refreshMessage,0,0);
    });
    if(!choice||!unlocked())return {};
    {std::lock_guard guard(feed->lock);if(feed->invalid)return {};}
    if(auto key=model.onlineChoice(choice-1,isText))try{
        auto n=peerStatus(*key,false,nowMs()+5000);
        if(n.protocol==tailnovaProtocol&&n.identity==model.identity&&n.session==model.session&&
            (isText?n.find(*key):n.findFile(*key)))return *key;
    }catch(...){}
    notify(tr(L"该设备或账号已改变，请重新选择。",L"That device or account changed. Choose again."));
    return {};
}

std::optional<Job> recipientJob(Payload item,HWND owner,SendMode mode,PeerKeys selected,
                                ProgressWindow* progress,const std::function<string()>& choose={},
                                const std::function<void()>& missing={},const string& identity={},const string& session={},const ui::Devices* snapshot=nullptr){
    if(!hasRecipientSelection(mode,selected,missing))return {};
    // The injected chooser is used by the native isolated fixture, not by any
    // production caller. Live sends always use the authoritative peer model.
    const size_t requested=mode==SendMode::Checked?selected.size():1;
    auto model=snapshot?*snapshot:ui::Devices{};
    if(!choose){
        require(model.protocol==tailnovaProtocol&&validSession(session)&&model.session==session&&!model.identity.empty()&&model.identity==identity,tr(L"账号已切换，任务未发送。",L"Account changed. Job was not sent."));
        if(mode==SendMode::Checked)selected=model.onlineSelection(selected,item.isText());
        if(mode==SendMode::Checked&&selected.empty()){
            notify(tr(L"勾选的设备均无法接收此内容。",L"No selected device can receive this payload."));return {};
        }
    }
    bool isText=item.isText();
    const auto count=mode==SendMode::Checked?selected.size():1;
    auto batch=requested>1?std::make_shared<SendBatch>(count,requested-count):nullptr;
    auto job=selectRecipientJob(std::move(item),mode,std::move(selected),
        [&]{return choose?choose():chooseRecipient(owner,model,isText);},
        [&](const Payload& payload,Recipient& recipient){
            if(progress){
                recipient.progress=progress->add(payload,batch);
                recipient.progress->target(model.recipientName(recipient.key));
            }
        });
    if(job){job->identity=identity;job->session=session;}
    return job;
}
bool prepareFiles(ExternalFiles request,HWND owner){
    if(reading||!unlocked()||request.epoch!=desktopEpoch.load())return false;
    readingIdentity=request.identity;readingSession=request.session;readingMode=request.mode;readingOwner=owner;
    readingSelection=std::move(request.selection);readingAction=ReadAction::Files;readingEpoch=request.epoch;
    try{
        auto item=std::make_shared<Payload>(std::move(request.payload));
        reading=worker([item]{
            try{readingModel=ui::Devices::load();
                require(readingModel.protocol==tailnovaProtocol&&readingModel.identity==readingIdentity&&readingModel.session==readingSession&&validSession(readingSession));
                captured.emplace(std::move(*item));
            }catch(...){if(!stopped())notify(tr(L"账号或会话已切换，任务未发送。",L"Account or session changed. Job was not sent."));}
        });return true;
    }catch(...){return false;}
}
constexpr UINT trayMessage=WM_APP+6;
constexpr UINT_PTR sessionRetryTimer=72;
std::atomic_bool sessionNotifications=false;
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
struct BackendSnapshot{Backend current=Backend::Unavailable;bool conflict=false;};
bool backendReading=false,backendAgain=false;
void applyBackendSnapshot(HWND hwnd,const BackendSnapshot& snapshot){
    auto current=snapshot.current;bool conflict=snapshot.conflict;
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
        if(auto gui=FindWindowW(L"TailNova.UI",nullptr))PostMessageW(gui,backendChangedMessage,0,0);
    }else if(current!=Backend::Unavailable&&!coreAttached.load()&&coreRebind)SetEvent(coreRebind);
    // A same-state SCM notification still invalidates its verified PID until
    // this snapshot finishes; allow the listener to rebind that gap.
    auto changed=reinterpret_cast<HANDLE>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(changed)SetEvent(changed);
}
void backendChanged(HWND hwnd){
    if(backendReading){backendAgain=true;return;}
    backendReading=true;
    try{worker([hwnd]{
        auto result=std::make_unique<BackendSnapshot>();
        try{result->current=activeBackend();}catch(...){}
        try{result->conflict=officialServiceConflict();}catch(...){}
        if(PostMessageW(hwnd,WM_APP+12,0,reinterpret_cast<LPARAM>(result.get())))result.release();
    });}catch(...){backendReading=false;}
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
            []{if(receiverProgress)receiverProgress->toggle();},[]{cancelFileDialog();quitDesktop();});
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
        if (wp==WTS_SESSION_LOCK || wp==WTS_CONSOLE_DISCONNECT || wp==WTS_REMOTE_DISCONNECT || wp==WTS_SESSION_LOGOFF)
            {locked=true;++desktopEpoch;cancelFileDialog();}
        // WTS_SESSION_DESKTOP_READY (0xF) is absent from older SDK headers.
        else if (wp==WTS_SESSION_UNLOCK || wp==WTS_CONSOLE_CONNECT || wp==WTS_REMOTE_CONNECT || wp==WTS_SESSION_LOGON || wp==0xF){
            locked=!sessionAvailable();
            if(!locked&&coreRebind&&emptyScope(receiverScope()))SetEvent(coreRebind);
        }
        else return 0;
        SetEvent(reinterpret_cast<HANDLE>(GetWindowLongPtrW(hwnd,GWLP_USERDATA)));
        if(driveChanged)SetEvent(driveChanged);
        return 0;
    case backendChangedMessage: backendChanged(hwnd);return 0;
    case WM_APP+12:{
        std::unique_ptr<BackendSnapshot> snapshot(reinterpret_cast<BackendSnapshot*>(lp));
        backendReading=false;
        if(backendAgain){backendAgain=false;backendChanged(hwnd);}
        else if(snapshot)applyBackendSnapshot(hwnd,*snapshot);
        return 0;
    }
    case receiveDirChangedMessage: if(fileRebind)SetEvent(fileRebind);return 0;
    case WM_APP+1: return binding.apply(hwnd,hotkey());
    case trayMessage: {
        int event=int(lp);
        if (event==WM_LBUTTONUP || event==WM_LBUTTONDBLCLK) launchGui();
        else if (event==WM_RBUTTONUP || event==WM_CONTEXTMENU) trayMenu(hwnd);
        return 0;
    }
    case WM_APP+8:{
        uint64_t id=uint64_t(lp);
        if(!id||std::find(recentClipRequests.begin(),recentClipRequests.end(),id)!=recentClipRequests.end())return 0;
        auto accepted=sendClipboardInteractive(hwnd,DWORD(wp));
        if(accepted){recentClipRequests.push_back(id);if(recentClipRequests.size()>64)recentClipRequests.pop_front();}
        return accepted;
    }
    case WM_APP+9: if(receiverProgress)receiverProgress->toggle();return 0;
    case WM_COPYDATA:{
        auto data=reinterpret_cast<const COPYDATASTRUCT*>(lp);
        if(!data||(data->dwData!=externalFilesTag&&data->dwData!=interactiveSendTag)||!data->lpData||data->cbData<2*sizeof(wchar_t)||
           data->cbData>maxPathBytes||data->cbData%sizeof(wchar_t)||externalFiles||reading)return 0;
        if(data->dwData==interactiveSendTag&&data->cbData>1024)return 0;
        if(data->dwData==externalFilesTag&&!readyToSend())return 0;
        try{
            std::wstring_view wire(static_cast<const wchar_t*>(data->lpData),data->cbData/sizeof(wchar_t));
            if(wire.back()!=L'\0')return 0;
            auto request=readScopedRequest(wire);
            require(std::find(recentRequests.begin(),recentRequests.end(),request.id)==recentRequests.end());
            if(data->dwData==interactiveSendTag){
                auto action=nextRequestField(wire);
                bool accepted=false;
                if(action==L"clipboard"){
                    auto value=utf8(nextRequestField(wire));DWORD sequence=0;
                    auto parsed=std::from_chars(value.data(),value.data()+value.size(),sequence);
                    require(sequence&&parsed.ec==std::errc{}&&parsed.ptr==value.data()+value.size()&&wire.empty());
                    accepted=sendClipboardInteractive(hwnd,sequence,request.scope);
                }else if(action==L"files"){
                    require(wire.empty());accepted=chooseFilesInteractive(request.scope);
                }
                if(!accepted)return 0;
            }else{
                ExternalFiles files;files.identity=std::move(request.scope.first);files.session=std::move(request.scope.second);
                files.epoch=desktopEpoch.load();files.mode=sendMode();files.selection=selectedPeers(files.identity);
                while(!wire.empty()){require(files.payload.paths.size()<maxFileItems);files.payload.paths.push_back(nextRequestField(wire));}
                require(!files.payload.paths.empty());
                externalFiles=std::move(files);
                if(!PostMessageW(hwnd,WM_APP+11,0,0)){externalFiles.reset();return 0;}
            }
            recentRequests.push_back(std::move(request.id));if(recentRequests.size()>64)recentRequests.pop_front();return 1;
        }catch(...){return 0;}
    }
    case WM_APP+11:
        if(externalFiles&&!reading){auto request=std::move(*externalFiles);externalFiles.reset();
            try{if(readyToSend())require(prepareFiles(std::move(request),hwnd));}
            catch(const Error& e){notify(e.why);}catch(...){notify(nullptr);}}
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
    GUID guid{};check(CoCreateGuid(&guid));uint64_t id=0;memcpy(&id,&guid,sizeof id);if(!id)id=1;
    require(SendMessageTimeoutW(receiver,WM_APP+8,sequence,LPARAM(id),SMTO_ABORTIFHUNG|SMTO_BLOCK,2000,&accepted)&&accepted,
        tr(L"无法开始发送剪贴板；请确认会话已解锁且没有其他剪贴板或文件选择操作。",L"Could not start clipboard sending. Unlock your session and close any pending selection."));
}
static string scopedNonce(){
    GUID guid{};check(CoCreateGuid(&guid));string id;constexpr char digits[]="0123456789abcdef";
    for(auto c:std::span<const unsigned char>(reinterpret_cast<const unsigned char*>(&guid),sizeof guid)){id+=digits[c>>4];id+=digits[c&15];}
    return id;
}
static void requestScopedAction(ULONG_PTR tag,const SendScope& scope,const PathList& fields,const wchar_t* denied,DWORD timeout){
    auto wire=scopedRequestPrefix(scope,scopedNonce());
    for(const auto& field:fields){
        require(!field.empty()&&field.find(L'\0')==wstring::npos);
        wire+=field;wire+=L'\0';require(wire.size()*sizeof(wchar_t)<=maxPathBytes);
    }
    COPYDATASTRUCT request{tag,DWORD(wire.size()*sizeof(wchar_t)),wire.data()};
    DWORD_PTR accepted=0;
    require(SendMessageTimeoutW(receiverForAction(),WM_COPYDATA,0,reinterpret_cast<LPARAM>(&request),SMTO_ABORTIFHUNG|SMTO_BLOCK,timeout,&accepted)&&accepted,denied);
}
void requestClipboardSend(bool waitAck,const SendScope& expected){
    auto sequence=GetClipboardSequenceNumber();
    require(sequence,tr(L"无法确认剪贴板内容，请重新复制后再试。",L"Cannot confirm the clipboard. Copy the item again."));
    if(waitAck&&emptyScope(expected)){requestClipboardCapture(receiverForAction(),sequence);return;}
    require(validScope(expected),tr(L"账号或会话不可用。",L"Account or session unavailable."));
    auto request=[sequence,expected]{requestScopedAction(interactiveSendTag,expected,{L"clipboard",std::to_wstring(sequence)},
        tr(L"无法开始发送剪贴板，请稍后重试。",L"Could not start clipboard sending. Try again."),2000);};
    if(waitAck){request();return;}
    worker([request]{try{request();}catch(const Error& e){notify(e.why);}catch(...){notify(nullptr);}});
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
void requestSendProgress(){worker([]{try{postReceiverAction(WM_APP+9);}catch(const Error& e){notify(e.why);}catch(...){notify(nullptr);}});}
void openReceiveFolder(HWND owner){
    auto path=wide(receiveDir());
    int ec=SHCreateDirectoryExW(nullptr,path.c_str(),nullptr);
    require(ec==ERROR_SUCCESS||ec==ERROR_ALREADY_EXISTS||ec==ERROR_FILE_EXISTS);
    require(reinterpret_cast<INT_PTR>(ShellExecuteW(owner,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL))>32);
}
namespace {
struct FilePickerEvents final:IFileDialogEvents{
    std::atomic<ULONG> references{1};
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** result)override{
        if(!result)return E_POINTER;*result=nullptr;
        if(id!=IID_IUnknown&&id!=IID_IFileDialogEvents)return E_NOINTERFACE;
        *result=static_cast<IFileDialogEvents*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return ++references;}
    ULONG STDMETHODCALLTYPE Release()override{auto n=--references;if(!n)delete this;return n;}
    void update(IFileDialog* dialog){
        ComPtr<IOleWindow> window;
        if(SUCCEEDED(dialog->QueryInterface(IID_PPV_ARGS(&window)))){HWND hwnd{};if(SUCCEEDED(window->GetWindow(&hwnd)))activeFileWindow=hwnd;}
        if(!unlocked()||stopped())dialog->Close(HRESULT_FROM_WIN32(ERROR_CANCELLED));
    }
    HRESULT STDMETHODCALLTYPE OnFileOk(IFileDialog*)override{return unlocked()?S_OK:S_FALSE;}
    HRESULT STDMETHODCALLTYPE OnFolderChanging(IFileDialog*,IShellItem*)override{return unlocked()?S_OK:S_FALSE;}
    HRESULT STDMETHODCALLTYPE OnFolderChange(IFileDialog* d)override{update(d);return S_OK;}
    HRESULT STDMETHODCALLTYPE OnSelectionChange(IFileDialog* d)override{update(d);return S_OK;}
    HRESULT STDMETHODCALLTYPE OnShareViolation(IFileDialog*,IShellItem*,FDE_SHAREVIOLATION_RESPONSE* result)override{if(result)*result=FDESVR_DEFAULT;return S_OK;}
    HRESULT STDMETHODCALLTYPE OnTypeChange(IFileDialog* d)override{update(d);return S_OK;}
    HRESULT STDMETHODCALLTYPE OnOverwrite(IFileDialog*,IShellItem*,FDE_OVERWRITE_RESPONSE* result)override{if(result)*result=FDEOR_DEFAULT;return S_OK;}
};
struct PickerFailure {HRESULT code;const wchar_t* stage;};
void checkPicker(HRESULT code,const wchar_t* stage){if(FAILED(code))throw PickerFailure{code,stage};}
std::optional<Payload> pickNativeFiles(){
    if(!unlocked())return {};
    auto setup=tr(L"无法初始化 Windows 文件选择器。",L"Cannot initialize the Windows file picker.");
    ComPtr<IFileOpenDialog> dialog;
    checkPicker(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)),setup);
    DWORD options=0;checkPicker(dialog->GetOptions(&options),setup);
    checkPicker(dialog->SetOptions(options|FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_ALLOWMULTISELECT),setup);
    checkPicker(dialog->SetTitle(ui::sendFilesLabel.get()),setup);
    ComPtr<IFileDialogEvents> events;events.Attach(new FilePickerEvents);
    DWORD cookie=0;checkPicker(dialog->Advise(events.Get(),&cookie),setup);
    Finally clear{[&]{activeFileWindow=nullptr;dialog->Unadvise(cookie);}};
    auto result=dialog->Show(nullptr);
    if(result==HRESULT_FROM_WIN32(ERROR_CANCELLED)||!unlocked())return {};
    checkPicker(result,tr(L"Windows 未能显示文件选择器。",L"Windows could not show the file picker."));
    auto selected=tr(L"无法读取选中的文件。",L"Cannot read the selected files.");
    ComPtr<IShellItemArray> items;checkPicker(dialog->GetResults(&items),selected);
    DWORD count=0;checkPicker(items->GetCount(&count),selected);if(!count)return {};require(count<=maxFileItems,selected);
    Payload payload;payload.paths.reserve(count);
    for(DWORD i=0;i<count;++i){
        ComPtr<IShellItem> item;checkPicker(items->GetItemAt(i,&item),selected);PWSTR path=nullptr;
        checkPicker(item->GetDisplayName(SIGDN_FILESYSPATH,&path),selected);
        Finally free{[&]{CoTaskMemFree(path);}};
        payload.paths.emplace_back(path);
    }
    return payload;
}
}
namespace {
bool chooseFilesInteractive(const SendScope& expected){
    if(!readyToSend()||reading||externalFiles)return false;
    readingAction=ReadAction::Files;readingOwner=nullptr;readingMode=sendMode();readingEpoch=desktopEpoch.load();
    auto cached=receiverScope();readingIdentity.clear();readingSession.clear();
    // The native COM picker can run a modal STA message pump without blocking
    // the receiver's service/network/file/clipboard event loop.
    reading=worker([cached=std::move(cached),expected]{
        try{
            // LocalAPI's SCM cold-path uses shell known folders; initialize STA
            // before any account query, just like the clipboard worker.
            checkPicker(OleInitialize(nullptr),tr(L"无法初始化 Windows COM。",L"Cannot initialize Windows COM."));
            Finally ole{[]{OleUninitialize();}};
            confirmInteractiveScope(cached,expected);
            readingSelection=selectedPeers(readingIdentity);
            if(!hasRecipientSelection(readingMode,readingSelection))return;
            if(!unlocked()||readingEpoch!=desktopEpoch.load())return;
            auto payload=pickNativeFiles();if(!payload||!unlocked()||readingEpoch!=desktopEpoch.load())return;
            readingModel=ui::Devices::load();
            require(readingModel.protocol==tailnovaProtocol&&readingModel.identity==readingIdentity&&readingModel.session==readingSession);
            captured.emplace(std::move(*payload));
        }catch(const PickerFailure& e){
            if(!stopped()){
                wchar_t code[16];swprintf(code,std::size(code),L"0x%08lX",static_cast<unsigned long>(e.code));
                notify((wstring(e.stage)+L" ("+code+L")").c_str());
            }
        }catch(const Error& e){if(!stopped())notify(e.why?e.why:tr(L"无法准备发送文件。",L"Cannot prepare file sending."));}
        catch(...){if(!stopped())notify(tr(L"无法准备发送文件。",L"Cannot prepare file sending."));}
    });
    return true;
}
}
void chooseFilesAndSend(HWND owner,const SendScope& expected){
    if(!owner){(void)chooseFilesInteractive(expected);return;}
    require(validScope(expected),tr(L"账号或会话不可用。",L"Account or session unavailable."));
    worker([expected]{try{requestScopedAction(interactiveSendTag,expected,{L"files"},
        tr(L"无法打开文件选择器，请稍后重试。",L"Could not open the file picker. Try again."),2000);}
        catch(const Error& e){notify(e.why);}catch(...){notify(nullptr);}});
}

int sendFiles(wchar_t** first,wchar_t** last) {
    ensureReceiver();
    auto current=identityStatus();require(current.protocol==tailnovaProtocol&&current.online&&validPeerKey(current.identity)&&validSession(current.session));
    require(last>first&&size_t(last-first)<=maxFileItems);
    PathList paths;size_t bytes=0;
    for(auto p=first;p!=last;++p){
        require(*p&&**p);
        auto length=wcslen(*p);require(length<(maxPathBytes-bytes)/sizeof(wchar_t));
        bytes+=(length+1)*sizeof(wchar_t);paths.emplace_back(*p,length);
    }
    requestScopedAction(externalFilesTag,{current.identity,current.session},paths,
        tr(L"后台发送器未接受文件，请稍后重试。",L"The background sender did not accept the files. Try again."),8000);
    return 0;
}

static void enqueue(Payload item,HWND owner,SendMode mode,const PeerKeys& selection,const string& identity,const string& session,const ui::Devices& model,uint64_t epoch) {
    require(unlocked()&&epoch==desktopEpoch.load());
    auto job=recipientJob(std::move(item),owner,mode,selection,receiverProgress,{},{},identity,session,&model);
    if(!job)return;
    if(!unlocked()||epoch!=desktopEpoch.load()){job->failAll(tr(L"会话已锁定，未发送。",L"Session locked; not sent."));return;}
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
    require(icon.open(hwnd,LoadIconW(cls.hInstance,MAKEINTRESOURCEW(101)),trayMessage));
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
    Handle lease=worker([h=rebind.h,f=inbox.h,c=listener.changes.h,&drive]{
        maintainCoreSession(h,coreAttached,f,c,[&drive](bool publish){drive.request(publish);});
    });
    Handle texts,outgoing,files=worker([h=inbox.h]{collectFiles(h);});
    while (!stopped()) {
        // Each lane waits for work or its existing sender, never both.
        HANDLE events[11]={stopping,listener.changes,outgoing?outgoing.h:queue().ready(false),
            texts?texts.h:queue().ready(true),listener.ready()?listener.ready():listener.completion(),serviceEvents.signal,drive.signal};
        DWORD count=7,readIndex=MAXDWORD,driveIndex=MAXDWORD,clientIndex=MAXDWORD,deferredIndex=MAXDWORD;
        if(listener.ready()){clientIndex=count;events[count++]=listener.completion();}
        if(listener.client){deferredIndex=count;events[count++]=listener.client.h;}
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
        } else if(result==clientIndex||result==deferredIndex||(result==4&&!listener.ready())){
            listener.reap();if(result==deferredIndex)listener.dispatch(true,hwnd,putClipboard);
        } else if (result==1 || result==4 || (result==WAIT_TIMEOUT&&listener.timeout()==0)) {
            if(result==WAIT_TIMEOUT&&cachedBackend()==Backend::Unavailable)backendChanged(hwnd);
            listener.dispatch(result!=4,hwnd,putClipboard);
        } else if(result==6 || result==driveIndex || (result==WAIT_TIMEOUT&&drive.timeout()==0)){
            drive.dispatch(result==driveIndex);
        } else if (result==readIndex && reading) {
            auto action=readingAction;auto item=std::exchange(captured,{});
            auto selection=std::move(readingSelection);
            auto account=std::move(readingIdentity),session=std::move(readingSession);
            auto mode=readingMode;auto owner=readingOwner;auto model=std::move(readingModel);auto epoch=readingEpoch;
            reading.close();readingMode=SendMode::ChooseEachTime;
            if(action!=ReadAction::Enqueued&&item&&unlocked()&&epoch==desktopEpoch.load()){
                readingAction=ReadAction::Enqueued;
                try{reading=worker([item=std::move(*item),owner,mode,selection=std::move(selection),account=std::move(account),session=std::move(session),model=std::move(model),epoch]()mutable{
                    try{if(unlocked()&&epoch==desktopEpoch.load())enqueue(std::move(item),owner,mode,selection,account,session,model,epoch);}
                    catch(const Error& e){if(!stopped())notify(e.why);}catch(...){if(!stopped())notify(nullptr);}
                });}catch(...){if(!stopped())notify(nullptr);}
            }
        }
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
    }
    SetEvent(stop);cancelFileDialog();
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
