// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include "progress.hpp"
#include <deque>
#include <exception>

namespace tn {
struct Recipient {
    string key;
    std::shared_ptr<SendProgress> progress;
};
struct Job {
    Payload item;
    string destination;
    std::shared_ptr<SendProgress> progress;
    // A fan-out shares one captured payload / file list, rather than storing
    // N clipboard copies. Each recipient still has its own progress and cancel.
    vector<Recipient> recipients;

    size_t recipientCount() const {return recipients.empty()?1:recipients.size();}
    bool allCancelled() const {
        if(recipients.empty())return progress&&progress->cancelRequested();
        return std::all_of(recipients.begin(),recipients.end(),[](const Recipient& r){
            return r.progress&&r.progress->cancelRequested();
        });
    }
    void failAll(const NativeString& reason) const {
        if(recipients.empty()){if(progress)progress->fail(reason);return;}
        for(const auto& r:recipients)if(r.progress)r.progress->fail(reason);
    }
    // Continue other recipients even after an independent delivery failure.
    // Rethrow the first actual error only after the remaining recipients' own
    // progress/cancellation has been resolved.
    template<class Send> bool deliverRecipients(Send&& send) const {
        if(recipients.empty())return send(destination,progress);
        std::exception_ptr failure;bool sent=false;
        for(const auto& r:recipients){
            try{if(send(r.key,r.progress))sent=true;}
            catch(...){if(!failure)failure=std::current_exception();}
        }
        if(failure)std::rethrow_exception(failure);
        return sent;
    }
    bool deliver() const {
        return deliverRecipients([&](const string& destination,const std::shared_ptr<SendProgress>& progress){
            return deliverOne(destination,progress);
        });
    }
private:
    bool deliverOne(const string& destination,const std::shared_ptr<SendProgress>& progress) const {
        if(progress&&!progress->preparing()){progress->fail({});return false;}
        try{
            if(progress)progress->checkCancelled();
            require(!destination.empty(), tr(TN_TEXT("请先选择接收设备。"),
                                             TN_TEXT("Choose a recipient first.")));
            bool sent = !item.text.empty() && item.paths.empty() && item.png.empty()
                      ? sendText(destination, item.text,progress.get()) : sendFiles(item, destination,progress);
            require(sent, tr(TN_TEXT("该接收设备已离线或不可用。请检查连接。"),
                             TN_TEXT("This recipient is offline or unavailable. Check the connection.")));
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
    struct Budget {size_t bytes,count;};
    struct Pending { Job job;Budget budget; };
    struct Lane { std::deque<Pending> pending;std::optional<Budget> active; };
    Lane lanes[2];
    size_t bytes=0,count=0;
    static constexpr size_t byteLimit=128*1024*1024;
    void discardCancelled(){
        for(auto& lane:lanes)for(auto it=lane.pending.begin();it!=lane.pending.end();){
            if(it->job.allCancelled()){
                bytes-=it->budget.bytes;count-=it->budget.count;it=lane.pending.erase(it);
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
        auto size=job.item.bytes(),targets=job.recipientCount();
        require(targets<=maxSelectedPeers-count&&size<=byteLimit-bytes,
                tr(TN_TEXT("发送队列已满，请稍后再试。"),TN_TEXT("Send queue full. Try again later.")));
        lanes[lane].pending.push_back({std::move(job),{size,targets}});
        bytes+=size;count+=targets;
    }
    bool pop(Job& job,size_t index=0){
        auto& lane=lanes[index];require(!lane.active);
        discardCancelled();
        if(lane.pending.empty())return false;
        job=std::move(lane.pending.front().job);
        lane.active=lane.pending.front().budget;lane.pending.pop_front();return true;
    }
    void finish(size_t index=0){
        auto& lane=lanes[index];require(lane.active.has_value());
        bytes-=lane.active->bytes;count-=lane.active->count;lane.active.reset();
    }
    void clear(){
        for(auto& lane:lanes){lane.pending.clear();lane.active.reset();}
        bytes=count=0;
    }
};
} // namespace tn
