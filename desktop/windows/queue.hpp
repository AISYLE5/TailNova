// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include "../common/jobs.hpp"

namespace tn {
Payload captureClipboardPayload(ClipboardObject getClipboard=OleGetClipboard);
// A cancelled picker discards the snapshot. Never re-read the clipboard here.
template<class Choose,class Submit> bool routeSnapshot(Payload item,Choose choose,Submit submit) {
    auto key=choose();
    if (key.empty()) return false;
    submit(Job{std::move(item),std::move(key)});
    return true;
}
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
