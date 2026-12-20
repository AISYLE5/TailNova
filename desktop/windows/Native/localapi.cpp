// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <charconv>

namespace tb {
namespace {
constexpr size_t headerLimit=8192, bodyLimit=32*1024*1024;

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

// HTTP/1.0 asks the daemon for a close-delimited response without chunking.
Network decodeLocalStatus(string response) {
    auto end=response.find("\r\n\r\n");
    require(end<=headerLimit && response.starts_with("HTTP/1.0 200 OK\r\n"));
    size_t size=response.size()-end-4;
    require(size && size<=bodyLimit);
    bool length=false;
    for (size_t pos=response.find("\r\n")+2;pos<end;) {
        auto next=response.find("\r\n",pos);
        auto colon=response.find(':',pos);
        require(colon>pos && colon<next);
        auto name=response.substr(pos,colon-pos);
        require(name.find_first_of(" \t\r\n\0",0,5)==string::npos);
        require(_stricmp(name.c_str(),"Transfer-Encoding")!=0);
        if (!_stricmp(name.c_str(),"Content-Length")) {
            require(!length);
            length=true;
            auto p=response.data()+colon+1, last=response.data()+next;
            while (p<last && (*p==' ' || *p=='\t')) ++p;
            size_t n=0;
            auto result=std::from_chars(p,last,n);
            require(result.ec==std::errc{} && result.ptr==last && n==size);
        }
        pos=next+2;
    }
    response.erase(0,end+4);
    return parseStatus(response);
}

Network localStatus(ULONGLONG until) {
    Handle pipe(CreateFileW(LR"(\\.\pipe\ProtectedPrefix\Administrators\Tailscale\tailscaled)",
        GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr));
    require(pipe);
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    char request[]="GET /localapi/v0/status HTTP/1.0\r\nHost: local-tailscaled.sock\r\nConnection: close\r\n\r\n";
    require(event && transfer(pipe,event,request,sizeof(request)-1,true,until)==sizeof(request)-1);
    string response;
    char buffer[16384];
    bool headers=false;
    while (auto count=transfer(pipe,event,buffer,sizeof buffer,false,until)) {
        require(response.size()+count<=bodyLimit+headerLimit+4);
        response.append(buffer,count);
        if (!headers) {
            headers=response.find("\r\n\r\n")!=string::npos;
            require(headers || response.size()<=headerLimit+3);
        }
    }
    return decodeLocalStatus(std::move(response));
}
}
