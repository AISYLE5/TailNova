// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include "../common/jobs.hpp"

namespace tn {
Job captureClipboardJob(string destination,ClipboardObject getClipboard=OleGetClipboard);
class SendQueue {
    SRWLOCK lock=SRWLOCK_INIT;
    Jobs jobs;
public:
    Handle ready{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    void push(Job job) {
        AcquireSRWLockExclusive(&lock);
        Finally unlock{[&]{ReleaseSRWLockExclusive(&lock);}};
        require(ready);
        bool wake=jobs.empty();
        jobs.push(std::move(job));
        if (wake) SetEvent(ready);
    }
    void finish() {
        AcquireSRWLockExclusive(&lock);
        jobs.finish();
        ReleaseSRWLockExclusive(&lock);
    }
    bool pop(Job& job) {
        AcquireSRWLockExclusive(&lock);
        Finally unlock{[&]{ReleaseSRWLockExclusive(&lock);}};
        if (!jobs.pop(job)) return false;
        if (jobs.empty()) ResetEvent(ready);
        return true;
    }
};
}
