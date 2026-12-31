// SPDX-License-Identifier: BSD-3-Clause
#include "../common/files.hpp"
#include "transport.hpp"
#include <bcrypt.h>
namespace tn {
namespace {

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
    bool warned=false;InboxRun run;
    while(!stopped()){
        if(rebind&&WaitForSingleObject(rebind,0)==WAIT_OBJECT_0){ResetEvent(rebind);run={};}
        auto source=Backend::Unavailable;
        try{
            source=activeBackend();
            if(source!=Backend::Unavailable&&collectInbox(wide(receiveDir()),rebind,run)){
                warned=false;
                backoff=collectorRetryMs;
                continue;
            }
        }catch(const InboxIdle&){
            run={};
            warned=false;
            source=Backend::Unavailable; // Session watcher signals rebind on login.
        }catch(...){}
        if(stopped())break;
        if(!warned&&source!=Backend::Unavailable&&(!rebind||WaitForSingleObject(rebind,0)==WAIT_TIMEOUT)){
            notify(tr(L"自动收件未完成。请检查文件名、收件目录和安全标记支持，并核对已保存的文件。",
                      L"Auto-receive incomplete. Check filenames, folder access, Zone.Identifier support and saved files."));
            warned=true;
        }
        DWORD delay=source==Backend::Unavailable&&rebind?INFINITE:backoff;
        HANDLE waits[]={stopping,rebind};
        DWORD result=WaitForMultipleObjects(rebind?2:1,waits,FALSE,delay);
        if(result==WAIT_OBJECT_0||result==WAIT_FAILED)break;
        if(result==WAIT_OBJECT_0+1)backoff=collectorRetryMs;
        else backoff=std::min<DWORD>(backoff*2,collectorRetryMaxMs);
    }
}
void randomBytes(unsigned char (&bytes)[16]) {
    require(!BCryptGenRandom(nullptr, bytes, sizeof bytes, BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}
namespace {
std::optional<FileStamp> at(const wstring& path){
    Handle f(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));
    if(!f){auto ec=GetLastError();if(ec==ERROR_FILE_NOT_FOUND||ec==ERROR_PATH_NOT_FOUND)return {};throw Error{};}
    try{return fileStamp(f);}catch(...){return {};}
}
}
void receiveFileTransaction(const NativeString& path,const NativeString& name,
                            const LocalProducer& body,Receipt receipt,const SaveReceipt& record){
    require(validTaildropName(utf8(name)));
    auto dir=file::directory(path);
    // Keep the directory anchored; the completed file and its security stream
    // remain open through publication. The durable move is no-clobber.
    auto parent=dir;parent.pop_back();
    if(parent.size()==2&&parent[1]==L':')parent+=L'\\';
    auto anchors=anchorDirectoryTree(parent);
    receipt.directory=dir;receipt.directoryStamp=fileStamp(anchors.back());
    receipt.temp=L".tailnova-"+wide(randomReceiveName())+L".part";
    auto temp=dir+receipt.temp;
    Handle out(CreateFileW(temp.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));require(out);
    bool prepared=false;
    auto opened=fileStamp(out);bool published=false;
    Finally cleanup{[&]{out.close();if(!published&&!prepared){try{auto current=at(temp);if(current&&current->sameID(opened))DeleteFileW(temp.c_str());}catch(...){}}}};
    if(body){receipt.stamp=opened;if(record)record(receipt);}
    {
        auto zone=temp+L":Zone.Identifier";
        Handle ads(CreateFileW(zone.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));require(ads);
        constexpr string_view content="[ZoneTransfer]\r\nZoneId=3";
        writeAll(ads,content.data(),content.size());require(FlushFileBuffers(ads));
    }
    if(!body)return;
    body([&](string_view data){writeAll(out,data.data(),data.size());});
    require(FlushFileBuffers(out));receipt.stamp=fileStamp(out);
    for(unsigned n=0;n<1000;++n){
        receipt.target=numberedReceiveName(name,n);
        auto target=dir+receipt.target;
        // Skip known collisions before a durable journal write. MoveFileEx
        // still refuses replacement if the destination appears meanwhile.
        if(n&&GetFileAttributesW(target.c_str())!=INVALID_FILE_ATTRIBUTES)continue;
        auto current=at(temp);require(current&&current->sameContent(receipt.stamp));
        if(record){record(receipt);prepared=true;}
        if(MoveFileExW(temp.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH)){
            published=true;
            current=at(target);require(current&&current->sameContent(receipt.stamp));
            require(FlushFileBuffers(out));receipt.committed=true;
            if(record)record(receipt);
            return;
        }
        auto ec=GetLastError();
        if(ec==ERROR_FILENAME_EXCED_RANGE||ec==ERROR_INVALID_NAME)throw ReceiveNameError{};
        if(ec==ERROR_FILE_EXISTS||ec==ERROR_ALREADY_EXISTS)continue;
        if(GetFileAttributesW(target.c_str())!=INVALID_FILE_ATTRIBUTES)continue;
        throw Error{};
    }
    throw ReceiveNameError{};
}
Recovery recoverReceipt(const Receipt& receipt){
    if(receipt.committed)return Recovery::Published;
    auto dir=receipt.directory;
    require(!dir.empty()&&dir.back()==L'\\');
    auto parent=dir;parent.pop_back();if(parent.size()==2&&parent[1]==L':')parent+=L'\\';
    vector<InputFile> anchors;
    try{anchors=anchorDirectoryTree(parent);}catch(...){return Recovery::Uncertain;}
    if(!fileStamp(anchors.back()).sameID(receipt.directoryStamp))return Recovery::Uncertain;
    auto target=receipt.target.empty()?std::optional<FileStamp>{}:at(dir+receipt.target);
    auto temp=at(dir+receipt.temp);
    bool published=target&&target->sameContent(receipt.stamp);
    bool original=temp&&temp->sameID(receipt.stamp);
    if(!published&&!original&&!receipt.target.empty())return Recovery::Uncertain;
    if(original)require(DeleteFileW((dir+receipt.temp).c_str()));
    if(published){
        Handle durable(CreateFileW((dir+receipt.target).c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        require(durable&&fileStamp(durable).sameContent(receipt.stamp)&&FlushFileBuffers(durable));
    }
    return published?Recovery::Published:Recovery::Retry;
}
} // namespace tn
