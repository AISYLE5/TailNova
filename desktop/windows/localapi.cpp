// SPDX-License-Identifier: BSD-3-Clause
#include "../common/protocol.hpp"
#include "process.hpp"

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

Backend activeBackend() {
    SC_HANDLE mgr=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
    if (!mgr) return Backend::Unavailable;
    Finally closeManager{[&]{CloseServiceHandle(mgr);}};
    SC_HANDLE svc=OpenServiceW(mgr,L"Tailscale",SERVICE_QUERY_STATUS|SERVICE_QUERY_CONFIG);
    if (!svc) return GetLastError()==ERROR_SERVICE_DOES_NOT_EXIST?Backend::Private:Backend::Unavailable;
    Finally closeService{[&]{CloseServiceHandle(svc);}};
    DWORD size=0;
    QueryServiceConfigW(svc,nullptr,0,&size);
    if (!size || size>8192) return Backend::Unavailable;
    vector<BYTE> buf(size);
    auto cfg=reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
    if (!QueryServiceConfigW(svc,cfg,size,&size)) return Backend::Unavailable;
    auto path=known(FOLDERID_ProgramFilesX64)+L"\\Tailscale\\tailscaled.exe";
    if (_wcsicmp(cfg->lpDisplayName,L"Tailscale") ||
        (_wcsicmp(cfg->lpBinaryPathName,path.c_str()) && _wcsicmp(cfg->lpBinaryPathName,(L"\""+path+L"\"").c_str()))) return Backend::Unavailable;
    SERVICE_STATUS status{};
    if (!QueryServiceStatus(svc,&status)) return Backend::Unavailable;
    if (status.dwCurrentState==SERVICE_RUNNING) return Backend::Official;
    return status.dwCurrentState==SERVICE_STOPPED?Backend::Private:Backend::Unavailable;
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
