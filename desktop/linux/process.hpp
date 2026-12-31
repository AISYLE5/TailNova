// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <sys/types.h>

namespace tn {
struct ChildProcess {
    Fd input, output;
    pid_t pid = -1;

    ChildProcess(Fd input, Fd output, pid_t pid)
        : input(std::move(input)), output(std::move(output)), pid(pid) {}
    ChildProcess(const ChildProcess&) = delete;
    ~ChildProcess();
    int wait(int cancel, int64_t until = 0, std::function<void(string_view)> consume = {},int transferCancel=-1);
};

// Only the requested standard streams are connected to the child.
ChildProcess spawn(const string& exe, const vector<string>& args, bool inputPipe, bool discardOutput);
} // namespace tn
