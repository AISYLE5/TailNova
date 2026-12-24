// SPDX-License-Identifier: BSD-3-Clause
#include "../common/files.hpp"
#include "process.hpp"
#include "transport.hpp"
#include <bcrypt.h>
#include <tlhelp32.h>
namespace tn {
namespace {
// Let the official interactive client collect its own inbox. If only its
// service is running, do a single authorized get into the same Downloads
// folder; never run a second long-lived collector against the shared daemon.
bool officialTrayInSession() {
    DWORD session=0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(),&session)) return true;
    Handle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
    PROCESSENTRY32W item{};item.dwSize=sizeof item;
    if (!snap || !Process32FirstW(snap,&item)) return true;
    do {
        DWORD other=0;
        if (!_wcsicmp(item.szExeFile,L"tailscale-ipn.exe") &&
            ProcessIdToSessionId(item.th32ProcessID,&other) && other==session) return true;
    } while (Process32NextW(snap,&item));
    return false;
}
wstring commandLine(const PathList& args) {
    wstring command;
    for (const auto& arg : args) {
        if (!command.empty()) command += L' ';
        command += L"\"" + arg + L"\"";
    }
    return command;
}
void call(wstring args,DWORD timeout,TransferInput input={},bool discard=false) {
    if(input.progress)input.progress->checkCancelled();
    auto path=input.official?known(FOLDERID_ProgramFilesX64)+L"\\Tailscale\\tailscale.exe":cli();
    auto [inputPipe,outputPipe,process,job]=launch(path,std::move(args),discard,true);
    TransferOutput output;
    Handle reader,writer;
    Finally join{[&] {
        job.close(); // end the wrapper and private CLI before draining inherited pipes
        if (writer){
            if(input.progress&&input.progress->cancelRequested())CancelSynchronousIo(writer);
            WaitForSingleObject(writer,INFINITE);
        }
        if (reader) WaitForSingleObject(reader,INFINITE);
    }};
    if (!discard) reader=worker([&] {
        char buffer[8192];
        DWORD n;
        while (ReadFile(outputPipe,buffer,sizeof buffer,&n,nullptr) && n)
            output.consume({buffer,n});
    });
    if (input) {
        writer=worker([&] {
            try {
                input.writeTo(inputPipe);
            } catch (...) {
                // Never signal successful EOF after a partial stream.
                TerminateProcess(process,1);
                throw;
            }
            inputPipe.close();
        });
    } else inputPipe.close();
    HANDLE wait[]={process,nullptr,nullptr};
    DWORD count=1;
    if(input.progress)wait[count++]=input.progress->cancelEvent();
    if(stopping)wait[count++]=stopping;
    require(WaitForMultipleObjects(count,wait,FALSE,timeout)==WAIT_OBJECT_0);
    DWORD code=1;
    require(GetExitCodeProcess(process,&code) && code==0);
    for (HANDLE h:{writer.h,reader.h})
        if (h) require(WaitForSingleObject(h,INFINITE)==WAIT_OBJECT_0 && GetExitCodeThread(h,&code) && !code);
    require(!output.failed);
}
}
// File collection always runs in the background. It shares the receiver's
// stop event and the same restricted process handles as sends.
void collectFiles() {
    for (;;) {
        try {
            auto source=activeBackend();
            if (source==Backend::Official && !officialTrayInSession()) {
                auto dir=known(FOLDERID_Downloads);
                TransferInput official{};official.official=true;
                call(commandLine({L"file",L"get",L"--conflict=rename",dir}),transferTimeoutMs,official,true);
            }
            if (source!=Backend::Private) {
                if (WaitForSingleObject(stopping,collectorRetryMs)==WAIT_OBJECT_0) break;
                continue;
            }
            auto dir=wide(receiveDir());
            int result=SHCreateDirectoryExW(nullptr,dir.c_str(),nullptr);
            require(result==ERROR_SUCCESS || result==ERROR_ALREADY_EXISTS);
            call(commandLine(collectCommand(dir)),INFINITE,{},true);
        } catch (const Error&) {}
        if (stopped() || WaitForSingleObject(stopping,collectorRetryMs)==WAIT_OBJECT_0) break;
    }
}

void randomBytes(unsigned char (&bytes)[16]) {
    require(!BCryptGenRandom(nullptr, bytes, sizeof bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}

void runFileCp(const PathList& args, TransferInput input) {
    call(commandLine(args), transferTimeoutMs, input);
}
} // namespace tn
