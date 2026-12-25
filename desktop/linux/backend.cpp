// SPDX-License-Identifier: BSD-3-Clause
#include "backend.hpp"
#include <gio/gio.h>
#include <string>

namespace tn {
namespace {
// Both service checks are read-only; querying an absent unit must not load it.
std::string activeState(GDBusConnection* bus,const char* path){
    auto* value=g_dbus_connection_call_sync(bus,"org.freedesktop.systemd1",path,
        "org.freedesktop.DBus.Properties","Get",
        g_variant_new("(ss)","org.freedesktop.systemd1.Unit","ActiveState"),
        G_VARIANT_TYPE("(v)"),G_DBUS_CALL_FLAGS_NONE,1500,nullptr,nullptr);
    std::string active;
    if(value){
        GVariant* state=nullptr;g_variant_get(value,"(v)",&state);
        if(g_variant_is_of_type(state,G_VARIANT_TYPE_STRING))
            active=g_variant_get_string(state,nullptr);
        g_variant_unref(state);g_variant_unref(value);
    }
    return active;
}
}
Backend activeBackend(){
    auto* bus=g_bus_get_sync(G_BUS_TYPE_SYSTEM,nullptr,nullptr);
    if(!bus)return Backend::Unavailable;
    const bool running=activeState(bus,privateUnitPath)=="active";
    g_object_unref(bus);
    return running?Backend::Private:Backend::Unavailable;
}
bool officialServiceConflict(){
    auto* bus=g_bus_get_sync(G_BUS_TYPE_SYSTEM,nullptr,nullptr);
    if(!bus)return false;
    bool conflict=officialConflict(activeState(bus,officialUnitPath),"");
    if(!conflict){
        auto* policy=g_dbus_connection_call_sync(bus,"org.freedesktop.systemd1",
            "/org/freedesktop/systemd1","org.freedesktop.systemd1.Manager","GetUnitFileState",
            g_variant_new("(s)","tailscaled.service"),G_VARIANT_TYPE("(s)"),
            G_DBUS_CALL_FLAGS_NONE,1500,nullptr,nullptr);
        if(policy){const char* state;g_variant_get(policy,"(&s)",&state);
            conflict=officialConflict("",state);g_variant_unref(policy);}
    }
    g_object_unref(bus);return conflict;
}
} // namespace tn
