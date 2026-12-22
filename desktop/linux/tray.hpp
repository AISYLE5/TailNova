// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <gio/gio.h>

namespace tn {
class Tray {
public:
    explicit Tray(string serviceName);
    ~Tray();
    void start();
    void stop();

private:
    static void itemMethod(GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*,
                           GVariant*, GDBusMethodInvocation*, gpointer);
    static GVariant* itemProperty(GDBusConnection*, const gchar*, const gchar*, const gchar*,
                                  const gchar*, GError**, gpointer);
    static void menuMethod(GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*,
                           GVariant*, GDBusMethodInvocation*, gpointer);
    static GVariant* menuProperty(GDBusConnection*, const gchar*, const gchar*, const gchar*,
                                  const gchar*, GError**, gpointer);
    static void watcherAppeared(GDBusConnection*, const gchar*, const gchar*, gpointer);

    string serviceName;
    GDBusConnection* bus = nullptr;
    GDBusNodeInfo* itemInfo = nullptr;
    GDBusNodeInfo* menuInfo = nullptr;
    guint itemRegistration = 0, menuRegistration = 0, watcher = 0;
};
} // namespace tn
