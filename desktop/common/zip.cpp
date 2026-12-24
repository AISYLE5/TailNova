// SPDX-License-Identifier: BSD-3-Clause
#include "zip.hpp"
#include "progress.hpp"
#include <algorithm>
#include <bit>
#include <zlib.h>

namespace tn {
namespace {
static_assert(std::endian::native == std::endian::little);
// Data-descriptor ZIP writer: forward-only, with ZIP64 when sizes, offsets or
// the entry count require it. All fields are little endian.
struct Sink {
    OutputPipe fd;
    uint64_t pos = 0;
    string buf;
    explicit Sink(OutputPipe descriptor) : fd(descriptor) {}
    void u16(uint16_t v) { buf.append(reinterpret_cast<const char*>(&v), 2); }
    void u32(uint32_t v) { buf.append(reinterpret_cast<const char*>(&v), 4); }
    void u64(uint64_t v) { buf.append(reinterpret_cast<const char*>(&v), 8); }
    void push(const void* p, size_t n) {
        writeAll(fd, p, n);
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
        u16(e.directory ? 0 : 8);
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
} // namespace

void appendEntry(vector<Entry>& entries, const string& prefix, const string& child, bool directory) {
    require(!child.empty() && child != "." && child != ".." && child.find_first_of("/\\") == string::npos,
            tr(TN_TEXT("文件名包含不支持的路径分隔符。"), TN_TEXT("Unsupported separator in filename.")));
    string name = prefix + child;
    if (directory) name += '/';
    require(name.size() <= UINT16_MAX, tr(TN_TEXT("文件路径过长，无法打包。"), TN_TEXT("A path is too long to pack.")));
    entries.push_back({std::move(name), directory});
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
    auto checkCancel=[&]{
        require(!stopped(),tr(TN_TEXT("操作已取消。"),TN_TEXT("Cancelled.")));
        if(progress)progress->checkCancelled();
    };
    checkCancel();
    vector<Entry> entries;
    appendEntry(entries, "", utf8(name.substr(0, name.size() - 4)), true);
    for (size_t i = 0; i < entries.size(); ++i) {
        if (!entries[i].directory) continue;
        checkCancel();
        // Appending children can reallocate the vector.
        auto prefix = entries[i].name;
        enumerateChildren(pathFor(entries[i]), prefix, entries,progress);
    }
    Sink out{fd};
    z_stream z{};
    require(deflateInit2(&z, 1, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK,
            tr(TN_TEXT("无法初始化压缩器。"), TN_TEXT("Cannot initialize compression.")));
    Finally done{[&] { deflateEnd(&z); }};
    vector<unsigned char> input(65536), buffer(65536);
    for (auto& e : entries) {
        checkCancel();
        auto file = openEntry(*this, e);
        e.offset = out.pos;
        e.crc = 0;
        e.compressed = 0;
        e.large = e.size >= 0xf0000000ULL;
        out.entry(e, false);
        if (e.directory) continue;
        require(deflateReset(&z) == Z_OK, tr(TN_TEXT("无法压缩文件夹。"), TN_TEXT("Cannot compress the folder.")));
        uint64_t begin = out.pos, total = 0;
        for (;;) {
            checkCancel();
            size_t count = readEntry(file, input.data(), input.size());
            total += uint64_t(count);
            require(total <= e.size, tr(TN_TEXT("文件在打包期间发生了变化。"), TN_TEXT("A file changed while packing.")));
            e.crc = uint32_t(crc32(e.crc, input.data(), uInt(count)));
            z.next_in = input.data();
            z.avail_in = uInt(count);
            int rc;
            do {
                z.next_out = buffer.data();
                z.avail_out = uInt(buffer.size());
                rc = deflate(&z, count ? Z_NO_FLUSH : Z_FINISH);
                require(rc == Z_OK || rc == Z_STREAM_END, tr(TN_TEXT("无法压缩文件夹。"), TN_TEXT("Cannot compress the folder.")));
                out.push(buffer.data(), buffer.size() - z.avail_out);
            } while (z.avail_in || (!count && rc != Z_STREAM_END));
            if (!count) break;
        }
        require(total == e.size, tr(TN_TEXT("文件在打包期间发生了变化。"), TN_TEXT("A file changed while packing.")));
        e.compressed = out.pos - begin;
        out.u32(0x08074b50);
        out.u32(e.crc);
        if (e.large) {
            out.u64(e.compressed);
            out.u64(e.size);
        } else {
            out.u32(uint32_t(e.compressed));
            out.u32(uint32_t(e.size));
        }
        out.flush();
    }
    auto start = out.pos;
    for (const auto& e : entries){checkCancel();out.entry(e,true);}
    checkCancel();
    out.finish(entries.size(), start);
}
} // namespace tn
