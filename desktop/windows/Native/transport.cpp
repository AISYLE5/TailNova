// SPDX-License-Identifier: BSD-3-Clause
#include "archive.hpp"
#include "process.hpp"
#include <bcrypt.h>
#include <shlwapi.h>
namespace tb {
namespace {
wstring imageName() {
    unsigned char random[16];
    require(!BCryptGenRandom(nullptr,random,sizeof random,BCRYPT_USE_SYSTEM_PREFERRED_RNG));
    wstring result=L"Clipboard-";
    for (auto c:random) {
        constexpr auto hex=L"0123456789abcdef";
        result+=hex[c>>4]; result+=hex[c&15];
    }
    return result+L".png";
}
struct Input {
    const string* data=nullptr;
    Folder* folder=nullptr;
};
string call(wstring args,DWORD timeout,Input input={},bool query=false,bool discard=false) {
    auto [inputPipe,outputPipe,process]=launch(cli(),std::move(args),query);
    string output;
    bool overflow=false;
    Handle reader,writer;
    Finally join{[&] {
        if (WaitForSingleObject(process,0)==WAIT_TIMEOUT) TerminateProcess(process,1);
        if (writer) WaitForSingleObject(writer,INFINITE);
        if (reader) WaitForSingleObject(reader,INFINITE);
    }};
    reader=worker([&] {
        char buffer[8192];
        DWORD n;
        while (ReadFile(outputPipe,buffer,sizeof buffer,&n,nullptr) && n) {
            if (discard) continue;
            if (output.size()+n>32*1024*1024) overflow=true;
            else output.append(buffer,n);
        }
    });
    if (input.data || input.folder) {
        writer=worker([&] {
            try {
                if (input.folder) input.folder->write(inputPipe);
                else writeAll(inputPipe,input.data->data(),input.data->size());
            } catch (...) {
                // Never signal successful EOF after a partial stream.
                TerminateProcess(process,1);
                throw;
            }
            inputPipe.close();
        });
    } else inputPipe.close();
    HANDLE wait[]={process,stopping};
    require(WaitForMultipleObjects(stopping?2:1,wait,FALSE,timeout)==WAIT_OBJECT_0);
    DWORD code=1;
    require(GetExitCodeProcess(process,&code) && code==0);
    for (HANDLE h:{writer.h,reader.h})
        if (h) require(WaitForSingleObject(h,INFINITE)==WAIT_OBJECT_0 && GetExitCodeThread(h,&code) && !code);
    require(!overflow && (query || !StrStrIA(output.c_str(),"failed")));
    return output;
}
}
// Only opt-in file collection uses a blocking CLI wait. It shares the
// receiver's stop event and the same restricted process handles as sends.
void collectFiles(bool watch) {
    do {
        try {
            auto dir=known(FOLDERID_LocalAppData)+L"\\TailBridge\\Received";
            int result=SHCreateDirectoryExW(nullptr,dir.c_str(),nullptr);
            require(result==ERROR_SUCCESS || result==ERROR_ALREADY_EXISTS);
            wstring args=L"file get --conflict=rename ";
            if (watch) args+=L"--loop ";
            call(args+L"\""+dir+L"\"",INFINITE,{},true,true);
        } catch (const Error&) {
            if (!watch) throw;
        }
    } while (watch && WaitForSingleObject(stopping,10000)==WAIT_TIMEOUT);
}

Network status(ULONGLONG until) {
    auto now=GetTickCount64();
    if (!until) until=now+30000;
    require(now<until && !stopped());
    try { return localStatus(std::min<ULONGLONG>(now+2000,until)); }
    catch (const Error&) {
        // Only the read-only status query may fall back to the official CLI.
        now=GetTickCount64();
        require(now<until && !stopped());
        return parseStatus(call(L"status --json",DWORD(until-now),{},true));
    }
}
bool sendFiles(const Payload& item,const string& key) {
    struct Batch { wstring args; std::unique_ptr<Folder> folder; };
    vector<Batch> batches;
    for (auto& raw:item.paths) {
        auto path=absolute(raw);
        if (attributes(path)&FILE_ATTRIBUTE_DIRECTORY) {
            auto folder=std::make_unique<Folder>(path);
            batches.push_back({L"--name \""+folder->name+L"\" -",std::move(folder)});
        } else {
            require(path.size()<29996);
            if (batches.empty() || batches.back().folder || batches.back().args.size()+path.size()+3>30000)
                batches.emplace_back();
            batches.back().args+=L" \""+path+L"\"";
        }
    }
    if (!item.png.empty())
        batches.push_back({L"--name "+imageName()+L" -",nullptr});
    require(!batches.empty());
    for (auto& b:batches) {
        auto net=status();
        auto peer=net.find(key);
        // Only an unavailable first destination allows another selection.
        if (!peer && &b==&batches.front()) return false;
        require(peer && unlocked());
        try {
            call(L"file cp --update-interval 0 "+b.args+L" "+wide(peer->ip)+L":",3600000,
                {item.png.empty()?nullptr:&item.png,b.folder.get()});
        } catch (const Error&) {
            throw Error{tr(L"Taildrop 未完成文件传输。请先核对手机已收到的项目，再检查设备和文件后重试。",
                L"Taildrop did not complete the file transfer. Check what reached the phone before retrying.")};
        }
    }
    return true;
}
}
