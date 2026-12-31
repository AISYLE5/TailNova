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
    // Admit before starting an idle lane: a rejected job must not wake a thread.
    if(!lane.active)require(jobs.empty(id));
    jobs.push(std::move(job),id);
    if(lane.active)return;
    try{
        // An idle worker has released the lock for the final time.
        if(lane.worker.joinable())lane.worker.join();
        lane.worker=std::thread([this,id]{run(id);});lane.active=true;
    }catch(...){
        // This was the only job in the idle lane. Roll back its budget if
        // the worker could not start (pop also disposes of cancelled jobs).
        Job rejected;if(jobs.pop(rejected,id))jobs.finish(id);
        throw;
    }
}

void SendQueue::run(size_t lane) {
    std::unique_lock guard(lock);Job job;
    while(running&&jobs.pop(job,lane)){
        guard.unlock();
        try {deliver(job);}
        catch(const std::exception& exc){job.failAll(*exc.what()?exc.what():tr("未完成发送。","Send not completed."));if(onError)onError(exc.what());}
        catch(...){job.failAll(tr("未完成发送。","Send not completed."));if(onError)onError({});}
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
