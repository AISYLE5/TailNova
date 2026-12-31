// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include "progress.hpp"
#include "files.hpp"
#include <deque>
#include <exception>

namespace tn {
struct Job {
    Payload item;
    // A fan-out shares one captured payload / file list, rather than storing
    // N clipboard copies. Each recipient still has its own progress and cancel.
    vector<Recipient> recipients;
    string identity; // pinned account and local node for the whole batch
    string session; // opaque, rotating private-core session

    size_t recipientCount() const {return recipients.size();}
    bool allCancelled() const {
        return std::all_of(recipients.begin(),recipients.end(),[](const Recipient& r){
            return r.progress&&r.progress->cancelRequested();
        });
    }
    void failAll(const NativeString& reason) const {
        for(const auto& r:recipients)if(r.progress)r.progress->fail(reason);
    }
    // Continue other recipients even after an independent delivery failure.
    // Rethrow the first actual error only after the remaining recipients' own
    // progress/cancellation has been resolved.
    template<class Send> bool deliverRecipients(Send&& send) const {
        std::exception_ptr failure;bool sent=false;
        for(const auto& r:recipients){
            try{if(send(r.key,r.progress))sent=true;}
            catch(...){if(!failure)failure=std::current_exception();}
        }
        if(failure)std::rethrow_exception(failure);
        return sent;
    }
    bool deliver() const {
        if(allCancelled())return false;
        if(item.isText())return deliverRecipients([&](const string& destination,const std::shared_ptr<SendProgress>& progress){
            return deliverOne(destination,progress);
        });
        require(validPeerKey(identity)&&validSession(session));
        auto net=status();require(net.protocol==tailnovaProtocol&&net.identity==identity&&net.session==session);
        return sendFileBatch(item,net,recipients);
    }
private:
    bool deliverOne(const string& destination,const std::shared_ptr<SendProgress>& progress) const {
        if(progress&&!progress->preparing()){progress->fail({});return false;}
        try{
            require(validPeerKey(identity),tr(TN_TEXT("发送账号未确认。"),TN_TEXT("Sending account not confirmed.")));
            if(progress)progress->checkCancelled();
            require(!destination.empty(), tr(TN_TEXT("请先选择接收设备。"),
                                             TN_TEXT("Choose a recipient first.")));
            bool sent = sendText(destination,item.text,progress.get(),identity,session);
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

// Both desktops build the same one-payload batch. Creating a later
// progress row must not leave earlier rows permanently waiting on failure.
template<class Create> Job makeRecipientJob(Payload item,const PeerKeys& keys,Create&& create){
    Job job{std::move(item),{}, {}, {}};
    job.recipients.reserve(keys.size());
    try{
        for(const auto& key:keys){
            job.recipients.push_back({key,{}});
            create(job.item,job.recipients.back());
        }
    }catch(const Error& e){
        job.failAll(e.hasMessage()?NativeString(e.why):NativeString(tr(TN_TEXT("未完成发送。"),TN_TEXT("Send not completed."))));
        throw;
    }catch(...){
        job.failAll(tr(TN_TEXT("未完成发送。"),TN_TEXT("Send not completed.")));
        throw;
    }
    return job;
}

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
        return job.item.isText()?1:0;
    }
    bool empty(size_t lane=0) const {return lanes[lane].pending.empty();}
    void push(Job job,size_t lane=0){
        discardCancelled();
        auto size=job.item.bytes(),targets=job.recipientCount();
        require(job.item.validPaths()&&targets>0&&targets<=maxSelectedPeers-count&&size<=byteLimit-bytes,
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
