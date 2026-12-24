// SPDX-License-Identifier: BSD-3-Clause
#include "../common/files.hpp"
#include "transport.hpp"
#include <bcrypt.h>
#include <tlhelp32.h>
namespace tn {
namespace {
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
namespace file {
wstring directory(const wstring& path){
    wstring absolute(32768,0);auto n=GetFullPathNameW(path.c_str(),DWORD(absolute.size()),absolute.data(),nullptr);
    require(n>0&&n<absolute.size());absolute.resize(n);
    int ec=SHCreateDirectoryExW(nullptr,absolute.c_str(),nullptr);
    require(ec==ERROR_SUCCESS||ec==ERROR_ALREADY_EXISTS||ec==ERROR_FILE_EXISTS);
    auto attrs=GetFileAttributesW(absolute.c_str());require(attrs!=INVALID_FILE_ATTRIBUTES&&(attrs&FILE_ATTRIBUTE_DIRECTORY));
    if(absolute.back()!=L'\\'&&absolute.back()!=L'/')absolute+=L'\\';
    return absolute;
}
}
}
void collectFiles(HANDLE rebind) {
    DWORD backoff=collectorRetryMs;
    while(!stopped()){
        if(rebind)ResetEvent(rebind);
        auto source=Backend::Unavailable;bool retry=true;
        try{
            source=activeBackend();
            if(source!=Backend::Unavailable){
                const bool official=source==Backend::Official;
                auto dir=official?known(FOLDERID_Downloads):wide(receiveDir());
                retry=!collectInbox(dir,official,rebind,official?std::function<bool()>([]{return !officialTrayInSession();}):std::function<bool()>{});
                backoff=collectorRetryMs;
                if(!retry)continue;
            }
        }catch(...){}
        if(stopped())break;
        DWORD delay=source==Backend::Unavailable&&rebind?INFINITE:backoff;
        HANDLE waits[]={stopping,rebind};
        DWORD result=WaitForMultipleObjects(rebind?2:1,waits,FALSE,delay);
        if(result==WAIT_OBJECT_0||result==WAIT_FAILED)break;
        if(result==WAIT_OBJECT_0+1)backoff=collectorRetryMs;
        else backoff=std::min<DWORD>(backoff*2,60000);
    }
}
void randomBytes(unsigned char (&bytes)[16]) {
    require(!BCryptGenRandom(nullptr, bytes, sizeof bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}
InputFile openSendFile(const NativeString& path,uint64_t& size){
    Handle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    require(file&&GetFileInformationByHandle(file,&info)&&!(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)));
    size=(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
    require(size<=INT64_MAX);
    return file;
}
void receiveFileAtomically(const NativeString& path,const NativeString& name,
                           const LocalProducer& body,const std::function<void()>& beforePublish){
    require(validTaildropName(utf8(name)));
    auto dir=file::directory(path);
    auto temp=dir+L".tailnova-"+wide(randomReceiveName())+L".part";
    Handle out(CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));require(out);
    bool published=false;
    Finally cleanup{[&]{out.close();if(!published)DeleteFileW(temp.c_str());}};
    body([&](string_view data){writeAll(out,data.data(),data.size());});
    require(FlushFileBuffers(out));out.close();
    // Preserve upstream Taildrop quarantine (Mark of the Web) on all received files.
    {
        auto zone=temp+L":Zone.Identifier";
        Handle ads(CreateFileW(zone.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        require(ads);
        constexpr string_view content="[ZoneTransfer]\r\nZoneId=3";
        writeAll(ads,content.data(),content.size());require(FlushFileBuffers(ads));
    }
    beforePublish();
    for(unsigned n=0;n<1000;++n){
        auto target=dir+numberedReceiveName(name,n);
        if(MoveFileExW(temp.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH)){published=true;return;}
        auto ec=GetLastError();
        require(ec==ERROR_FILE_EXISTS||ec==ERROR_ALREADY_EXISTS||GetFileAttributesW(target.c_str())!=INVALID_FILE_ATTRIBUTES);
    }
    require(false,tr(L"无法为接收的文件选择无冲突文件名。",L"Cannot choose a non-conflicting receive filename."));
}
} // namespace tn
