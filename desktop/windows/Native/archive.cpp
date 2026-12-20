// SPDX-License-Identifier: BSD-3-Clause
#include "archive.hpp"
#include <shlwapi.h>
#include <zlib.h>

namespace tb {
wstring absolute(const wstring& path) {
    require(!path.empty() && path.find_first_of(L"\"*?")==wstring::npos);
    wstring resolved(32768,0);
    DWORD size=GetFullPathNameW(path.c_str(),resolved.size(),resolved.data(),nullptr);
    require(size && size<resolved.size());
    resolved.resize(size);
    while (resolved.size()>3 && resolved.back()==L'\\') resolved.pop_back();
    require(!resolved.starts_with(L"\\\\.\\") && resolved.find(L':',2)==wstring::npos);
    return resolved;
}
DWORD attributes(const wstring& p) {
    auto a=GetFileAttributesW(p.c_str());
    require(a!=INVALID_FILE_ATTRIBUTES);
    require(!(a&FILE_ATTRIBUTE_REPARSE_POINT),tr(L"无法发送链接或重解析点。",L"Links and reparse points are unsupported."));
    return a;
}
Folder::Folder(wstring path) {
    path=absolute(path);
    require(!PathIsRootW(path.c_str()) && !PathIsUNCServerW(path.c_str()) && !PathIsUNCServerShareW(path.c_str()),
        tr(L"请选择具体文件夹，不能发送整个驱动器或共享根目录。",L"Select a folder below the drive or share root."));
    auto root=path.substr(path.rfind(L'\\')+1);
    name=root+L".zip";
    parent=path.substr(0,path.size()-root.size());
}
wstring Folder::pathFor(const Entry& entry) const {
    auto path=parent+wide(entry.name);
    if (entry.directory) path.pop_back();
    std::replace(path.begin(),path.end(),L'/',L'\\');
    return path;
}
namespace {
vector<Folder::Entry> enumerate(const Folder& folder) {
    vector<Folder::Entry> entries;
    entries.push_back({utf8(folder.name.substr(0,folder.name.size()-4))+"/",true});
    for (size_t i=0;i<entries.size();++i) {
        if (!entries[i].directory) continue;
        auto dir=folder.pathFor(entries[i]);
        auto prefix=entries[i].name;
        require(!stopped() && (attributes(dir)&FILE_ATTRIBUTE_DIRECTORY));
        WIN32_FIND_DATAW fd{};
        auto h=FindFirstFileW((dir+L"\\*").c_str(),&fd);
        if (h==INVALID_HANDLE_VALUE && GetLastError()==ERROR_FILE_NOT_FOUND) continue;
        require(h!=INVALID_HANDLE_VALUE);
        Finally done{[&]{FindClose(h);}};
        do {
            require(!stopped());
            wstring child=fd.cFileName;
            if (child==L"." || child==L"..") continue;
            require(!(fd.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT),
                tr(L"文件夹包含链接，已取消打包。",L"Cannot pack folders containing links."));
            bool isDir=(fd.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
            string entry=prefix+utf8(child)+(isDir?"/":"");
            require(entry.size()<=65535);
            entries.push_back({std::move(entry),isDir});
        } while (FindNextFileW(h,&fd));
        require(GetLastError()==ERROR_NO_MORE_FILES);
    }
    return entries;
}
// ZIP data descriptors keep the pipe forward-only. ZIP64 is used for large
// entries, offsets and central directories. All integers are little endian.
struct Sink {
    HANDLE pipe;
    uint64_t pos=0;
    string buf;
    void u16(uint16_t v) { buf.append((char*)&v,2); }
    void u32(uint32_t v) { buf.append((char*)&v,4); }
    void u64(uint64_t v) { buf.append((char*)&v,8); }
    void push(const void* p,size_t n) { writeAll(pipe,p,n); pos+=n; }
    void flush() { push(buf.data(),buf.size()); buf.clear(); }
    void entry(Folder::Entry& e,bool central) {
        bool offset=central && e.offset>=UINT32_MAX;
        unsigned extra=(e.large?16:0)+(offset?8:0);
        if (central) { u32(0x02014b50); u16(45); } else u32(0x04034b50);
        u16(extra?45:20);
        u16(e.directory?0x800:0x808);
        u16(e.directory?0:8);
        u32(e.timestamp); u32(e.crc);
        u32(e.large?UINT32_MAX:e.compressed);
        u32(e.large?UINT32_MAX:central?e.size:0);
        u16(e.name.size()); u16(extra?extra+4:0);
        if (central) {
            u16(0); u16(0); u16(0); u32(e.directory?16:0);
            u32(offset?UINT32_MAX:e.offset);
        }
        buf+=e.name;
        if (extra) {
            u16(1); u16(extra);
            if (e.large) { u64(e.size); u64(e.compressed); }
            if (offset) u64(e.offset);
        }
        flush();
    }
    void finish(uint64_t count,uint64_t start) {
        auto length=pos-start;
        if (count>=65535 || length>=UINT32_MAX || start>=UINT32_MAX) {
            u32(0x06064b50); u64(44); u16(45); u16(45); u32(0); u32(0);
            u64(count); u64(count); u64(length); u64(start);
            u32(0x07064b50); u32(0); u64(pos); u32(1);
        }
        u32(0x06054b50); u32(0);
        u16(std::min<uint64_t>(65535,count)); u16(std::min<uint64_t>(65535,count));
        u32(std::min<uint64_t>(UINT32_MAX,length)); u32(std::min<uint64_t>(UINT32_MAX,start));
        u16(0); flush();
    }
};
}
void Folder::write(HANDLE pipe) {
    auto entries=enumerate(*this);
    Sink out{pipe};
    z_stream z{};
    require(deflateInit2(&z,1,Z_DEFLATED,-15,8,Z_DEFAULT_STRATEGY)==Z_OK);
    Finally done{[&]{deflateEnd(&z);}};
    vector<BYTE> in(65536),buffer(65536);
    for (auto& e:entries) {
        require(!stopped());
        Handle file(CreateFileW(pathFor(e).c_str(),e.directory?FILE_READ_ATTRIBUTES:GENERIC_READ,FILE_SHARE_READ,
            nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|(e.directory?FILE_FLAG_BACKUP_SEMANTICS:FILE_FLAG_SEQUENTIAL_SCAN),nullptr));
        BY_HANDLE_FILE_INFORMATION f{};
        require(file && GetFileInformationByHandle(file,&f) && !(f.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)
            && bool(f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)==e.directory);
        FILETIME local{};
        WORD date=33,time=0;
        FileTimeToLocalFileTime(&f.ftLastWriteTime,&local);
        FileTimeToDosDateTime(&local,&date,&time);
        e.timestamp=(DWORD(date)<<16)|time;
        e.offset=out.pos;
        e.crc=0; e.compressed=0;
        e.size=e.directory?0:(uint64_t(f.nFileSizeHigh)<<32)|f.nFileSizeLow;
        e.large=e.size>=0xf0000000;
        out.entry(e,false);
        if (e.directory) continue;
        require(deflateReset(&z)==Z_OK);
        uint64_t begin=out.pos,total=0;
        for (;;) {
            DWORD n=0;
            require(!stopped() && ReadFile(file,in.data(),in.size(),&n,nullptr));
            total+=n;
            e.crc=crc32(e.crc,in.data(),n);
            z.next_in=in.data(); z.avail_in=n;
            int rc;
            do {
                z.next_out=buffer.data(); z.avail_out=buffer.size();
                rc=deflate(&z,n?Z_NO_FLUSH:Z_FINISH);
                require(rc==Z_OK || rc==Z_STREAM_END);
                out.push(buffer.data(),buffer.size()-z.avail_out);
            } while (z.avail_in || (!n && rc!=Z_STREAM_END));
            if (!n) break;
        }
        require(total==e.size);
        e.compressed=out.pos-begin;
        out.u32(0x08074b50); out.u32(e.crc);
        if (e.large) { out.u64(e.compressed); out.u64(e.size); }
        else { out.u32(e.compressed); out.u32(e.size); }
        out.flush();
    }
    auto start=out.pos;
    for (auto& e:entries) out.entry(e,true);
    out.finish(entries.size(),start);
}
}
