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
    Handle signals[2]{Handle(CreateEventW(nullptr,TRUE,FALSE,nullptr)),Handle(CreateEventW(nullptr,TRUE,FALSE,nullptr))};
    void sync(){
        for(size_t lane=0;lane<2;++lane){
            if(jobs.empty(lane))ResetEvent(signals[lane]);else SetEvent(signals[lane]);
        }
    }
public:
    HANDLE ready(bool text=false)const{return signals[text];}
    void push(Job job);
    void finish(bool text=false);
    bool pop(Job& job,bool text=false);
};
} // namespace tn
