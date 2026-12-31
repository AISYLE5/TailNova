// SPDX-License-Identifier: BSD-3-Clause
#include "zip.hpp"
#include "progress.hpp"
#include <algorithm>
#include <bit>
#include "files.hpp"
#include <zlib.h>

namespace tn {
namespace {
static_assert(std::endian::native == std::endian::little);
// Data-descriptor ZIP writer: forward-only, with ZIP64 when sizes, offsets or
// the entry count require it. All fields are little endian.
struct Sink {
    const std::function<void(string_view)>& write;
    uint64_t pos = 0;
    string buf;
    explicit Sink(const std::function<void(string_view)>& sink) : write(sink) {}
    void u16(uint16_t v) { buf.append(reinterpret_cast<const char*>(&v), 2); }
    void u32(uint32_t v) { buf.append(reinterpret_cast<const char*>(&v), 4); }
    void u64(uint64_t v) { buf.append(reinterpret_cast<const char*>(&v), 8); }
    void push(const void* p, size_t n) {
        if(n)write({static_cast<const char*>(p),n});
        pos += n;
    }
    void flush() {
        if (!buf.empty()) push(buf.data(), buf.size());
        buf.clear();
    }
    void entry(const Entry& e, bool central) {
        bool offset = central && e.offset >= UINT32_MAX;
        uint16_t extra = (e.large ? 16 : 0) + (offset ? 8 : 0);
        if (central) {
            u32(0x02014b50);
            u16(45);
        } else {
            u32(0x04034b50);
        }
        u16(extra ? 45 : 20);
        u16(e.directory ? 0x800 : 0x808);
        u16(e.method);
        u32(e.timestamp);
        u32(e.crc);
        u32(e.large ? UINT32_MAX : uint32_t(e.compressed));
        u32(e.large ? UINT32_MAX : central ? uint32_t(e.size) : 0);
        u16(uint16_t(e.name.size()));
        u16(uint16_t(extra ? extra + 4 : 0));
        if (central) {
            u16(0);
            u16(0);
            u16(0);
            u32(e.directory ? 16 : 0);
            u32(offset ? UINT32_MAX : uint32_t(e.offset));
        }
        buf += e.name;
        if (extra) {
            u16(1);
            u16(extra);
            if (e.large) {
                u64(e.size);
                u64(e.compressed);
            }
            if (offset) u64(e.offset);
        }
        flush();
    }
    void finish(uint64_t count, uint64_t start) {
        auto length = pos - start;
        if (count >= 65535 || length >= UINT32_MAX || start >= UINT32_MAX) {
            u32(0x06064b50);
            u64(44);
            u16(45);
            u16(45);
            u32(0);
            u32(0);
            u64(count);
            u64(count);
            u64(length);
            u64(start);
            u32(0x07064b50);
            u32(0);
            u64(pos);
            u32(1);
        }
        u32(0x06054b50);
        u32(0);
        u16(uint16_t(std::min<uint64_t>(65535, count)));
        u16(uint16_t(std::min<uint64_t>(65535, count)));
        u32(uint32_t(std::min<uint64_t>(UINT32_MAX, length)));
        u32(uint32_t(std::min<uint64_t>(UINT32_MAX, start)));
        u16(0);
        flush();
    }
};
// These formats are already compressed; a small header is not representative
// of the remaining stream. STORE avoids both compression work and expansion.
bool precompressed(string_view name) {
    auto dot=name.find_last_of('.');
    if(dot==name.npos)return false;
    string ext(name.substr(dot+1));
    for(auto& c:ext)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
    constexpr string_view types[]={"zip","gz","bz2","xz","zst","7z","rar","apk","deb","jar","docx","xlsx","pptx",
        "png","jpg","jpeg","webp","avif","heic","gif","mp3","aac","flac","ogg","opus","m4a","mp4","m4v","mkv","webm","mov"};
    return std::find(std::begin(types),std::end(types),ext)!=std::end(types);
}
} // namespace

void appendEntry(vector<Entry>& entries, size_t& pathBytes, const string& prefix, const string& child, bool directory) {
    require(validTaildropName(child),
            tr(TN_TEXT("文件名包含不支持的路径分隔符。"), TN_TEXT("Unsupported separator in filename.")));
    const size_t length=prefix.size()+child.size()+size_t(directory);
    require(length<=UINT16_MAX,tr(TN_TEXT("文件路径过长，无法打包。"),TN_TEXT("A path is too long to pack.")));
    constexpr size_t budget=32*1024*1024;
    require(entries.size()<100000 && pathBytes<=budget-length,
            tr(TN_TEXT("文件夹超过 10 万项或路径总长超过 32 MiB，请分批发送。"),
               TN_TEXT("Folder exceeds 100,000 entries or 32 MiB of paths. Send smaller batches.")));
    pathBytes+=length;
    string name = prefix + child;
    if (directory) name += '/';
    Entry e{};e.name=std::move(name);e.directory=directory;entries.push_back(std::move(e));
}

NativeString Folder::pathFor(const Entry& entry) const {
    auto path = parent + nativeString(entry.name);
    if (entry.directory) path.pop_back();
#ifdef _WIN32
    std::replace(path.begin(), path.end(), L'/', L'\\');
#endif
    return path;
}

void Folder::writeTo(OutputPipe fd,SendProgress* progress) const {
    writeTo([&](string_view bytes){writeAll(fd,bytes.data(),bytes.size());},progress);
}

void Folder::writeTo(const std::function<void(string_view)>& sink,SendProgress* progress,const std::function<void()>& check) const {
    auto checkCancel=[&]{
        require(!stopped(),tr(TN_TEXT("操作已取消。"),TN_TEXT("Cancelled.")));
        if(progress)progress->checkCancelled();
        if(check)check();
    };
    checkCancel();
    vector<Entry> entries;
    size_t pathBytes=0;
    appendEntry(entries,pathBytes, "", utf8(name.substr(0, name.size() - 4)), true);
    entries.front().stamp=rootStamp;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (!entries[i].directory) continue;
        checkCancel();
        // Appending children can reallocate the vector.
        auto dir=entries[i];
        enumerateChildren(*this,dir,entries,pathBytes,checkCancel);
    }
    Sink out{sink};
    z_stream z{};
    bool initialized=false;
    Finally done{[&] { if(initialized)deflateEnd(&z); }};
    auto beginCompression=[&]{
        if(!initialized){
            require(deflateInit2(&z,1,Z_DEFLATED,-15,8,Z_DEFAULT_STRATEGY)==Z_OK,
                tr(TN_TEXT("无法初始化压缩器。"),TN_TEXT("Cannot initialize compression.")));
            initialized=true;
        }else require(deflateReset(&z)==Z_OK);
    };
    vector<unsigned char> input(65536), buffer(65536);
    for(auto& e:entries){
        checkCancel();
        auto file=openEntry(*this,e);
        e.offset=out.pos;
        e.crc=0;e.compressed=0;e.large=e.size>=0xf0000000ULL;
        if(e.directory){out.entry(e,false);continue;}
        // Read the bounded first sample from the same open file handle; never
        // reread or spool it. If the sample saves space, its DEFLATE output is
        // reused and compression continues in the same zlib stream.
        size_t count=0;
        const size_t sample=std::min<uint64_t>(32768,e.size);
        while(count<sample){
            auto n=readEntry(file,input.data()+count,sample-count);
            require(n!=0,tr(TN_TEXT("文件在打包期间发生了变化。"), TN_TEXT("A file changed while packing.")));
            count+=n;checkCancel();
        }
        size_t initialCompressed=0;
        bool finished=false;
        if(count&&!precompressed(e.name)){
            beginCompression();
            z.next_in=input.data();z.avail_in=uInt(count);
            z.next_out=buffer.data();z.avail_out=uInt(buffer.size());
            finished=count==e.size;
            const int rc=deflate(&z,finished?Z_FINISH:Z_SYNC_FLUSH);
            require(z.avail_in==0&&z.avail_out&&rc==(finished?Z_STREAM_END:Z_OK));
            initialCompressed=buffer.size()-z.avail_out;
            // Require a meaningful saving; even a small percentage matters
            // when extrapolated to a large file. Very small files may expand.
            if(initialCompressed*100<=count*97)e.method=8;
        }
        out.entry(e,false);
        uint64_t begin=out.pos,total=count;
        e.crc=uint32_t(crc32(0,input.data(),uInt(count)));
        checkCancel();
        if(e.method==8)out.push(buffer.data(),initialCompressed);
        else out.push(input.data(),count);
        for(;;){
            checkCancel();
            count=readEntry(file,input.data(),input.size());
            total+=uint64_t(count);
            require(total<=e.size,tr(TN_TEXT("文件在打包期间发生了变化。"),TN_TEXT("A file changed while packing.")));
            if(!count&&e.method==8&&finished)break;
            e.crc=uint32_t(crc32(e.crc,input.data(),uInt(count)));
            if(e.method==0)out.push(input.data(),count);
            else {
                z.next_in=input.data();z.avail_in=uInt(count);
                int rc;
                do{
                    checkCancel();
                    z.next_out=buffer.data();z.avail_out=uInt(buffer.size());
                    rc=deflate(&z,count?Z_NO_FLUSH:Z_FINISH);
                    require(rc==Z_OK||rc==Z_STREAM_END,tr(TN_TEXT("无法压缩文件夹。"),TN_TEXT("Cannot compress the folder.")));
                    out.push(buffer.data(),buffer.size()-z.avail_out);
                }while(z.avail_in||(!count&&rc!=Z_STREAM_END));
            }
            if(!count)break;
        }
        require(total==e.size,tr(TN_TEXT("文件在打包期间发生了变化。"),TN_TEXT("A file changed while packing.")));
        verifyEntry(file,e);
        e.compressed=out.pos-begin;
        out.u32(0x08074b50);
        out.u32(e.crc);
        if(e.large){out.u64(e.compressed);out.u64(e.size);}
        else {out.u32(uint32_t(e.compressed));out.u32(uint32_t(e.size));}
        out.flush();
    }
    auto start = out.pos;
    for (const auto& e : entries){checkCancel();out.entry(e,true);}
    checkCancel();
    out.finish(entries.size(), start);
}
} // namespace tn
