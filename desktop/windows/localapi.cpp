// SPDX-License-Identifier: BSD-3-Clause
#include "../common/protocol.hpp"
#include "process.hpp"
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
bool coreRunning(SC_HANDLE mgr,const wstring& path){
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
    SERVICE_STATUS status{};
    if(!QueryServiceStatus(svc,&status))return {};
    return status.dwCurrentState==SERVICE_RUNNING;
}
}
Backend activeBackend() {
    SC_HANDLE mgr=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
    if(!mgr)return Backend::Unavailable;
    Finally closeManager{[&]{CloseServiceHandle(mgr);}};
    auto pf=known(FOLDERID_ProgramFilesX64);
    if(coreRunning(mgr,pf+L"\\TailNova\\core\\tailscaled.exe"))return Backend::Private;
    return Backend::Unavailable;
}
bool officialServiceConflict(){
    SC_HANDLE mgr=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
    if(!mgr)return false;
    Finally closeManager{[&]{CloseServiceHandle(mgr);}};
    SC_HANDLE svc=OpenServiceW(mgr,L"Tailscale",SERVICE_QUERY_STATUS|SERVICE_QUERY_CONFIG);
    if(!svc)return false;
    Finally closeService{[&]{CloseServiceHandle(svc);}};
    SERVICE_STATUS status{};
    if(QueryServiceStatus(svc,&status)&&status.dwCurrentState!=SERVICE_STOPPED)return true;
    DWORD size=0;QueryServiceConfigW(svc,nullptr,0,&size);
    if(!size||size>8192)return false;
    vector<BYTE> buf(size);
    auto cfg=reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
    return QueryServiceConfigW(svc,cfg,size,&size)&&cfg->dwStartType==SERVICE_AUTO_START;
}
namespace {
Handle openLocal(bool verified=false){
    if(!verified)require(activeBackend()==Backend::Private);
    const auto name=LR"(\\.\pipe\ProtectedPrefix\Administrators\TailNova\tailscaled)";
    Handle pipe(CreateFileW(name,GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr));
    require(pipe);return pipe;
}
}
namespace {
void exchangeLocal(string_view request,Deadline until,WatchCancel cancel,
                   unsigned expected,const LocalProducer& produce,const LocalSink& consume,
                   std::optional<uint64_t> length,bool verified){
    auto pipe=openLocal(verified);
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));require(event);
    auto write=[&](string_view data){
        while(!data.empty()){
            auto n=transfer(pipe,event,const_cast<char*>(data.data()),
                DWORD(std::min<size_t>(data.size(),65536)),true,until,cancel);
            require(n>0);data.remove_prefix(n);
        }
    };
    write(request);if(produce)produce(write);
    readLocalResponse([&](char* data,size_t n){return transfer(pipe,event,data,DWORD(n),false,until,cancel);},
                      expected,consume,length);
    require(activeBackend()==Backend::Private);
}
string requestLocal(string_view request,Deadline until,unsigned expected,bool verified){
    string body;exchangeLocal(request,until,noLocalCancel,expected,{},
        [&](string_view part){body.append(part);},{},verified);return body;
}
}
void localExchange(string_view request,Deadline until,WatchCancel cancel,
                   unsigned expected,const LocalProducer& produce,const LocalSink& consume,
                   std::optional<uint64_t> length){
    exchangeLocal(request,until,cancel,expected,produce,consume,length,false);
}
string localRequest(string_view request,Deadline until,unsigned expected){
    return requestLocal(request,until,expected,false);
}
string localRequest(string_view request,Deadline until){
    return localRequest(request,until,200);
}
void watchOutgoing(WatchCancel cancel,const OutgoingConsumer& consume){
    auto pipe=openLocal();
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));require(event);
    string request(outgoingWatchRequest);
    require(transfer(pipe,event,request.data(),DWORD(request.size()),true,nowMs()+2000,cancel)==request.size());
    auto until=nowMs()+3600000;
    readOutgoingWatch([&](char* data,DWORD size){return transfer(pipe,event,data,size,false,until,cancel);},consume);
}
// Windows IPN keeps the foreground user's profile only while at least one
// LocalAPI request is active. Status and transfer requests alone would repeatedly
// disconnect the profile between requests. Hold an ordinary, read-only IPN
// watch in the existing tray process, just like the upstream interactive client.
void maintainCoreSession(HANDLE rebind,std::atomic_bool& attached,HANDLE fileChanged,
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
                auto pipe=openLocal(true);
                Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));require(event);
                string request(watch);
                require(transfer(pipe,event,request.data(),DWORD(request.size()),true,nowMs()+2000,rebind)==request.size());
                bool ready=false,running=false,sharing=false;
                const auto until=nowMs()+5000;
                // Keep the profile lease minimal; only relevant account/state
                // notifications wake the native receiver. No peer/progress polling.
                readLocalNotifications([&](char* data,DWORD size){
                    return transfer(pipe,event,data,size,false,ready?0:until,rebind);
                },[&](string_view json){
                    if(!ready){ready=true;attached=true;retry=500;}
                    auto change=receiverNotification(json);
                    if(fileChanged&&change.session)SetEvent(fileChanged);
                    if(change.running||change.publishing){
                        if(change.running)running=*change.running;
                        if(change.publishing)sharing=*change.publishing;
                        publishing(running&&sharing);
                    }
                });
            }
        }catch(...){}
        publishing(false);
        attached=false;
        if(stopped())break;
        auto delay=source==Backend::Unavailable?INFINITE:retry;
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
        auto pipe=openLocal(true);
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
            }else if(statusNotification(json))notify(StatusEvent::Changed,shareNotification(json));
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
Network localStatus(ULONGLONG until) {
    const auto source=activeBackend();require(source!=Backend::Unavailable);
    return parseStatus(requestLocal(statusRequest,until,200,true));
}
void runNetworkSet(const string&,const string& flag){
    require(activeBackend()==Backend::Private);
    auto exe=cli();
    auto child=launch(exe,L"set "+wide(flag),true,true);
    child.input.close();
    HANDLE handles[]={child.process,stopping};
    auto waited=WaitForMultipleObjects(stopping?2:1,handles,FALSE,30000);
    DWORD code=1;
    require(waited==WAIT_OBJECT_0&&GetExitCodeProcess(child.process,&code)&&code==0,
        tr(L"Tailscale 未应用设置，请检查内核权限和设置冲突。",L"Tailscale did not apply the setting. Check service permissions and conflicting settings."));
    require(activeBackend()==Backend::Private);
}
}
