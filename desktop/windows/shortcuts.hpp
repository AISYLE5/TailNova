// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"

namespace tn {
struct Shortcuts {
    DWORD key=0;
    int id=0;
    bool apply(HWND w,DWORD code);
};
} // namespace tn
