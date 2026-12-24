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

struct Entry {
    string name;
    bool directory;
    uint32_t timestamp = 0, crc = 0;
    uint64_t size = 0, compressed = 0, offset = 0, modified = 0, changed = 0;
    bool large = false;
    uint16_t method = 0; // ZIP STORE or DEFLATE
};

std::pair<NativeString, bool> inspectPath(const NativeString& raw);
struct Folder {
    NativeString name, parent;
    explicit Folder(const NativeString& absolutePath);
    NativeString pathFor(const Entry&) const;
    void writeTo(OutputPipe pipe,SendProgress* progress=nullptr) const;
    void writeTo(const std::function<void(string_view)>& sink,SendProgress* progress=nullptr) const;
};

void enumerateChildren(const NativeString& dir, const string& prefix, vector<Entry>& entries,SendProgress* progress=nullptr);
void appendEntry(vector<Entry>& entries, const string& prefix, const string& child, bool directory);
InputFile openEntry(const Folder& folder, Entry& entry);
size_t readEntry(InputFile& file, unsigned char* data, size_t size);
void verifyEntry(InputFile& file,const Entry& entry);
} // namespace tn
