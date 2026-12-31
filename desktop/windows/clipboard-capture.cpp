// SPDX-License-Identifier: BSD-3-Clause
#include "queue.hpp"
#include "process.hpp"
#include "../common/clipboard.hpp"
#include <cstring>

namespace tn {
// A delayed-rendering owner may block inside COM or GetClipboardData.
// Its one-shot, same-user child does not open the network or LocalAPI; only a bounded
// binary payload crosses the inherited private pipe. Closing the job kills
// a stalled child without terminating a thread in the GUI process.
int clipboardCaptureChild(){
    try{
        auto item=captureClipboardPayload();
        if(item.bitmap||!item.png.empty())encodeImage(item);
        auto output=GetStdHandle(STD_OUTPUT_HANDLE);
        auto write=[&](string_view data){
            while(!data.empty()){
                DWORD sent=0;
                require(WriteFile(output,data.data(),DWORD(std::min<size_t>(data.size(),65536)),&sent,nullptr)&&sent);
                data.remove_prefix(sent);
            }
        };
        auto number=[&](uint32_t n){write({reinterpret_cast<const char*>(&n),sizeof n});};
        auto value=[&](string_view v){number(uint32_t(v.size()));write(v);};
        if(!item.paths.empty()){number(1);number(uint32_t(item.paths.size()));for(auto& path:item.paths)value({reinterpret_cast<const char*>(path.data()),path.size()*sizeof(wchar_t)});}
        else if(!item.png.empty()){number(2);value(item.png);}
        else{number(3);value(item.text);}
        return 0;
    }catch(...){return 1;}
}
Payload captureClipboardBounded(){
    auto child=launch(executablePath(),L"--capture-clipboard",false,true);
    child.input.close();
    auto deadline=nowMs()+12000;
    auto read=[&](char* data,size_t size){
        while(size){
            require(!stopped()&&!locked&&nowMs()<deadline,tr(L"读取剪贴板超时或已取消。",L"Clipboard capture timed out or was cancelled."));
            DWORD available=0,got=0;
            require(PeekNamedPipe(child.output,nullptr,0,nullptr,&available,nullptr));
            if(!available){Sleep(10);continue;}
            require(ReadFile(child.output,data,DWORD(std::min<size_t>(available,size)),&got,nullptr)&&got);
            data+=got;size-=got;
        }
    };
    auto number=[&]{uint32_t n=0;read(reinterpret_cast<char*>(&n),sizeof n);return n;};
    auto value=[&](size_t limit){auto n=number();require(n&&n<=limit);string v(n,0);read(v.data(),n);return v;};
    Payload item;
    switch(number()){
    case 1:{
        auto n=number();require(n&&n<=pathCountLimit);
        size_t bytes=0;
        while(n--){
            auto raw=value(pathBytesLimit-bytes);require(raw.size()%sizeof(wchar_t)==0);
            wstring path(raw.size()/sizeof(wchar_t),0);std::memcpy(path.data(),raw.data(),raw.size());
            require(path.find(L'\0')==path.npos);bytes+=raw.size();item.paths.push_back(std::move(path));
        }
        require(item.validPaths());break;
    }
    case 2:item.png=value(imageLimit);require(validPng(item.png)&&pngDimensions(item.png));item.validatedImage=true;break;
    case 3:item.text=value(textLimit);require(validText(item.text));break;
    default:throw Error{};
    }
    DWORD code=1;
    auto now=nowMs();
    require(now<deadline&&WaitForSingleObject(child.process,DWORD(deadline-now))==WAIT_OBJECT_0&&GetExitCodeProcess(child.process,&code)&&code==0&&unlocked());
    return item;
}
} // namespace tn
