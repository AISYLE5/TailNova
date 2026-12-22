// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"

namespace tn {
using ClipboardSink=void(*)(HWND,const wstring&);
struct ClipboardListener {
    Handle changes{CreateEventW(nullptr,FALSE,TRUE,nullptr)};
    Handle incoming{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    Handle client;
    HANDLE subscription=nullptr;
    SOCKET server=INVALID_SOCKET;
    Adapter local;
    ULONGLONG retry=0;
    ClipboardListener();
    ~ClipboardListener();
    DWORD timeout() const;
    HANDLE ready() const { return client?client.h:incoming.h; }
    void dispatch(bool rebind,HWND owner,ClipboardSink sink);
};
} // namespace tn
