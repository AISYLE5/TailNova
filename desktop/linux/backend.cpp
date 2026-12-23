// SPDX-License-Identifier: BSD-3-Clause
#include "backend.hpp"
#include <gio/gio.h>
#include <cstring>
#ifdef TAILNOVA_BACKEND_TOOL
#include <cstdio>
#endif

namespace tn {
Backend activeBackend() {
    // Ask the system service manager, not the socket, login state or current
    // user's LocalAPI permissions. An inaccessible official node is not absent.
    auto* bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
    if (!bus) return Backend::Unavailable;
    GError* error = nullptr;
    auto* unit = g_dbus_connection_call_sync(bus, "org.freedesktop.systemd1",
        "/org/freedesktop/systemd1", "org.freedesktop.systemd1.Manager", "GetUnit",
        g_variant_new("(s)", "tailscaled.service"), G_VARIANT_TYPE("(o)"),
        G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, &error);
    Backend result = Backend::Unavailable;
    if (!unit) {
        char* name = error ? g_dbus_error_get_remote_error(error) : nullptr;
        if (name && !std::strcmp(name, "org.freedesktop.systemd1.NoSuchUnit"))
            result = Backend::Private; // no loaded/running official service
        g_free(name);
        g_clear_error(&error);
    } else {
        const char* path;
        g_variant_get(unit, "(&o)", &path);
        auto* values = g_dbus_connection_call_sync(bus, "org.freedesktop.systemd1", path,
            "org.freedesktop.DBus.Properties", "GetAll", g_variant_new("(s)", "org.freedesktop.systemd1.Unit"),
            G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, nullptr);
        if (values) {
            auto* dict = g_variant_get_child_value(values, 0);
            const char *load, *active;
            if (g_variant_lookup(dict, "LoadState", "&s", &load) && g_variant_lookup(dict, "ActiveState", "&s", &active))
                result = classifyBackend(load, active);
            g_variant_unref(dict);
            g_variant_unref(values);
        }
        g_variant_unref(unit);
    }
    g_object_unref(bus);
    return result;
}
} // namespace tn

#ifdef TAILNOVA_BACKEND_TOOL
int main(int argc, char** argv) {
    const auto mode = tn::activeBackend();
    if (argc == 2 && !std::strcmp(argv[1], "--private")) return mode == tn::Backend::Private ? 0 : 1;
    if (argc != 1 || mode == tn::Backend::Unavailable) return 1;
    std::puts(mode == tn::Backend::Official ? "official" : "private");
    return 0;
}
#endif
