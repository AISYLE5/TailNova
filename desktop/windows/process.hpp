// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"

namespace tn {
struct ChildProcess {
    Handle input,output,process,job;
};

ChildProcess launch(const wstring& exe,wstring args,bool discard,bool ownTree=false);
} // namespace tn
