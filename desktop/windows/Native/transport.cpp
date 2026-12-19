// SPDX-License-Identifier: BSD-3-Clause
#include "archive.hpp"
#include "wire.hpp"
#include <shlwapi.h>
namespace tb {
namespace {
struct Pipe {
    Handle read,write;
    Pipe(bool childReads) {
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        require(CreatePipe(&read.h,&write.h,&sa,0) &&
            SetHandleInformation(childReads?write.h:read.h,HANDLE_FLAG_INHERIT,0));
    }
};
struct Input {
    const string* data=nullptr;
    Folder* folder=nullptr;
};
string call(wstring args,DWORD timeout,Input input={},bool query=false) {
    auto exe=cli();
    auto command=L"\""+exe+L"\" "+args;
    require(command.size()<32767 && !stopped());
    Pipe in(true),out(false);
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle null(CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr));
    STARTUPINFOEXW si{};
    si.StartupInfo.cb=sizeof(si);
    si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput=in.read;
    si.StartupInfo.hStdOutput=out.write;
    si.StartupInfo.hStdError=query?null.h:out.write.h;
    // Never inherit another concurrent transfer's pipe or the receiver stop event.
    SIZE_T size=0;
    InitializeProcThreadAttributeList(nullptr,1,0,&size);
    vector<BYTE> storage(size);
    si.lpAttributeList=(LPPROC_THREAD_ATTRIBUTE_LIST)storage.data();
    require(InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&size));
    Finally release{[&]{DeleteProcThreadAttributeList(si.lpAttributeList);}};
    HANDLE handles[]={in.read,out.write,null};
    require(null && UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        handles,sizeof handles,nullptr,nullptr));
    PROCESS_INFORMATION pi{};
    require(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,TRUE,
        EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW,nullptr,nullptr,&si.StartupInfo,&pi));
    Handle process(pi.hProcess),thread(pi.hThread);
    in.read.close(); out.write.close();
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
        while (ReadFile(out.read,buffer,sizeof buffer,&n,nullptr) && n) {
            if (output.size()+n>32*1024*1024) overflow=true;
            else output.append(buffer,n);
        }
    });
    if (input.data || input.folder) {
        writer=worker([&] {
            try {
                if (input.folder) input.folder->write(in.write);
                else writeAll(in.write,input.data->data(),input.data->size());
            } catch (...) {
                // Never signal successful EOF after a partial stream.
                TerminateProcess(process,1);
                throw;
            }
            in.write.close();
        });
    } else in.write.close();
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
Network status() { return parseStatus(call(L"status --json",30000,{},true)); }
void transfer(const string& ip,const string& id,const string& wire) {
    require(validIp(ip) && id.size()==32 && id.find_first_not_of("0123456789abcdef")==string::npos);
    call(wstring(L"file cp --name ")+(wire.starts_with("TBCLIP3|")?L"TBCLIP3-":L"TBCLIP2-")+wide(id)+L".tbclip - "+wide(ip)+L":",30000,{&wire});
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
        batches.push_back({L"--name Clipboard-"+wide(newId())+L".png -",nullptr});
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
