// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include "progress.hpp"
#include <deque>

namespace tn {
struct Job {
    Payload item;
    string destination;
    std::shared_ptr<SendProgress> progress;

    void deliver() const {
        if(progress)progress->preparing();
        try{
            require(!destination.empty(), tr(TN_TEXT("请先选择默认发送设备。"),
                                             TN_TEXT("Choose a default send device first.")));
            bool sent = !item.text.empty() && item.paths.empty() && item.png.empty()
                      ? sendText(destination, item.text,progress.get()) : sendFiles(item, destination,progress);
            require(sent, tr(TN_TEXT("默认发送设备不在线或不可用。请检查连接或更改默认设备。"),
                             TN_TEXT("The default device is unavailable. Check the connection or select another device.")));
            if(progress)progress->complete();
        }catch(const Error& e){
            if(progress)progress->fail(e.hasMessage()?NativeString(e.why):NativeString(tr(TN_TEXT("未完成发送，请检查连接。"),TN_TEXT("Send not completed. Check connectivity."))));
            throw;
        }catch(...){
            if(progress)progress->fail(tr(TN_TEXT("未完成发送。"),TN_TEXT("Send not completed.")));
            throw;
        }
    }
};

// The platform queue holds its lock while updating jobs and its wakeup signal.
class Jobs {
    struct Pending {
        Job job;
        size_t bytes;
    };
    std::deque<Pending> pending;
    std::optional<size_t> active;
    size_t bytes = 0;
public:
    bool empty() const { return pending.empty(); }
    void push(Job job) {
        size_t size = job.item.bytes();
        require(pending.size() + active.has_value() < 32 && size <= 128 * 1024 * 1024 - bytes,
                tr(TN_TEXT("发送队列已满，请稍后再试。"), TN_TEXT("Send queue full. Try again later.")));
        pending.push_back({std::move(job), size});
        bytes += size;
    }
    bool pop(Job& job) {
        require(!active);
        if (empty()) return false;
        job = std::move(pending.front().job);
        active = pending.front().bytes;
        pending.pop_front();
        return true;
    }
    void finish() {
        bytes -= active.value_or(0);
        active.reset();
    }
};
} // namespace tn
