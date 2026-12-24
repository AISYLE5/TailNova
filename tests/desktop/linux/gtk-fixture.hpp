// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <glib.h>
#include <cstring>
#include <cstdio>

namespace tn::gtkFixture {
// Guard binaries against accidentally modifying a real desktop clipboard or
// reading a real backend. The launcher creates a fresh X display, HOME and bus.
inline bool isolated(){
    const auto marker=g_getenv("TN_TEST_ISOLATED_GTK");
    const auto session=g_getenv("DBUS_SESSION_BUS_ADDRESS");
    const auto system=g_getenv("DBUS_SYSTEM_BUS_ADDRESS");
    const auto home=g_getenv("HOME");
    const auto config=g_getenv("XDG_CONFIG_HOME");
    const auto runtime=g_getenv("XDG_RUNTIME_DIR");
    if(marker&&!strcmp(marker,"1")&&session&&*session&&system&&!strcmp(session,system)&&
       home&&*home&&config&&*config&&runtime&&*runtime&&g_getenv("DISPLAY"))return true;
    std::fputs("Run GTK fixtures through tests/desktop/linux/gtk-fixture.sh (isolated display, home and D-Bus required).\n",stderr);
    return false;
}
inline void drain(){while(g_main_context_iteration(nullptr,FALSE)){} }
inline void pump(int milliseconds){
    const auto until=g_get_monotonic_time()+1000LL*milliseconds;
    do{drain();if(g_get_monotonic_time()>=until)break;g_usleep(8000);}while(true);
}
template<class Predicate> bool wait(Predicate ready,int milliseconds=5000){
    const auto until=g_get_monotonic_time()+1000LL*milliseconds;
    do{drain();if(ready())return true;if(g_get_monotonic_time()>=until)break;g_usleep(8000);}while(true);
    return false;
}
}
