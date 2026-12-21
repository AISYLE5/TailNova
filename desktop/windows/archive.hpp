// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
namespace tn {
struct Folder {
    struct Entry {
        string name;
        bool directory;
        DWORD timestamp=0,crc=0;
        uint64_t size=0,compressed=0,offset=0;
        bool large=false;
    };
    wstring name;
    wstring parent;
    wstring pathFor(const Entry&) const;
    explicit Folder(wstring);
    void write(HANDLE);
};
wstring absolute(const wstring&);
DWORD attributes(const wstring&);
}
