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
    void run();
    std::function<void(const Job&)> deliver;
    std::function<void(const string&)> onError;
    std::mutex lock;
    Jobs jobs;
    bool running = false, active = false;
    std::thread worker;
};
} // namespace tn
