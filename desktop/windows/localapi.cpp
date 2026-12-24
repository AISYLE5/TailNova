// SPDX-License-Identifier: BSD-3-Clause
#include "../common/protocol.hpp"
#include "process.hpp"
#include "../common/progress.hpp"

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
struct CoreService {bool known=false,present=false,running=false,enabled=false,stable=false;};
CoreService queryCore(SC_HANDLE mgr,const wchar_t* name,const wchar_t* label,const wstring& path){
    SC_HANDLE svc=OpenServiceW(mgr,name,SERVICE_QUERY_STATUS|SERVICE_QUERY_CONFIG);
    if(!svc)return GetLastError()==ERROR_SERVICE_DOES_NOT_EXIST?CoreService{true,false,false,false,true}:CoreService{};
    Finally closeService{[&]{CloseServiceHandle(svc);}};
    DWORD size=0;
    QueryServiceConfigW(svc,nullptr,0,&size);
    if(!size||size>8192)return {};
    vector<BYTE> buf(size);
    auto cfg=reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
    if(!QueryServiceConfigW(svc,cfg,size,&size)||_wcsicmp(cfg->lpDisplayName,label)||
        (_wcsicmp(cfg->lpBinaryPathName,path.c_str())&&_wcsicmp(cfg->lpBinaryPathName,(L"\""+path+L"\"").c_str())))return {};
    SERVICE_STATUS status{};
    if(!QueryServiceStatus(svc,&status))return {};
    const bool running=status.dwCurrentState==SERVICE_RUNNING,stable=running||status.dwCurrentState==SERVICE_STOPPED;
    return {true,true,running,cfg->dwStartType!=SERVICE_DISABLED,stable};
}
}
Backend activeBackend() {
    SC_HANDLE mgr=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
    if(!mgr)return Backend::Unavailable;
    Finally closeManager{[&]{CloseServiceHandle(mgr);}};
    auto pf=known(FOLDERID_ProgramFilesX64);
    auto off=queryCore(mgr,L"Tailscale",L"Tailscale",pf+L"\\Tailscale\\tailscaled.exe");
    auto priv=queryCore(mgr,L"TailNovaCore",L"TailNova networking core",pf+L"\\TailNova\\core\\tailscaled.exe");
    if(!off.known||!priv.known||!off.stable||!priv.stable)return Backend::Unavailable;
    if(off.running&&off.enabled&&!priv.running&&!priv.enabled)return Backend::Official;
    if(priv.running&&priv.enabled&&!off.running&&!off.enabled)return Backend::Private;
    return Backend::Unavailable;
}
namespace {
Handle openLocal(bool official){
    const auto source=official?Backend::Official:Backend::Private;
    require(activeBackend()==source);
    const auto name=source==Backend::Official?LR"(\\.\pipe\ProtectedPrefix\Administrators\Tailscale\tailscaled)":LR"(\\.\pipe\ProtectedPrefix\Administrators\TailNova\tailscaled)";
    Handle pipe(CreateFileW(name,GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr));
    require(pipe);return pipe;
}
}
string localRequest(bool official,string_view request,Deadline until) {
    const auto source=official?Backend::Official:Backend::Private;
    auto pipe=openLocal(official);
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    string bytes(request);
    require(event && transfer(pipe,event,bytes.data(),DWORD(bytes.size()),true,until)==bytes.size());
    auto body=readLocalBody([&](char* buffer, DWORD size) {
        return transfer(pipe,event,buffer,size,false,until);
    });
    require(source==activeBackend());
    return body;
}
void watchOutgoing(bool official,WatchCancel cancel,const OutgoingConsumer& consume){
    auto pipe=openLocal(official);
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
void maintainCoreSession(HANDLE rebind,std::atomic_bool& attached){
    constexpr string_view watch="GET /localapi/v0/watch-ipn-bus?mask=18 HTTP/1.0\r\nHost: local-tailscaled.sock\r\nConnection: close\r\n\r\n";
    DWORD retry=500;
    HANDLE waits[]={stopping,rebind};
    while(!stopped()){
        ResetEvent(rebind);
        auto source=Backend::Unavailable;
        try{
            source=activeBackend();
            if(source!=Backend::Unavailable){
                auto pipe=openLocal(source==Backend::Official);
                Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));require(event);
                string request(watch);
                require(transfer(pipe,event,request.data(),DWORD(request.size()),true,nowMs()+2000,rebind)==request.size());
                char buf[16384];string header;
                const auto until=nowMs()+5000;
                while(header.find("\r\n\r\n")==string::npos){
                    auto n=transfer(pipe,event,buf,sizeof buf,false,until,rebind);
                    require(n);
                    header.append(buf,n);
                    auto end=header.find("\r\n\r\n");
                    require(end==string::npos?header.size()<=headerLimit+3:end<=headerLimit);
                }
                require(header.starts_with("HTTP/1.0 200 OK\r\n")||header.starts_with("HTTP/1.1 200 OK\r\n"));
                header.clear();attached=true;retry=500;
                // No payload storage, no account/profile mutation and no periodic
                // timeout. Service stop, a backend change or desktop exit closes it.
                while(transfer(pipe,event,buf,sizeof buf,false,0,rebind)){}
            }
        }catch(...){}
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
Network localStatus(ULONGLONG until) {
    const auto source=activeBackend();require(source!=Backend::Unavailable);
    auto net=parseStatus(localRequest(source==Backend::Official,statusRequest,until));
    net.official=source==Backend::Official;return net;
}
void runNetworkSet(bool official,const string&,const string& flag){
    const auto source=official?Backend::Official:Backend::Private;
    require(activeBackend()==source);
    auto exe=official?known(FOLDERID_ProgramFilesX64)+L"\\Tailscale\\tailscale.exe":cli();
    auto child=launch(exe,L"set "+wide(flag),true,true);
    child.input.close();
    HANDLE handles[]={child.process,stopping};
    auto waited=WaitForMultipleObjects(stopping?2:1,handles,FALSE,30000);
    DWORD code=1;
    require(waited==WAIT_OBJECT_0&&GetExitCodeProcess(child.process,&code)&&code==0,
        tr(L"Tailscale 未应用设置，请检查内核权限和设置冲突。",L"Tailscale did not apply the setting. Check service permissions and conflicting settings."));
    require(activeBackend()==source);
}
}
