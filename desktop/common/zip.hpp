// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <functional>

namespace tn {
#ifdef _WIN32
using OutputPipe = HANDLE;
using InputFile = Handle;
#else
using OutputPipe = int;
using InputFile = Fd;
void writeAll(int fd, const void* data, size_t size);
#endif

struct FileStamp {
    uint64_t volume=0,id=0,size=0,modified=0,changed=0;
    bool directory=false;
    uint64_t idHigh=0; // full Windows FILE_ID_INFO, zero for POSIX or 64-bit identities
    bool operator==(const FileStamp&) const=default;
    bool sameID(const FileStamp& other) const {return volume==other.volume&&id==other.id&&idHigh==other.idHigh&&directory==other.directory;}
    // Rename may change ctime, so publication/recovery compares identity, size and mtime.
    bool sameContent(const FileStamp& other) const {return sameID(other)&&size==other.size&&modified==other.modified;}
};
FileStamp fileStamp(InputFile& file);
InputFile openAnchored(const NativeString& path,bool directory);
#ifdef _WIN32
vector<InputFile> anchorDirectoryTree(const NativeString& path);
#endif
// A private anonymous/delete-on-close spool holds one prepared file, not a persistent cache.
InputFile createSpool();
void spoolWrite(InputFile& file,string_view bytes);
void seekInput(InputFile& file,uint64_t offset);

struct Entry {
    string name;
    bool directory;
    uint32_t timestamp = 0, crc = 0;
    uint64_t size = 0, compressed = 0, offset = 0, modified = 0, changed = 0;
    FileStamp stamp;
    bool large = false;
    uint16_t method = 0; // ZIP STORE or DEFLATE
};

std::pair<NativeString, bool> inspectPath(const NativeString& raw);
struct Folder {
    NativeString name, parent, root;
    vector<InputFile> anchors;
    FileStamp rootStamp;
    explicit Folder(const NativeString& absolutePath);
    NativeString pathFor(const Entry&) const;
    void writeTo(OutputPipe pipe,SendProgress* progress=nullptr) const;
    void writeTo(const std::function<void(string_view)>& sink,SendProgress* progress=nullptr,
                 const std::function<void()>& check={}) const;
};

void enumerateChildren(const Folder& folder, const Entry& directory, vector<Entry>& entries, size_t& pathBytes,const std::function<void()>& check);
void appendEntry(vector<Entry>& entries, size_t& pathBytes, const string& prefix, const string& child, bool directory);
InputFile openEntry(const Folder& folder, Entry& entry);
string portableNameKey(string_view name);
size_t readEntry(InputFile& file, unsigned char* data, size_t size);
void verifyEntry(InputFile& file,const Entry& entry);
} // namespace tn
