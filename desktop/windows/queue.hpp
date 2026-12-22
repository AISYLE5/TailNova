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
    void push(Job job);
    void finish();
    bool pop(Job& job);
};
} // namespace tn
