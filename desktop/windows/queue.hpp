// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include "../common/jobs.hpp"

namespace tn {
Payload captureClipboardPayload(ClipboardObject getClipboard=OleGetClipboard);
Payload captureClipboardBounded();
int clipboardCaptureChild();
// Capture precedes the temporary selector; selecting a device does not
// reopen the clipboard. Checked mode uses only the saved keys.
template<class Choose,class Create>
std::optional<Job> selectRecipientJob(Payload item,SendMode mode,PeerKeys keys,Choose&& choose,Create&& create){
    if(mode==SendMode::ChooseEachTime){
        auto key=choose();
        if(key.empty())return {};
        keys={std::move(key)};
    }
    if(keys.empty())return {};
    return makeRecipientJob(std::move(item),keys,std::forward<Create>(create));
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
