// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <deque>

namespace tb {
enum class SendMode { PickIfNeeded, ClipboardButton, ClipboardHotkey };
struct Job {
    Payload item;
    string destination;
    SendMode mode=SendMode::PickIfNeeded;
};
inline void requireDefaultDevice(const string& destination) {
    require(!destination.empty(),tr(L"请先在 TailBridge 设置中选择默认发送设备。",
        L"Choose a default send device in TailBridge settings first."));
}
Job captureClipboardJob(SendMode mode,string destination,ClipboardObject getClipboard=OleGetClipboard);

// The hotkey gets exactly one attempt to its configured default. It must not
// enter either of the interactive paths, even when the default is unavailable.
template<class Deliver,class Confirm,class Pick>
void routeJob(Job& job,Deliver deliver,Confirm confirm,Pick pick) {
    if (job.mode==SendMode::ClipboardHotkey) {
        requireDefaultDevice(job.destination);
        require(deliver(job.destination),tr(L"默认发送设备不在线或不可用。请检查连接或更改默认设备。",
            L"The default send device is offline or unavailable. Check the connection or change the default."));
        return;
    }
    if (!job.destination.empty()) {
        if (job.mode==SendMode::ClipboardButton) {
            if (auto accepted=confirm(job.destination)) {
                if (!*accepted || deliver(job.destination)) return;
            }
        } else if (deliver(job.destination)) return;
        job.item.defaultUnavailable=true;
    }
    auto key=pick(job.item);
    if (!key.empty()) require(deliver(key));
}
class SendQueue {
    SRWLOCK lock=SRWLOCK_INIT;
    std::deque<Job> pending;
    size_t bytes=0,active=0;
public:
    Handle ready{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    void push(Job job) {
        size_t size=job.item.bytes();
        AcquireSRWLockExclusive(&lock);
        Finally unlock{[&]{ReleaseSRWLockExclusive(&lock);}};
        require(ready && pending.size()+(active!=0)<32 && size<=128*1024*1024-bytes,
            tr(L"发送队列已满，请稍后再试。",L"Send queue full. Try again later."));
        pending.push_back(std::move(job));
        bytes+=size;
        if (pending.size()==1) SetEvent(ready);
    }
    void finish() {
        AcquireSRWLockExclusive(&lock);
        bytes-=std::exchange(active,0);
        ReleaseSRWLockExclusive(&lock);
    }
    bool pop(Job& job) {
        AcquireSRWLockExclusive(&lock);
        Finally unlock{[&]{ReleaseSRWLockExclusive(&lock);}};
        require(!active);
        if (pending.empty()) return false;
        job=std::move(pending.front());
        active=job.item.bytes();
        pending.pop_front();
        if (pending.empty()) ResetEvent(ready);
        return true;
    }
};
}
