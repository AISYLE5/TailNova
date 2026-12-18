// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <deque>

namespace tb {
struct Job {
    Payload item;
    string destination;
};
class SendQueue {
    SRWLOCK lock=SRWLOCK_INIT;
    std::deque<Job> pending;
    size_t bytes=0;
public:
    Handle ready{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    void push(Job job) {
        size_t size=job.item.bytes();
        AcquireSRWLockExclusive(&lock);
        Finally unlock{[&]{ReleaseSRWLockExclusive(&lock);}};
        require(ready && pending.size()<32 && bytes+size<=128*1024*1024,
            tr(L"发送队列已满，请稍后再试。",L"Send queue full. Try again later."));
        pending.push_back(std::move(job));
        bytes+=size;
        SetEvent(ready);
    }
    bool pop(Job& job) {
        AcquireSRWLockExclusive(&lock);
        Finally unlock{[&]{ReleaseSRWLockExclusive(&lock);}};
        if (pending.empty()) return false;
        job=std::move(pending.front());
        bytes-=job.item.bytes();
        pending.pop_front();
        return true;
    }
};
}
