// SPDX-License-Identifier: BSD-3-Clause
#include "../common/zip.hpp"
#include "../common/progress.hpp"
#include <unordered_set>
#include <algorithm>
#include <cerrno>
#include <dirent.h>
#include <filesystem>
#include <sys/stat.h>

namespace tn {
namespace {
int flags(bool dir){return O_RDONLY|O_CLOEXEC|O_NOFOLLOW|(dir?O_DIRECTORY:O_NONBLOCK);}
Fd descend(int root,string_view relative,bool directory){
    require(!relative.empty()&&relative.front()!='/'&&relative.back()!='/');
    Fd owned;
    for(;;){
        auto slash=relative.find('/');
        string part(relative.substr(0,slash));
        require(!part.empty()&&part!="."&&part!="..");
        bool terminal=slash==relative.npos;
        Fd next(::openat(root,part.c_str(),terminal?flags(directory):O_PATH|O_CLOEXEC|O_NOFOLLOW|O_DIRECTORY));
        require(bool(next),tr("无法安全访问文件或文件夹。","Cannot safely access file or folder."));
        owned=std::move(next);root=owned.get();
        if(terminal)return owned;
        relative.remove_prefix(slash+1);
    }
}
string relativeToRoot(const Folder& folder,const Entry& entry){
    auto leaf=folder.root.substr(folder.parent.size());
    require(entry.name.starts_with(leaf+"/"));
    auto relative=entry.name.substr(leaf.size()+1);
    if(entry.directory&&!relative.empty())relative.pop_back();
    return relative;
}
uint32_t dosTime(time_t mtime) {
    struct tm t{};localtime_r(&mtime,&t);
    int year=std::clamp(t.tm_year+1900,1980,2107);
    return (uint32_t((year-1980)<<9|(t.tm_mon+1)<<5|t.tm_mday)<<16)|
        uint32_t(t.tm_hour<<11|t.tm_min<<5|t.tm_sec>>1);
}
FileStamp stamp(const struct stat& st){
    require((S_ISREG(st.st_mode)||S_ISDIR(st.st_mode))&&st.st_size>=0);
    return {uint64_t(st.st_dev),uint64_t(st.st_ino),S_ISDIR(st.st_mode)?0:uint64_t(st.st_size),
        uint64_t(st.st_mtim.tv_sec)*1000000000ULL+st.st_mtim.tv_nsec,
        uint64_t(st.st_ctim.tv_sec)*1000000000ULL+st.st_ctim.tv_nsec,bool(S_ISDIR(st.st_mode))};
}
}
FileStamp fileStamp(InputFile& file){struct stat st{};require(file&&::fstat(file.get(),&st)==0);return stamp(st);}
InputFile openAnchored(const string& path,bool dir){
    require(path.starts_with('/')&&path.size()>1&&path.find('\0')==string::npos);
    Fd base(::open("/",O_PATH|O_CLOEXEC|O_DIRECTORY));require(bool(base));
    auto file=descend(base.get(),string_view(path).substr(1),dir);
    require(fileStamp(file).directory==dir);
    return file;
}
std::pair<string,bool> inspectPath(const string& raw){
    require(!raw.empty()&&raw.find('\0')==string::npos);
    std::error_code ec;
    auto path=std::filesystem::absolute(std::filesystem::path(raw),ec).lexically_normal();
    require(!ec&&!path.empty());
    string result=path.generic_string();
    while(result.size()>1&&result.back()=='/')result.pop_back();
    struct stat st{};
    require(::lstat(result.c_str(),&st)==0&&(S_ISREG(st.st_mode)||S_ISDIR(st.st_mode)),tr("无法访问普通文件或文件夹。","Cannot access regular file or folder."));
    return {std::move(result),bool(S_ISDIR(st.st_mode))};
}
string portableNameKey(string_view name){
    char* folded=g_utf8_casefold(name.data(),gssize(name.size()));
    require(folded!=nullptr);Finally release{[&]{g_free(folded);}};
    char* canonical=g_utf8_normalize(folded,-1,G_NORMALIZE_NFC);
    require(canonical!=nullptr);Finally normalized{[&]{g_free(canonical);}};
    return canonical;
}
void writeAll(int fd,const void* data,size_t size){
    auto p=static_cast<const char*>(data);
    while(size){
        require(!stopped(),tr("操作已取消。","Cancelled."));
        waitFd(fd,POLLOUT);
        ssize_t n=::write(fd,p,size);
        if(n<0&&(errno==EINTR||errno==EAGAIN||errno==EWOULDBLOCK))continue;
        require(n>0);p+=n;size-=size_t(n);
    }
}
Folder::Folder(const string& selected):root(selected){
    require(root!="/"&&root.starts_with('/'));
    auto leaf=std::filesystem::path(root).filename().string();
    require(!leaf.empty()&&validUtf8(leaf));
    parent=root.substr(0,root.size()-leaf.size());name=leaf+".zip";
    anchors.push_back(openAnchored(root,true));rootStamp=fileStamp(anchors.back());
}
InputFile openEntry(const Folder& folder,Entry& e){
    auto relative=relativeToRoot(folder,e);
    InputFile file;
    if(relative.empty())file=Fd(::openat(folder.anchors.back().get(),".",flags(true)));
    else file=descend(folder.anchors.back().get(),relative,e.directory);
    auto st=fileStamp(file);
    require(st==e.stamp&&st.directory==e.directory,tr("文件夹在打包期间发生了变化。","The folder changed while packing."));
    e.timestamp=dosTime(time_t(st.modified/1000000000ULL));
    e.size=st.size;e.modified=st.modified;e.changed=st.changed;
    return file;
}
void enumerateChildren(const Folder& folder,const Entry& directory,vector<Entry>& entries,size_t& pathBytes,const std::function<void()>& check){
    Entry copy=directory;auto handle=openEntry(folder,copy);
    int scan=::openat(handle.get(),".",flags(true));require(scan>=0);
    DIR* raw=::fdopendir(scan);
    if(!raw){::close(scan);throw Error{};}
    Finally closed{[&]{::closedir(raw);}};
    std::unordered_set<string> names;
    while(true){
        errno=0;auto* item=::readdir(raw);
        if(!item){require(errno==0);break;}
        check();
        string child=item->d_name;
        if(child=="."||child=="..")continue;
        require(validUtf8(child)&&names.insert(portableNameKey(child)).second,tr("ZIP 内名称冲突。","ZIP contains conflicting names."));
        struct stat st{};require(::fstatat(handle.get(),child.c_str(),&st,AT_SYMLINK_NOFOLLOW)==0);
        auto id=stamp(st);
        appendEntry(entries,pathBytes,directory.name,child,id.directory);
        entries.back().stamp=id;
    }
    require(fileStamp(handle)==directory.stamp,tr("文件夹在打包期间发生了变化。","The folder changed while packing."));
}
void verifyEntry(InputFile& file,const Entry& e){
    require(fileStamp(file)==e.stamp,tr("文件在打包期间发生了变化。","A file changed while packing."));
}
size_t readEntry(InputFile& file,unsigned char* data,size_t size){
    ssize_t count;do{count=::read(file.get(),data,size);}while(count<0&&errno==EINTR&&!stopped());
    require(count>=0);return size_t(count);
}
InputFile createSpool(){
    auto path=string(g_get_tmp_dir())+"/tailnova-stage-XXXXXX";
    Fd file(::mkostemp(path.data(),O_CLOEXEC));require(bool(file));
    require(::unlink(path.c_str())==0);
    return file;
}
void spoolWrite(InputFile& file,string_view bytes){writeAll(file.get(),bytes.data(),bytes.size());}
void seekInput(InputFile& file,uint64_t offset){require(offset<=INT64_MAX&&::lseek(file.get(),off_t(offset),SEEK_SET)==off_t(offset));}
} // namespace tn
