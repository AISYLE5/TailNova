// SPDX-License-Identifier: BSD-3-Clause
#include "shortcuts.hpp"

namespace tn {
bool Shortcuts::apply(HWND w,DWORD code) {
    if (key==code) return true;
    int next=id==1?2:1;
    if (code && !RegisterHotKey(w,next,LOWORD(code)|MOD_NOREPEAT,HIWORD(code))) return false;
    if (key) UnregisterHotKey(w,id);
    key=code; id=next; return true;
}
} // namespace tn
