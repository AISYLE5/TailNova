// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/protocol.hpp"

namespace tn {
using ClipboardSink=void(*)(HWND,const wstring&);
struct ClipboardListener {
    Handle changes{CreateEventW(nullptr,FALSE,TRUE,nullptr)};
    Handle incoming{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    Handle client;
    HANDLE subscription=nullptr;
    SOCKET server=INVALID_SOCKET;
    Adapter local;
    Backend backend=Backend::Unavailable;
    ULONGLONG retry=0;
    explicit ClipboardListener(std::function<bool()> available);
    std::function<bool()> available;
    std::shared_ptr<DeferredClipboard> pending=std::make_shared<DeferredClipboard>();
    ~ClipboardListener();
    DWORD timeout() const;
    HANDLE ready() const { return client?client.h:incoming.h; }
    void dispatch(bool rebind,HWND owner,ClipboardSink sink);
};
} // namespace tn
