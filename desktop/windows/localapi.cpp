// SPDX-License-Identifier: BSD-3-Clause
#include "../common/protocol.hpp"
#include <array>

namespace tn {
namespace {
// A stopped receiver must not leave pending I/O referencing stack memory.
DWORD transfer(HANDLE pipe,HANDLE event,char* data,DWORD size,bool write,ULONGLONG until) {
    auto now=GetTickCount64();
    require(!stopped() && now<until);
    OVERLAPPED op{};
    op.hEvent=event;
    DWORD count=0;
    if (write ? WriteFile(pipe,data,size,&count,&op) : ReadFile(pipe,data,size,&count,&op))
        return count;
    auto error=GetLastError();
    if (error==ERROR_IO_PENDING) {
        HANDLE wait[]={event,stopping};
        if (WaitForMultipleObjects(stopping?2:1,wait,FALSE,DWORD(until-now))!=WAIT_OBJECT_0) {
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
Network localStatus(ULONGLONG until) {
    const auto source=activeBackend();
    require(source!=Backend::Unavailable);
    const auto name=source==Backend::Official?LR"(\\.\pipe\ProtectedPrefix\Administrators\Tailscale\tailscaled)":LR"(\\.\pipe\ProtectedPrefix\Administrators\TailNova\tailscaled)";
    Handle pipe(CreateFileW(name,GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr));
    require(pipe);
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    auto request = std::to_array(statusRequest);
    require(event && transfer(pipe,event,request.data(),DWORD(request.size()-1),true,until)==request.size()-1);
    auto net=readLocalStatus([&](char* buffer, DWORD size) {
        return transfer(pipe,event,buffer,size,false,until);
    });
    require(source==activeBackend());
    net.official=source==Backend::Official;
    return net;
}
}
