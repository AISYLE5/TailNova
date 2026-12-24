// SPDX-License-Identifier: BSD-3-Clause
#include "backend.hpp"
#include <gio/gio.h>
#include <cstring>
#ifdef TAILNOVA_BACKEND_TOOL
#include <cstdio>
#endif

namespace tn {
namespace {
CoreUnit queryUnit(GDBusConnection* bus,const char* name){
    // LoadUnit reads the unit metadata even when a disabled unit is not
    // already cached by systemd. GetUnit alone can confuse a stopped official
    // installation with an absent one.
    auto* unit=g_dbus_connection_call_sync(bus,"org.freedesktop.systemd1",
        "/org/freedesktop/systemd1","org.freedesktop.systemd1.Manager","LoadUnit",
        g_variant_new("(s)",name),G_VARIANT_TYPE("(o)"),G_DBUS_CALL_FLAGS_NONE,1500,nullptr,nullptr);
    if(!unit)return CoreUnit::Unknown;
    const char* path;
    g_variant_get(unit,"(&o)",&path);
    auto* values=g_dbus_connection_call_sync(bus,"org.freedesktop.systemd1",path,
        "org.freedesktop.DBus.Properties","GetAll",g_variant_new("(s)","org.freedesktop.systemd1.Unit"),
        G_VARIANT_TYPE("(a{sv})"),G_DBUS_CALL_FLAGS_NONE,1500,nullptr,nullptr);
    CoreUnit result=CoreUnit::Unknown;
    if(values){
        auto* dict=g_variant_get_child_value(values,0);
        const char *load,*active,*policy;
        gboolean reload=TRUE;
        if(g_variant_lookup(dict,"LoadState","&s",&load)&&g_variant_lookup(dict,"ActiveState","&s",&active)&&
           g_variant_lookup(dict,"UnitFileState","&s",&policy)&&
           g_variant_lookup(dict,"NeedDaemonReload","b",&reload)&&!reload)
            result=classifyUnit(load,active,policy);
        g_variant_unref(dict);g_variant_unref(values);
    }
    g_variant_unref(unit);return result;
}
struct Units{CoreUnit off=CoreUnit::Unknown,priv=CoreUnit::Unknown;};
Units units(){
    auto* bus=g_bus_get_sync(G_BUS_TYPE_SYSTEM,nullptr,nullptr);
    if(!bus)return {};
    Units result{queryUnit(bus,"tailscaled.service"),queryUnit(bus,"tailnova-core.service")};
    g_object_unref(bus);return result;
}
}
Backend activeBackend(){
    auto u=units();return classifyBackend(u.off,u.priv);
}
} // namespace tn

#ifdef TAILNOVA_BACKEND_TOOL
int main(int argc,char** argv){
    auto u=tn::units();
    if(argc==2&&!std::strcmp(argv[1],"--private-start"))
        return u.off==tn::CoreUnit::Blocked&&
            (u.priv==tn::CoreUnit::Stopped||u.priv==tn::CoreUnit::Running||u.priv==tn::CoreUnit::Changing)?0:1;
    if(argc==2&&!std::strcmp(argv[1],"--private"))
        return u.off==tn::CoreUnit::Blocked&&(u.priv==tn::CoreUnit::Stopped||u.priv==tn::CoreUnit::Running)?0:1;
    const auto mode=tn::classifyBackend(u.off,u.priv);
    if(argc!=1||mode==tn::Backend::Unavailable)return 1;
    std::puts(mode==tn::Backend::Official?"official":"private");return 0;
}
#endif
