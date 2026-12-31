// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <wtsapi32.h>

namespace tn {
std::atomic_bool locked=false;
HANDLE stopping=nullptr;

bool unlocked() {
    if (stopped() || locked) return false;
    auto desktop=OpenInputDesktop(0,FALSE,DESKTOP_READOBJECTS);
    if (!desktop) return false;
    CloseDesktop(desktop);
    return true;
}

static bool activeSession(bool unlockedOnly) {
    LPWSTR data=nullptr;
    DWORD bytes=0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,WTS_CURRENT_SESSION,
            WTSSessionInfoEx,&data,&bytes)) return false;
    Finally free{[&]{WTSFreeMemory(data);}};
    auto info=reinterpret_cast<WTSINFOEXW*>(data);
    if (bytes<sizeof(*info) || info->Level!=1) return false;
    const auto& session=info->Data.WTSInfoExLevel1;
    return session.SessionState==WTSActive && (!unlockedOnly||session.SessionFlags==WTS_SESSIONSTATE_UNLOCK);
}
bool sessionAvailable(){return activeSession(true);}
bool sessionActive(){return activeSession(false);}
} // namespace tn
