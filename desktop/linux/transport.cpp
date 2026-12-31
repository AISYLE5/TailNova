// SPDX-License-Identifier: BSD-3-Clause
#include "../common/files.hpp"
#include "transport.hpp"
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <linux/fs.h>
#include <sys/random.h>
#include <filesystem>

namespace tn {
void randomBytes(unsigned char (&bytes)[16]) {
    size_t offset=0;
    while(offset<sizeof bytes){auto n=::getrandom(bytes+offset,sizeof bytes-offset,0);
        if(n<0&&errno==EINTR)continue;
        require(n>0);offset+=size_t(n);}
}
namespace {
std::optional<FileStamp> at(Fd& dir,const string& name){
    struct stat st{};
    if(::fstatat(dir.get(),name.c_str(),&st,AT_SYMLINK_NOFOLLOW)!=0){
        if(errno==ENOENT||errno==EACCES)return {};
        throw Error{};
    }
    if(!S_ISREG(st.st_mode)||st.st_size<0)return {};
    return FileStamp{uint64_t(st.st_dev),uint64_t(st.st_ino),uint64_t(st.st_size),
        uint64_t(st.st_mtim.tv_sec)*1000000000ULL+st.st_mtim.tv_nsec,
        uint64_t(st.st_ctim.tv_sec)*1000000000ULL+st.st_ctim.tv_nsec,false};
}
}
void receiveFileTransaction(const NativeString& path,const NativeString& name,
                            const LocalProducer& body,Receipt receipt,const SaveReceipt& record){
    require(validTaildropName(name)&&!path.empty());
    require(g_mkdir_with_parents(path.c_str(),0700)==0,tr("无法创建收件目录。","Cannot create the receive folder."));
    auto absolute=std::filesystem::absolute(std::filesystem::path(path)).lexically_normal().generic_string();
    while(absolute.size()>1&&absolute.back()=='/')absolute.pop_back();
    Fd dir=absolute=="/"?Fd(::open("/",O_RDONLY|O_DIRECTORY|O_CLOEXEC)):openAnchored(absolute,true);
    require(bool(dir));receipt.directory=absolute;receipt.directoryStamp=fileStamp(dir);
    receipt.temp=".tailnova-"+randomReceiveName()+".part";
    Fd out(::openat(dir.get(),receipt.temp.c_str(),O_RDWR|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600));require(bool(out));
    bool prepared=false;
    auto opened=fileStamp(out);
    Finally cleanup{[&]{if(prepared)return;try{auto current=at(dir,receipt.temp);if(current&&current->sameID(opened))::unlinkat(dir.get(),receipt.temp.c_str(),0);}catch(...){} }};
    if(!body)return;
    receipt.stamp=opened;if(record)record(receipt); // recover interrupted body writes
    body([&](string_view data){writeAll(out.get(),data.data(),data.size());});
    require(::fsync(out.get())==0);receipt.stamp=fileStamp(out);
    for(unsigned n=0;n<1000;++n){
        receipt.target=numberedReceiveName(name,n);
        // After a collision skip occupied suffixes without syncing a journal
        // for each. Only the no-replace operation decides publication.
        struct stat existing{};
        if(n&&::fstatat(dir.get(),receipt.target.c_str(),&existing,AT_SYMLINK_NOFOLLOW)==0)continue;
        auto temp=at(dir,receipt.temp);require(temp&&temp->sameContent(receipt.stamp));
        if(record){record(receipt);prepared=true;}
        int rc=-1;
#ifdef SYS_renameat2
        rc=int(::syscall(SYS_renameat2,dir.get(),receipt.temp.c_str(),dir.get(),receipt.target.c_str(),RENAME_NOREPLACE));
        if(rc<0&&(errno==ENOSYS||errno==EINVAL||errno==EOPNOTSUPP)){
#endif
            rc=::linkat(dir.get(),receipt.temp.c_str(),dir.get(),receipt.target.c_str(),0);
            if(rc==0)require(::unlinkat(dir.get(),receipt.temp.c_str(),0)==0);
#ifdef SYS_renameat2
        }
#endif
        if(rc==0){
            auto target=at(dir,receipt.target);require(target&&target->sameContent(receipt.stamp));
            require(::fsync(dir.get())==0);receipt.committed=true;
            if(record)record(receipt);
            return;
        }
        if(errno==ENAMETOOLONG)throw ReceiveNameError{};
        if(errno!=EEXIST)throw Error{};
    }
    throw ReceiveNameError{};
}
Recovery recoverReceipt(const Receipt& receipt){
    if(receipt.committed)return Recovery::Published;
    Fd dir;
    try{dir=receipt.directory=="/"?Fd(::open("/",O_RDONLY|O_DIRECTORY|O_CLOEXEC)):openAnchored(receipt.directory,true);}
    catch(...){return Recovery::Uncertain;} // no proof of publication: retain remote item
    if(!dir||!fileStamp(dir).sameID(receipt.directoryStamp))return Recovery::Uncertain;
    auto target=receipt.target.empty()?std::optional<FileStamp>{}:at(dir,receipt.target);
    auto temp=at(dir,receipt.temp);
    bool published=target&&target->sameContent(receipt.stamp);
    bool original=temp&&temp->sameID(receipt.stamp);
    if(!published&&!original&&!receipt.target.empty())return Recovery::Uncertain;
    if(original)require(::unlinkat(dir.get(),receipt.temp.c_str(),0)==0);
    require(::fsync(dir.get())==0);
    return published?Recovery::Published:Recovery::Retry;
}

FileCollector::FileCollector(string directory, std::function<void(const string&)> onError)
    : directory(std::move(directory)), onError(std::move(onError)) {}
FileCollector::~FileCollector() { stop(); }

void FileCollector::start() {
    if(worker.joinable())return;
    cancel=makeEvent();
    worker=std::thread([this]{run();});
}
void FileCollector::stop() {
    if(!worker.joinable())return;
    signalEvent(cancel.get());worker.join();cancel.close();
}
void FileCollector::run() {
    pollfd events[]={{cancel.get(),POLLIN,0},{stopFd(),POLLIN,0}};
    auto stopping=[&](int timeout){
        int n;do{n=::poll(events,2,timeout);}while(n<0&&errno==EINTR);return n!=0;
    };
    unsigned backoff=collectorRetryMs;
    bool warned=false;InboxRun run;
    while(!stopping(0)){
        try{
            if(collectInbox(directory,cancel.get(),run)){warned=false;backoff=collectorRetryMs;continue;}
        }catch(const InboxIdle&){
            run={};
            warned=false;
            try{
                if(waitForLogin){
                    waitForLogin(cancel.get());
                    backoff=collectorRetryMs;
                    continue;
                }
            }catch(...){}
            if(stopping(backoff))return;
            backoff=std::min(backoff*2,collectorRetryMaxMs);
            continue;
        }catch(...){}
        if(!warned&&!stopping(0)&&onError){
            onError(tr("自动收件未完成。请检查文件名、收件目录并核对已保存的文件。",
                       "Auto-receive incomplete. Check filenames, folder access and saved files."));
            warned=true;
        }
        if(stopping(backoff))return;
        backoff=std::min(backoff*2,collectorRetryMaxMs);
    }
}
} // namespace tn
