// SPDX-License-Identifier: BSD-3-Clause
#include "../common/zip.hpp"
#include "../common/progress.hpp"
#include <shlwapi.h>

namespace tn {
static wstring absolute(const wstring& path) {
    require(!path.empty() && path.find_first_of(L"\"*?")==wstring::npos);
    wstring resolved(32768,0);
    DWORD size=GetFullPathNameW(path.c_str(),resolved.size(),resolved.data(),nullptr);
    require(size && size<resolved.size());
    resolved.resize(size);
    while (resolved.size()>3 && resolved.back()==L'\\') resolved.pop_back();
    require(!resolved.starts_with(L"\\\\.\\") && resolved.find(L':',2)==wstring::npos);
    return resolved;
}
static DWORD attributes(const wstring& p) {
    auto a=GetFileAttributesW(p.c_str());
    require(a!=INVALID_FILE_ATTRIBUTES);
    require(!(a&FILE_ATTRIBUTE_REPARSE_POINT),tr(L"无法发送链接或重解析点。",L"Links and reparse points are unsupported."));
    return a;
}
std::pair<wstring, bool> inspectPath(const wstring& raw) {
    auto path = absolute(raw);
    bool directory = (attributes(path) & FILE_ATTRIBUTE_DIRECTORY) != 0;
    return {std::move(path), directory};
}

Folder::Folder(const wstring& path) {
    require(!PathIsRootW(path.c_str()) && !PathIsUNCServerW(path.c_str()) && !PathIsUNCServerShareW(path.c_str()),
        tr(L"请选择具体文件夹，不能发送整个驱动器或共享根目录。",L"Select a folder below the drive or share root."));
    auto root=path.substr(path.rfind(L'\\')+1);
    name=root+L".zip";
    parent=path.substr(0,path.size()-root.size());
}
void enumerateChildren(const wstring& dir, const string& prefix, vector<Entry>& entries,SendProgress* progress) {
    require(!stopped() && (attributes(dir)&FILE_ATTRIBUTE_DIRECTORY));
    WIN32_FIND_DATAW fd{};
    auto h=FindFirstFileW((dir+L"\\*").c_str(),&fd);
    if (h==INVALID_HANDLE_VALUE && GetLastError()==ERROR_FILE_NOT_FOUND) return;
    require(h!=INVALID_HANDLE_VALUE);
    Finally done{[&]{FindClose(h);}};
    do {
        require(!stopped());
        if(progress)progress->checkCancelled();
        wstring child=fd.cFileName;
        if (child==L"." || child==L"..") continue;
        require(!(fd.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT),
            tr(L"文件夹包含链接，已取消打包。",L"Cannot pack folders containing links."));
        bool isDir=(fd.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
        appendEntry(entries,prefix,utf8(child),isDir);
    } while (FindNextFileW(h,&fd));
    require(GetLastError()==ERROR_NO_MORE_FILES);
}
InputFile openEntry(const Folder& folder, Entry& e) {
    Handle file(CreateFileW(folder.pathFor(e).c_str(),e.directory?FILE_READ_ATTRIBUTES:GENERIC_READ,FILE_SHARE_READ,
        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|(e.directory?FILE_FLAG_BACKUP_SEMANTICS:FILE_FLAG_SEQUENTIAL_SCAN),nullptr));
    BY_HANDLE_FILE_INFORMATION f{};
    require(file && GetFileInformationByHandle(file,&f) && !(f.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)
        && bool(f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)==e.directory);
    FILETIME local{};
    WORD date=33,time=0;
    FileTimeToLocalFileTime(&f.ftLastWriteTime,&local);
    FileTimeToDosDateTime(&local,&date,&time);
    e.timestamp=(DWORD(date)<<16)|time;
    e.size=e.directory?0:(uint64_t(f.nFileSizeHigh)<<32)|f.nFileSizeLow;
    e.modified=(uint64_t(f.ftLastWriteTime.dwHighDateTime)<<32)|f.ftLastWriteTime.dwLowDateTime;
    return file;
}

void verifyEntry(InputFile& file,const Entry& e) {
    BY_HANDLE_FILE_INFORMATION f{};
    require(GetFileInformationByHandle(file,&f)&&
        ((uint64_t(f.nFileSizeHigh)<<32)|f.nFileSizeLow)==e.size&&
        ((uint64_t(f.ftLastWriteTime.dwHighDateTime)<<32)|f.ftLastWriteTime.dwLowDateTime)==e.modified,
        tr(L"文件在打包期间发生了变化。",L"A file changed while packing."));
}

size_t readEntry(InputFile& file, unsigned char* data, size_t size) {
    DWORD n=0;
    require(ReadFile(file,data,DWORD(size),&n,nullptr));
    return n;
}
} // namespace tn
