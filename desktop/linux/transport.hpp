// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/protocol.hpp"
#include <thread>

namespace tn {
class FileCollector {
public:
    FileCollector(string directory, std::function<void(const string&)> onError);
    ~FileCollector();
    void start();
    std::function<void(int)> waitForLogin;
    void stop();

private:
    void run();
    string directory;
    std::function<void(const string&)> onError;
    Fd cancel;
    std::thread worker;
};
} // namespace tn
