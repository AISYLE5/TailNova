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

Network localStatus(ULONGLONG until) {
    Handle pipe(CreateFileW(LR"(\\.\pipe\ProtectedPrefix\Administrators\Tailscale\tailscaled)",
        GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr));
    require(pipe);
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    auto request = std::to_array(statusRequest);
    require(event && transfer(pipe,event,request.data(),DWORD(request.size()-1),true,until)==request.size()-1);
    return readLocalStatus([&](char* buffer, DWORD size) {
        return transfer(pipe,event,buffer,size,false,until);
    });
}
}
