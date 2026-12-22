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
    require(running, tr("发送队列已停止。", "The send queue is stopped."));
    if (!active) {
        // An idle worker has released the lock for the last time.
        if (worker.joinable()) worker.join();
        worker = std::thread([this] { run(); });
        active = true;
    }
    jobs.push(std::move(job));
}

void SendQueue::run() {
    std::unique_lock guard(lock);
    Job job;
    while (running && jobs.pop(job)) {
        guard.unlock();
        try {
            deliver(job);
        } catch (const std::exception& exc) {
            if (onError) onError(exc.what());
        } catch (...) {
            if (onError) onError({});
        }
        job = {};
        guard.lock();
        jobs.finish();
    }
    active = false;
}

void SendQueue::stop() {
    {
        std::lock_guard guard(lock);
        running = false;
    }
    if (worker.joinable()) worker.join();
}
} // namespace tn
