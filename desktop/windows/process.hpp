// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <optional>

namespace tn {
struct ChildProcess {
    Handle input,output,process;
};

// Only pass the three standard streams to the specified executable.
inline ChildProcess launch(const wstring& exe,wstring args,bool discard) {
    auto command=L"\""+exe+L"\" "+args;
    require(command.size()<32767 && !stopped());
    struct Pipe {
        Handle read,write;
        Pipe(bool childReads) {
            SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
            require(CreatePipe(&read.h,&write.h,&sa,0) &&
                SetHandleInformation(childReads?write.h:read.h,HANDLE_FLAG_INHERIT,0));
        }
    };
    Pipe in(true);
    std::optional<Pipe> out;
    if (!discard) out.emplace(false);
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle sink;
    if (discard) {
        sink=Handle(CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr));
        require(sink);
    }
    HANDLE output=discard?sink.h:out->write.h;
    STARTUPINFOEXW si{};
    si.StartupInfo.cb=sizeof(si);
    si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput=in.read;
    si.StartupInfo.hStdOutput=output;
    si.StartupInfo.hStdError=output;
    // Never inherit another concurrent transfer's pipe or the receiver stop event.
    SIZE_T size=0;
    InitializeProcThreadAttributeList(nullptr,1,0,&size);
    vector<BYTE> storage(size);
    si.lpAttributeList=(LPPROC_THREAD_ATTRIBUTE_LIST)storage.data();
    require(InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&size));
    Finally release{[&]{DeleteProcThreadAttributeList(si.lpAttributeList);}};
    HANDLE handles[]={in.read,output};
    require(UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        handles,sizeof handles,nullptr,nullptr));
    PROCESS_INFORMATION pi{};
    require(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,TRUE,
        EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW,nullptr,nullptr,&si.StartupInfo,&pi));
    Handle thread(pi.hThread);
    return {std::move(in.write),discard?Handle{}:std::move(out->read),Handle(pi.hProcess)};
}
}
