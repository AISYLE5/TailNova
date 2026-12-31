// SPDX-License-Identifier: BSD-3-Clause
#include "../common/protocol.hpp"
#include "process.hpp"
#include "send-request.hpp"
#include "core-identity.hpp"
#include <tlhelp32.h>
#include "../common/progress.hpp"
#include "../common/local_http.hpp"
#include "../common/status-events.hpp"

namespace tn {
namespace {
// A stopped receiver must not leave pending I/O referencing stack memory.
DWORD transfer(HANDLE pipe,HANDLE event,char* data,DWORD size,bool write,ULONGLONG until,HANDLE cancel=nullptr) {
    auto now=GetTickCount64();
    require(!stopped() && (!until||now<until) && (!cancel||WaitForSingleObject(cancel,0)==WAIT_TIMEOUT));
    OVERLAPPED op{};
    op.hEvent=event;
    DWORD count=0;
    if (write ? WriteFile(pipe,data,size,&count,&op) : ReadFile(pipe,data,size,&count,&op))
        return count;
    auto error=GetLastError();
    if (error==ERROR_IO_PENDING) {
        HANDLE wait[3]={event};DWORD countWait=1;
        if(stopping)wait[countWait++]=stopping;
        if(cancel)wait[countWait++]=cancel;
        if (WaitForMultipleObjects(countWait,wait,FALSE,until?DWORD(std::min<ULONGLONG>(until-now,MAXDWORD-1)):INFINITE)!=WAIT_OBJECT_0) {
            CancelIoEx(pipe,&op);
            GetOverlappedResult(pipe,&op,&count,TRUE);
            throw Error{};
        }
        if (GetOverlappedResult(pipe,&op,&count,FALSE)) return count;
        error=GetLastError();
    }
    require(!write && error==ERROR_BROKEN_PIPE);
    return 0;
}
}

namespace {
std::mutex coreIdentityMutex;
CoreIdentity coreIdentity;
DWORD coreRunning(SC_HANDLE mgr,const wstring& path){
    SC_HANDLE svc=OpenServiceW(mgr,L"TailNovaCore",SERVICE_QUERY_STATUS|SERVICE_QUERY_CONFIG);
    if(!svc)return false;
    Finally closeService{[&]{CloseServiceHandle(svc);}};
    DWORD size=0;
    QueryServiceConfigW(svc,nullptr,0,&size);
    if(!size||size>8192)return {};
    vector<BYTE> buf(size);
    auto cfg=reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
    if(!QueryServiceConfigW(svc,cfg,size,&size)||_wcsicmp(cfg->lpDisplayName,L"TailNova networking core")||
        (_wcsicmp(cfg->lpBinaryPathName,path.c_str())&&_wcsicmp(cfg->lpBinaryPathName,(L"\""+path+L"\"").c_str())))return {};
    SERVICE_STATUS_PROCESS status{};DWORD written=0;
    if(!QueryServiceStatusEx(svc,SC_STATUS_PROCESS_INFO,reinterpret_cast<BYTE*>(&status),sizeof status,&written))return 0;
    return status.dwCurrentState==SERVICE_RUNNING?status.dwProcessId:0;
}
DWORD privateServicePid(){
    SC_HANDLE mgr=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
    if(!mgr)return 0;
    Finally closeManager{[&]{CloseServiceHandle(mgr);}};
    auto pf=known(FOLDERID_ProgramFilesX64);
    return coreRunning(mgr,pf+L"\\TailNova\\core\\tailscaled.exe");
}
bool privatePipeServer(DWORD service,DWORD server){
    if(!service||!server)return false;
    if(service==server)return true;
    // Ordinary users cannot open the SYSTEM process for query access.
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
    if(!snapshot)return false;
    PROCESSENTRY32W e{sizeof e};
    for(BOOL ok=Process32FirstW(snapshot,&e);ok;ok=Process32NextW(snapshot,&e))
        if(e.th32ProcessID==server)
            return privateCoreChild(service,server,e.th32ProcessID,e.th32ParentProcessID,e.szExeFile);
    return false;
}
}
void invalidateBackendIdentity(){
    std::lock_guard lock(coreIdentityMutex);coreIdentity.invalidate();
}
Backend cachedBackend(){
    std::lock_guard lock(coreIdentityMutex);
    return coreIdentity.service?Backend::Private:Backend::Unavailable;
}
Backend activeBackend() {
    for(unsigned attempt=0;attempt<3;++attempt){
        uint64_t epoch;
        {std::lock_guard lock(coreIdentityMutex);epoch=coreIdentity.epoch;}
        auto pid=privateServicePid();
        std::lock_guard lock(coreIdentityMutex);
        // A competing first observation may advance the generation even
        // though SCM did not change. Re-query, never accept an old epoch.
        if(epoch!=coreIdentity.epoch)continue;
        return coreIdentity.observe(epoch,pid)?Backend::Private:Backend::Unavailable;
    }
    return Backend::Unavailable;
}
bool officialServiceConflict(){
    SC_HANDLE mgr=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
    if(!mgr)return false;
    Finally closeManager{[&]{CloseServiceHandle(mgr);}};
    SC_HANDLE svc=OpenServiceW(mgr,L"Tailscale",SERVICE_QUERY_STATUS);
    if(!svc)return false;
    Finally closeService{[&]{CloseServiceHandle(svc);}};
    SERVICE_STATUS status{};
    return QueryServiceStatus(svc,&status)&&officialServiceActive(status.dwCurrentState);
}
namespace {
Handle openLocal(Deadline until,HANDLE cancel){
    const auto name=LR"(\\.\pipe\ProtectedPrefix\Administrators\TailNova\tailscaled)";
    auto unavailable=tr(L"无法连接 TailNova 核心服务。",L"Cannot connect to the TailNova core service.");
    Handle pipe;
    for(;;){
        auto now=nowMs();
        require(!stopped()&&now<until&&(!cancel||WaitForSingleObject(cancel,0)==WAIT_TIMEOUT),unavailable);
        pipe=Handle(CreateFileW(name,GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr));
        if(pipe)break;
        // go-winio briefly has no listening instance between accepted clients.
        // Like the upstream client, retry only a busy pipe, before writing any request.
        require(GetLastError()==ERROR_PIPE_BUSY,unavailable);
        Sleep(DWORD(std::min<Deadline>(10,until-now)));
    }
    // The protected endpoint belongs to the SCM-verified private core, whose
    // LocalAPI listener normally runs in its supervised tailscaled child.
    auto unverified=tr(L"无法验证 TailNova 核心服务身份。",L"Cannot verify the TailNova core service identity.");
    ULONG pid=0;require(GetNamedPipeServerProcessId(pipe,&pid)&&pid!=0,unverified);
    for(unsigned attempt=0;attempt<3;++attempt){
        uint64_t epoch;
        {
            std::lock_guard lock(coreIdentityMutex);
            if(coreIdentity.matches(pid))return pipe;
            epoch=coreIdentity.epoch;
        }
        auto service=privateServicePid();
        require(privatePipeServer(service,pid)&&privateServicePid()==service,unverified);
        std::lock_guard lock(coreIdentityMutex);
        if(epoch!=coreIdentity.epoch)continue;
        require(coreIdentity.observe(epoch,service,pid),unverified);
        return pipe;
    }
    throw Error{unverified};
}
}
void localExchange(string_view request,Deadline until,WatchCancel cancel,
                   unsigned expected,const LocalProducer& produce,const LocalSink& consume,
                   std::optional<uint64_t> length){
    ExchangeDeadline clock{until,bool(produce)||length.has_value()};
    auto pipe=openLocal(clock.next(nowMs(),true),cancel);
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));require(event);
    auto write=[&](string_view data){
        while(!data.empty()){
            auto n=transfer(pipe,event,const_cast<char*>(data.data()),
                DWORD(std::min<size_t>(data.size(),65536)),true,clock.next(nowMs()),cancel);
            require(n>0);data.remove_prefix(n);
        }
    };
    write(request);if(produce)produce(write);
    readLocalResponse([&](char* data,size_t n){return transfer(pipe,event,data,DWORD(n),false,clock.next(nowMs()),cancel);},
                      expected,consume,length);
}
void watchOutgoing(WatchCancel cancel,const OutgoingConsumer& consume){
    auto pipe=openLocal(nowMs()+2000,cancel);
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));require(event);
    string request(outgoingWatchRequest);
    require(transfer(pipe,event,request.data(),DWORD(request.size()),true,nowMs()+2000,cancel)==request.size());
    readOutgoingWatch([&](char* data,DWORD size){return transfer(pipe,event,data,size,false,0,cancel);},consume);
}
// Windows IPN keeps the foreground user's profile only while at least one
// LocalAPI request is active. Status and transfer requests alone would repeatedly
// disconnect the profile between requests. Hold an ordinary, read-only IPN
// watch in the existing tray process, just like the upstream interactive client.
namespace {
std::mutex receiverScopeMutex;
SendScope activeReceiverScope;
ReceiverScopeState refreshReceiverScope(bool available){
    {
        std::lock_guard guard(receiverScopeMutex);activeReceiverScope={};
    }
    if(!available)return {};
    try{
        auto n=identityStatus();
        auto scope=accountScope(n);
        ReceiverScopeState state{n.protocol==tailnovaProtocol,validScope(scope)};
        if(state.account){
            std::lock_guard guard(receiverScopeMutex);activeReceiverScope=std::move(scope);
        }
        return state;
    }catch(...){return {};}
}
}
std::pair<string,string> receiverScope(){std::lock_guard guard(receiverScopeMutex);return activeReceiverScope;}
void maintainCoreSession(HANDLE rebind,std::atomic_bool& attached,HANDLE fileChanged,HANDLE listenerChanged,
                         const std::function<void(bool)>& publishing){
    constexpr string_view watch="GET /localapi/v0/watch-ipn-bus?mask=50 HTTP/1.0\r\nHost: local-tailscaled.sock\r\nConnection: close\r\n\r\n";
    DWORD retry=500;
    HANDLE waits[]={stopping,rebind};
    while(!stopped()){
        ResetEvent(rebind);
        auto source=Backend::Unavailable;
        try{
            source=activeBackend();
            if(source!=Backend::Unavailable){
                auto pipe=openLocal(nowMs()+2000,rebind);
                Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));require(event);
                string request(watch);
                require(transfer(pipe,event,request.data(),DWORD(request.size()),true,nowMs()+2000,rebind)==request.size());
                bool ready=false,running=false,sharing=false;
                ReceiverScopeState scope;
                const auto until=nowMs()+5000;
                // Keep the profile lease minimal; only relevant account/state
                // notifications wake the native receiver. No peer/progress polling.
                readLocalNotifications([&](char* data,DWORD size){
                    return transfer(pipe,event,data,size,false,ready?0:until,rebind);
                },[&](string_view json){
                    bool first=!ready;
                    if(first){ready=true;attached=true;retry=500;}
                    auto change=receiverNotification(json);
                    const bool sessionChanged=first||change.session;
                    const bool refreshed=scope.refresh(first,change);
                    const bool hadAccount=scope.account;
                    if(refreshed){
                        scope=refreshReceiverScope(true);
                        SetEvent(listenerChanged);
                    }
                    if(fileChanged&&(sessionChanged||(!hadAccount&&scope.account)))SetEvent(fileChanged);
                    if(refreshed||change.running||change.publishing){
                        if(change.running)running=*change.running;
                        if(change.publishing)sharing=*change.publishing;
                        publishing(scope.compatible&&running&&sharing);
                    }
                });
            }
        }catch(...){}
        refreshReceiverScope(false);
        publishing(false);
        if(attached.exchange(false))SetEvent(listenerChanged);
        if(stopped())break;
        auto delay=source==Backend::Unavailable&&cachedBackend()==Backend::Unavailable?INFINITE:retry;
        auto result=WaitForMultipleObjects(2,waits,FALSE,delay);
        if(result==WAIT_OBJECT_0||result==WAIT_FAILED)break;
        if(result==WAIT_OBJECT_0+1)retry=500;
        else retry=std::min<DWORD>(retry*2,5000);
    }
    attached=false;
}
void watchStatusEvents(HANDLE cancel,const std::function<void(StatusEvent,bool)>& notify){
    DWORD retry=1000;
    auto cancelled=[&]{return stopped()||WaitForSingleObject(cancel,0)!=WAIT_TIMEOUT;};
    auto run=[&](bool& connected){
        auto pipe=openLocal(nowMs()+2000,cancel);
        Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));require(event);
        string request(statusWatchRequest);
        require(transfer(pipe,event,request.data(),DWORD(request.size()),true,nowMs()+2000,cancel)==request.size());
        auto until=nowMs()+5000;
        readLocalNotifications([&](char* data,DWORD size){
            return transfer(pipe,event,data,size,false,connected?0:until,cancel);
        },[&](string_view json){
            if(!connected){
                connected=true;retry=1000;
                notify(StatusEvent::Current,true);
            }else {
                auto notice=receiverNotification(json);
                if(notice.status)notify(notice.session?StatusEvent::Session:StatusEvent::Changed,notice.shares);
            }
        });
    };
    while(!cancelled()){
        bool connected=false;
        auto source=Backend::Unavailable;
        try{
            source=activeBackend();
            if(source!=Backend::Unavailable){
                run(connected);
            }
        }catch(...){}
        if(cancelled())break;
        notify(StatusEvent::Disconnected,true);
        DWORD delay=source==Backend::Unavailable?30000:retry;
        if(WaitForSingleObject(cancel,delay)!=WAIT_TIMEOUT)break;
        retry=std::min<DWORD>(retry*2,30000);
    }
}
#include "../common/local-status.inc"
void runBoundLogout(const string& account,const string& session){
    require(validPeerKey(account)&&validSession(session));
    auto body="{\"account\":\""+account+"\",\"session\":\""+session+"\"}";
    auto request=localHttpRequest("POST","/localapi/v0/tailnova-logout",body);
    (void)localRequest(request,nowMs()+10000);
}
void runBoundPreference(const string& account,const string& session,const string& key,const string& value){
    (void)localRequest(localHttpRequest("POST","/localapi/v0/tailnova-prefs",preferenceBody(account,session,key,value)),nowMs()+10000);
}
void runNetworkSet(const string&,const string& flag){
    require(activeBackend()==Backend::Private);
    auto exe=cli();
    auto quote=[](wstring text){wstring out=L"\"";size_t slash=0;
        for(auto ch:text){if(ch==L'\\'){++slash;continue;}out.append(slash*(ch==L'"'?2:1),L'\\');slash=0;if(ch==L'"')out+=L'\\';out+=ch;}
        out.append(2*slash,L'\\');return out+L"\"";};
    auto child=launch(exe,L"set "+quote(wide(flag)),true,true);
    child.input.close();
    HANDLE handles[]={child.process,stopping};
    auto waited=WaitForMultipleObjects(stopping?2:1,handles,FALSE,30000);
    DWORD code=1;
    require(waited==WAIT_OBJECT_0&&GetExitCodeProcess(child.process,&code)&&code==0,
        tr(L"Tailscale 未应用设置，请检查内核权限和设置冲突。",L"Tailscale did not apply the setting. Check service permissions and conflicting settings."));
    require(activeBackend()==Backend::Private);
}
}
