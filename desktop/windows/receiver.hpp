// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/protocol.hpp"
#include <atomic>
#include <map>

namespace tn {
struct Socket;
using ClipboardSink=void(*)(HWND,const wstring&);
struct ClipboardListener {
    Handle changes{CreateEventW(nullptr,FALSE,TRUE,nullptr)};
    Handle incoming{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    Handle client; // deferred clipboard write
    std::shared_ptr<Handle> completed=std::make_shared<Handle>(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    struct Receive {std::shared_ptr<Socket> socket;Handle thread;std::shared_ptr<std::atomic_bool> finished;string remote;};
    std::map<SOCKET,Receive> clients;
    std::shared_ptr<std::mutex> commitLock=std::make_shared<std::mutex>();
    std::shared_ptr<std::atomic_uint64_t> generation=std::make_shared<std::atomic_uint64_t>(0);
    HANDLE subscription=nullptr;
    SOCKET server=INVALID_SOCKET;
    Adapter local;
    Backend backend=Backend::Unavailable;
    ULONGLONG retry=0;
    DWORD retryDelay=1000;
    void deferRetry();
    void clearRetry(){retry=0;retryDelay=1000;}
    explicit ClipboardListener(std::function<bool()> available);
    std::function<bool()> available;
    std::shared_ptr<DeferredClipboard> pending=std::make_shared<DeferredClipboard>();
    ~ClipboardListener();
    DWORD timeout() const;
    HANDLE ready() const {return clients.size()<clipboardClientLimit?incoming.h:nullptr;}
    HANDLE completion() const {return completed->h;}
    void reap();
    void interrupt();
    void dispatch(bool rebind,HWND owner,ClipboardSink sink);
};
} // namespace tn
