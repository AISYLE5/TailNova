// SPDX-License-Identifier: BSD-3-Clause
#include "../common/files.hpp"
#include "transport.hpp"
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <linux/fs.h>

namespace tn {
void randomBytes(unsigned char (&bytes)[16]) {
    for (auto& byte : bytes) byte = uint8_t(g_random_int());
}
InputFile openSendFile(const NativeString& path,uint64_t& size){
    Fd file(::open(path.c_str(),O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC));
    struct stat st{};require(file&&::fstat(file.get(),&st)==0&&S_ISREG(st.st_mode)&&st.st_size>=0);
    size=uint64_t(st.st_size);return file;
}
void receiveFileAtomically(const NativeString& path,const NativeString& name,
                           const LocalProducer& body,const std::function<void()>& beforePublish){
    require(validTaildropName(name));
    require(g_mkdir_with_parents(path.c_str(),0700)==0,
            tr("无法创建收件目录。","Cannot create the receive folder."));
    Fd dir(::open(path.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC));require(bool(dir));
    auto temp=".tailnova-"+randomReceiveName()+".part";
    Fd out(::openat(dir.get(),temp.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600));require(bool(out));
    Finally cleanup{[&]{out.close();::unlinkat(dir.get(),temp.c_str(),0);}};
    body([&](string_view data){writeAll(out.get(),data.data(),data.size());});
    require(::fsync(out.get())==0);
    beforePublish();
    for(unsigned n=0;n<1000;++n){
        auto target=numberedReceiveName(name,n);
        int rc=-1;
#ifdef SYS_renameat2
        rc=int(::syscall(SYS_renameat2,dir.get(),temp.c_str(),dir.get(),target.c_str(),RENAME_NOREPLACE));
        if(rc==0){require(::fsync(dir.get())==0);return;}
        if(errno==EEXIST)continue;
        if(errno!=ENOSYS&&errno!=EINVAL&&errno!=EOPNOTSUPP)throw Error{};
#endif
        // Safe fallback on kernels lacking renameat2: link the completed file,
        // which is atomically exclusive, rather than overwriting on rename.
        rc=::linkat(dir.get(),temp.c_str(),dir.get(),target.c_str(),0);
        if(rc==0){
            require(::unlinkat(dir.get(),temp.c_str(),0)==0&&::fsync(dir.get())==0);
            return;
        }
        if(errno!=EEXIST)throw Error{};
    }
    require(false,tr("无法为接收的文件选择无冲突文件名。","Cannot choose a non-conflicting receive filename."));
}

FileCollector::FileCollector(string directory, std::function<void(const string&)> onError, bool official)
    : directory(std::move(directory)), onError(std::move(onError)), official(official) {}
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
    while(!stopping(0)){
        try{
            if(collectInbox(directory,official,cancel.get())){backoff=collectorRetryMs;continue;}
        }catch(const std::exception& exc){
            if(!stopping(0)&&onError)onError(exc.what()&&*exc.what()?exc.what():
                tr("Taildrop 自动收件暂不可用。","Taildrop auto-receive temporarily unavailable."));
        }catch(...){}
        if(stopping(backoff))return;
        backoff=std::min(backoff*2,60000u);
    }
}
} // namespace tn
