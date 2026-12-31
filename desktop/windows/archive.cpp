// SPDX-License-Identifier: BSD-3-Clause
#include "../common/zip.hpp"
#include "../common/progress.hpp"
#include <unordered_set>
#include "../common/files.hpp"
#include <shlwapi.h>
#include <cstring>

namespace tn {
namespace {
wstring absolute(const wstring& path) {
    require(!path.empty()&&path.find_first_of(L"\"*?")==wstring::npos&&path.find(L'\0')==wstring::npos);
    wstring resolved(32768,0);
    DWORD size=GetFullPathNameW(path.c_str(),DWORD(resolved.size()),resolved.data(),nullptr);
    require(size&&size<resolved.size());resolved.resize(size);
    while(resolved.size()>3&&resolved.back()==L'\\')resolved.pop_back();
    require(!resolved.starts_with(L"\\\\.\\")&&resolved.find(L':',2)==wstring::npos);
    return resolved;
}
size_t rootLength(const wstring& path){
    if(path.size()>=3&&path[1]==L':'&&path[2]==L'\\')return 3;
    require(path.starts_with(L"\\\\"));
    auto end=path.find(L'\\',2);require(end!=wstring::npos&&end>2);
    auto share=path.find(L'\\',end+1);
    require(end+1<(share==wstring::npos?path.size():share));
    return share==wstring::npos?path.size():share+1;
}
Handle openPath(const wstring& path,bool dir,DWORD access){
    Handle file(CreateFileW(path.c_str(),access,FILE_SHARE_READ,
        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|(dir?FILE_FLAG_BACKUP_SEMANTICS:FILE_FLAG_SEQUENTIAL_SCAN),nullptr));
    require(file&&fileStamp(file).directory==dir,tr(L"无法安全访问文件或文件夹。",L"Cannot safely access file or folder."));
    return file;
}
// Windows path APIs normally follow intermediate junctions. Keep every ancestor
// open without FILE_SHARE_DELETE while walking and using the final path.
vector<InputFile> lockDirectories(const wstring& path){
    vector<InputFile> locks;auto root=rootLength(path);
    locks.push_back(openPath(path.substr(0,root),true,FILE_READ_ATTRIBUTES));
    for(size_t first=root;first<path.size();){
        auto slash=path.find(L'\\',first);
        require(slash!=first);
        if(slash==wstring::npos)slash=path.size();
        locks.push_back(openPath(path.substr(0,slash),true,FILE_READ_ATTRIBUTES));first=slash+1;
    }
    return locks;
}
}
FileStamp fileStamp(InputFile& file){
    BY_HANDLE_FILE_INFORMATION f{};FILE_BASIC_INFO basic{};
    require(file&&GetFileInformationByHandle(file,&f)&&GetFileInformationByHandleEx(file,FileBasicInfo,&basic,sizeof basic)&&
        !(f.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT));
    bool dir=(f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
    FileStamp stamp{f.dwVolumeSerialNumber,(uint64_t(f.nFileIndexHigh)<<32)|f.nFileIndexLow,
        dir?0:(uint64_t(f.nFileSizeHigh)<<32)|f.nFileSizeLow,uint64_t(basic.LastWriteTime.QuadPart),
        uint64_t(basic.ChangeTime.QuadPart),dir};
    FILE_ID_INFO identity{};
    if(GetFileInformationByHandleEx(file,FileIdInfo,&identity,sizeof identity)){
        stamp.volume=identity.VolumeSerialNumber;
        std::memcpy(&stamp.id,identity.FileId.Identifier,8);
        std::memcpy(&stamp.idHigh,identity.FileId.Identifier+8,8);
    }
    require(stamp.id||stamp.idHigh);return stamp;
}
vector<InputFile> anchorDirectoryTree(const NativeString& path){return lockDirectories(path);}
InputFile openAnchored(const wstring& path,bool dir){
    auto slash=path.rfind(L'\\');require(slash!=wstring::npos);
    auto parent=path.substr(0,std::max(slash,rootLength(path)));
    auto anchors=lockDirectories(parent);
    return openPath(path,dir,dir?FILE_READ_ATTRIBUTES:GENERIC_READ);
}
std::pair<wstring,bool> inspectPath(const wstring& raw){
    auto path=absolute(raw);auto attr=GetFileAttributesW(path.c_str());
    require(attr!=INVALID_FILE_ATTRIBUTES&&!(attr&FILE_ATTRIBUTE_REPARSE_POINT));
    return {std::move(path),bool(attr&FILE_ATTRIBUTE_DIRECTORY)};
}
string portableNameKey(string_view name){
    auto source=wide(string(name));require(!source.empty());
    int n=LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_LOWERCASE,source.data(),int(source.size()),nullptr,0,nullptr,nullptr,0);
    require(n>0);wstring out(n,0);
    require(LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_LOWERCASE,source.data(),int(source.size()),out.data(),n,nullptr,nullptr,0)==n);
    return utf8(out);
}
Folder::Folder(const wstring& path):root(path){
    require(!PathIsRootW(path.c_str())&&!PathIsUNCServerW(path.c_str())&&!PathIsUNCServerShareW(path.c_str()));
    auto leaf=path.substr(path.rfind(L'\\')+1);
    name=leaf+L".zip";parent=path.substr(0,path.size()-leaf.size());
    anchors=lockDirectories(root);rootStamp=fileStamp(anchors.back());
}
InputFile openEntry(const Folder& folder,Entry& e){
    auto path=folder.pathFor(e);auto file=openAnchored(path,e.directory);
    auto st=fileStamp(file);require(st==e.stamp&&st.directory==e.directory);
    FILETIME mtime{DWORD(st.modified),DWORD(st.modified>>32)},local{};
    WORD date=33,time=0;
    FileTimeToLocalFileTime(&mtime,&local);FileTimeToDosDateTime(&local,&date,&time);
    e.timestamp=(DWORD(date)<<16)|time;e.size=st.size;e.modified=st.modified;e.changed=st.changed;
    return file;
}
void enumerateChildren(const Folder& folder,const Entry& directory,vector<Entry>& entries,size_t& pathBytes,const std::function<void()>& check){
    Entry copy=directory;auto path=folder.pathFor(copy);
    auto locked=lockDirectories(path);auto& handle=locked.back();
    require(fileStamp(handle)==directory.stamp);
    WIN32_FIND_DATAW fd{};auto h=FindFirstFileW((path+L"\\*").c_str(),&fd);
    if(h==INVALID_HANDLE_VALUE&&GetLastError()==ERROR_FILE_NOT_FOUND)return;
    require(h!=INVALID_HANDLE_VALUE);Finally done{[&]{FindClose(h);}};
    std::unordered_set<string> names;
    do{
        check();wstring child=fd.cFileName;if(child==L"."||child==L"..")continue;
        require(!(fd.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT));
        require(names.insert(portableNameKey(utf8(child))).second,tr(L"ZIP 内名称冲突。",L"ZIP contains conflicting names."));
        bool dir=(fd.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
        auto file=openPath(path+L"\\"+child,dir,FILE_READ_ATTRIBUTES);
        appendEntry(entries,pathBytes,directory.name,utf8(child),dir);entries.back().stamp=fileStamp(file);
    }while(FindNextFileW(h,&fd));
    require(GetLastError()==ERROR_NO_MORE_FILES&&fileStamp(handle)==directory.stamp);
}
void verifyEntry(InputFile& file,const Entry& e){require(fileStamp(file)==e.stamp,tr(L"文件在打包期间发生了变化。",L"A file changed while packing."));}
size_t readEntry(InputFile& file,unsigned char* data,size_t size){DWORD n=0;require(ReadFile(file,data,DWORD(size),&n,nullptr));return n;}
InputFile createSpool(){
    wstring temp(32768,0);auto n=GetTempPathW(DWORD(temp.size()),temp.data());require(n>0&&n<temp.size());temp.resize(n);
    temp+=L"tailnova-stage-"+wide(randomReceiveName())+L".tmp";
    Handle file(CreateFileW(temp.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE|FILE_FLAG_SEQUENTIAL_SCAN,nullptr));
    require(file);return file;
}
void spoolWrite(InputFile& file,string_view bytes){writeAll(file,bytes.data(),bytes.size());}
void seekInput(InputFile& file,uint64_t offset){LARGE_INTEGER n{};require(offset<=INT64_MAX);n.QuadPart=offset;require(SetFilePointerEx(file,n,nullptr,FILE_BEGIN));}
} // namespace tn
