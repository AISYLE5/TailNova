// SPDX-License-Identifier: BSD-3-Clause
#include "queue.hpp"

namespace tn {
SendQueue::SendQueue(std::function<void(const Job&)> deliver, std::function<void(const string&)> onError)
    : deliver(std::move(deliver)), onError(std::move(onError)) {}

SendQueue::~SendQueue() { stop(); }

void SendQueue::start() {
    std::lock_guard guard(lock);
    running = true;
}

void SendQueue::push(Job job) {
    std::lock_guard guard(lock);
    require(running,tr("发送队列已停止。","The send queue is stopped."));
    const auto id=Jobs::laneFor(job);auto& lane=lanes[id];
    if(!lane.active){
        // An idle worker has released the lock for the final time.
        if(lane.worker.joinable())lane.worker.join();
        lane.worker=std::thread([this,id]{run(id);});lane.active=true;
    }
    jobs.push(std::move(job),id);
}

void SendQueue::run(size_t lane) {
    std::unique_lock guard(lock);Job job;
    while(running&&jobs.pop(job,lane)){
        guard.unlock();
        try {deliver(job);}
        catch(const std::exception& exc){if(onError)onError(exc.what());}
        catch(...){if(onError)onError({});}
        job={};guard.lock();jobs.finish(lane);
    }
    lanes[lane].active=false;
}

void SendQueue::stop() {
    {std::lock_guard guard(lock);running=false;}
    for(auto& lane:lanes)if(lane.worker.joinable())lane.worker.join();
    std::lock_guard guard(lock);jobs.clear();
}
} // namespace tn
