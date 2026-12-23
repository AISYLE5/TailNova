// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/protocol.hpp"
#include <thread>

namespace tn {
class FileCollector {
public:
    FileCollector(string directory, std::function<void(const string&)> onError, bool official = false);
    ~FileCollector();
    void start();
    void stop();

private:
    void run();
    string directory;
    std::function<void(const string&)> onError;
    bool official;
    Fd cancel;
    std::thread worker;
};
} // namespace tn
