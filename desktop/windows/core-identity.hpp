// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"

namespace tn {
// The SCM service supervises an instance of its own executable. Only the
// actual connected pipe server may be matched to that direct child.
inline bool privateCoreChild(DWORD service,DWORD server,DWORD process,DWORD parent,const wchar_t* image){
    return service&&server&&server==process&&parent==service&&!_wcsicmp(image,L"tailscaled.exe");
}

// Access under the LocalAPI identity mutex. SCM notifications invalidate the
// generation; an older, in-flight lookup cannot restore a stale binding.
struct CoreIdentity {
    uint64_t epoch=0;
    DWORD service=0,server=0;
    void invalidate(){++epoch;service=server=0;}
    bool matches(DWORD pid) const{return service&&pid&&server==pid;}
    bool observe(uint64_t expected,DWORD parent,DWORD pipe=0){
        if(expected!=epoch)return false;
        if(service!=parent){++epoch;service=parent;server=0;}
        if(pipe&&service)server=pipe;
        return service!=0;
    }
};
}
