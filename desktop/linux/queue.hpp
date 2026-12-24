// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/jobs.hpp"
#include <functional>
#include <mutex>
#include <thread>

namespace tn {
class SendQueue {
public:
    SendQueue(std::function<void(const Job&)> deliver, std::function<void(const string&)> onError);
    ~SendQueue();
    void start();
    void stop();
    void push(Job job);

private:
    struct Lane {bool active=false;std::thread worker;};
    Lane lanes[2];
    Jobs jobs; // one shared admission budget; no separate limits per worker
    void run(size_t lane);
    std::function<void(const Job&)> deliver;
    std::function<void(const string&)> onError;
    std::mutex lock;
    bool running = false;
};
} // namespace tn
