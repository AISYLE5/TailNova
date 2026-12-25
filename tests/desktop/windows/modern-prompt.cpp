// SPDX-License-Identifier: BSD-3-Clause
// Isolated private Win32 desktop; no physical input, clipboard or SCM writes.
#include "../../../desktop/windows/modern-prompt.hpp"
#include <cstdio>
namespace tn { void testModernPrompts(const wstring& captures); }

int wmain(int argc,wchar_t** argv){
    using namespace tn;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto prior=GetThreadDesktop(GetCurrentThreadId());
    auto name=L"TailNovaPromptFixture-"+std::to_wstring(GetCurrentProcessId());
    auto desk=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    if(!desk||!SetThreadDesktop(desk)){if(desk)CloseDesktop(desk);return 1;}
    int result=1;
    if(SUCCEEDED(OleInitialize(nullptr))){
        try{
            testModernPrompts(argc>1?argv[1]:L"");
            std::puts("PASS: native modern prompts, confirmation, command copy, route validation, light/dark private desktop");
            result=0;
        }catch(const Error& e){std::fwprintf(stderr,L"prompt fixture failed: %ls\n",e.why?e.why:L"invariant");}
        catch(...){std::puts("prompt fixture failed");}
        OleUninitialize();
    }
    SetThreadDesktop(prior);CloseDesktop(desk);return result;
}
