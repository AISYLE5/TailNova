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

    bool deliver() const {
        if(progress&&!progress->preparing()){progress->fail({});return false;}
        try{
            if(progress)progress->checkCancelled();
            require(!destination.empty(), tr(TN_TEXT("请先选择默认发送设备。"),
                                             TN_TEXT("Choose a default send device first.")));
            bool sent = !item.text.empty() && item.paths.empty() && item.png.empty()
                      ? sendText(destination, item.text,progress.get()) : sendFiles(item, destination,progress);
            require(sent, tr(TN_TEXT("默认发送设备不在线或不可用。请检查连接或更改默认设备。"),
                             TN_TEXT("The default device is unavailable. Check the connection or select another device.")));
            if(progress)progress->complete();
            return true;
        }catch(const Error& e){
            if(progress){progress->fail(e.hasMessage()?NativeString(e.why):NativeString(tr(TN_TEXT("未完成发送，请检查连接。"),TN_TEXT("Send not completed. Check connectivity."))));
                if(progress->snapshot().phase==SendPhase::Cancelled)return false;}
            throw;
        }catch(...){
            if(progress){progress->fail(tr(TN_TEXT("未完成发送。"),TN_TEXT("Send not completed.")));
                if(progress->snapshot().phase==SendPhase::Cancelled)return false;}
            throw;
        }
    }
};

// The platform queue holds its lock while updating jobs and wake signals.
// File and text lanes share a single memory/count admission budget.
class Jobs {
    struct Pending { Job job;size_t bytes; };
    struct Lane { std::deque<Pending> pending;std::optional<size_t> active; };
    Lane lanes[2];
    size_t bytes=0,count=0;
    static constexpr size_t byteLimit=128*1024*1024;
    void discardCancelled(){
        for(auto& lane:lanes)for(auto it=lane.pending.begin();it!=lane.pending.end();){
            if(it->job.progress&&it->job.progress->cancelRequested()){
                bytes-=it->bytes;--count;it=lane.pending.erase(it);
            }else ++it;
        }
    }
public:
    static size_t laneFor(const Job& job){
        const auto& p=job.item;
        bool text=!p.text.empty()&&p.paths.empty()&&p.png.empty();
#ifdef _WIN32
        text=text&&!p.bitmap;
#endif
        return text?1:0;
    }
    bool empty(size_t lane=0) const {return lanes[lane].pending.empty();}
    void push(Job job,size_t lane=0){
        discardCancelled();
        auto size=job.item.bytes();
        require(count<32&&size<=byteLimit-bytes,
                tr(TN_TEXT("发送队列已满，请稍后再试。"),TN_TEXT("Send queue full. Try again later.")));
        lanes[lane].pending.push_back({std::move(job),size});
        bytes+=size;++count;
    }
    bool pop(Job& job,size_t index=0){
        auto& lane=lanes[index];require(!lane.active);
        discardCancelled();
        if(lane.pending.empty())return false;
        job=std::move(lane.pending.front().job);
        lane.active=lane.pending.front().bytes;lane.pending.pop_front();return true;
    }
    void finish(size_t index=0){
        auto& lane=lanes[index];require(lane.active.has_value());
        bytes-=*lane.active;--count;lane.active.reset();
    }
    void clear(){
        for(auto& lane:lanes){lane.pending.clear();lane.active.reset();}
        bytes=count=0;
    }
};
} // namespace tn
