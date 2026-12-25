// SPDX-License-Identifier: BSD-3-Clause
#include "core.hpp"
#include "shortcuts.hpp"
#include "tray.hpp"
#include <adwaita.h>
#include <clocale>
#include <cstdio>
#include <tuple>

namespace tn {
struct App {
    GtkApplication* gtk = nullptr;
    std::unique_ptr<Core> core;
    std::unique_ptr<Tray> tray;
    std::unique_ptr<Shortcuts> shortcuts;
    GDBusConnection* lockBus = nullptr;
    guint lockSubscription = 0, lockSubscription2 = 0;
    bool shuttingDown = false, held=false;
};

namespace {
App* instance = nullptr;
constexpr auto appId = "org.aisyle.TailNova";

void lockChanged(GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*,
                 GVariant* parameters, gpointer data) {
    (void)data;
    if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(b)"))) return;
    gboolean active = FALSE;
    g_variant_get(parameters, "(b)", &active);
    if (locked.exchange(active) != bool(active) && instance && instance->core) {
        if (active) instance->core->picker.close();
        instance->core->rebindClipboardListener();
    }
}

void initLockWatcher(App& app) {
    GError* error = nullptr;
    app.lockBus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (!app.lockBus) {
        g_clear_error(&error);
        return;
    }
    app.lockSubscription = g_dbus_connection_signal_subscribe(
        app.lockBus, nullptr, "org.gnome.ScreenSaver", "ActiveChanged", "/org/gnome/ScreenSaver",
        nullptr, G_DBUS_SIGNAL_FLAGS_NONE, lockChanged, nullptr, nullptr);
    app.lockSubscription2 = g_dbus_connection_signal_subscribe(
        app.lockBus, nullptr, "org.freedesktop.ScreenSaver", "ActiveChanged", "/org/freedesktop/ScreenSaver",
        nullptr, G_DBUS_SIGNAL_FLAGS_NONE, lockChanged, nullptr, nullptr);
    for (auto [service, path, interface] : {
             std::tuple{"org.gnome.ScreenSaver", "/org/gnome/ScreenSaver", "org.gnome.ScreenSaver"},
             std::tuple{"org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver"}}) {
        GVariant* reply = g_dbus_connection_call_sync(
            app.lockBus, service, path, interface, "GetActive", nullptr, G_VARIANT_TYPE("(b)"),
            G_DBUS_CALL_FLAGS_NO_AUTO_START, 400, nullptr, &error);
        if (reply) {
            gboolean active = FALSE;
            g_variant_get(reply, "(b)", &active);
            g_variant_unref(reply);
            locked.store(active);
            break;
        }
        g_clear_error(&error);
    }
}

void cleanupLockWatcher(App& app) {
    if (app.lockBus && app.lockSubscription) {
        g_dbus_connection_signal_unsubscribe(app.lockBus, app.lockSubscription);
        app.lockSubscription = 0;
    }
    if (app.lockBus && app.lockSubscription2) {
        g_dbus_connection_signal_unsubscribe(app.lockBus, app.lockSubscription2);
        app.lockSubscription2 = 0;
    }
    if (app.lockBus) {
        g_object_unref(app.lockBus);
        app.lockBus = nullptr;
    }
}

void onActivate(GApplication*, gpointer data) {
    auto* app = static_cast<App*>(data);
    if (app->core) showWindow();
}

gint onCommandLine(GApplication*, GApplicationCommandLine* commandLine, gpointer data) {
    auto* app = static_cast<App*>(data);
    int argc = 0;
    char** argv = g_application_command_line_get_arguments(commandLine, &argc);
    Finally freeArgs{[&] { g_strfreev(argv); }};
    if (!app->core) return 1;
    switch (command(argc, argv)) {
    case Command::Window: showWindow(); break;
    case Command::Background: break;
    case Command::SendClipboard: sendClipboardFromUi(); break;
    case Command::SendFiles: {
        PathList paths;
        for (int i = 2; i < argc; ++i) {
            auto* file = g_application_command_line_create_file_for_arg(commandLine, argv[i]);
            char* path = g_file_get_path(file);
            g_object_unref(file);
            if (!path) return 2;
            paths.emplace_back(path);
            g_free(path);
        }
        app->core->requestSend(std::move(paths));
        break;
    }
    case Command::Quit: quitApplication(); break;
    default: return 2;
    }
    return 0;
}

void onStartup(GApplication* gtkApp, gpointer data) {
    auto* app = static_cast<App*>(data);
    g_set_application_name(title);
    g_application_hold(gtkApp);app->held=true;
    app->core=std::make_unique<Core>(GTK_APPLICATION(gtkApp));
    auto* recovery=g_simple_action_new("show-recovery",nullptr);
    g_signal_connect(recovery,"activate",G_CALLBACK(+[](GSimpleAction*,GVariant*,gpointer data){
        auto& a=*static_cast<App*>(data);if(!a.core||a.core->quitting)return;
        a.core->presentWindow();
        if(a.core->window){
            auto* stack=GTK_STACK(g_object_get_data(G_OBJECT(a.core->window),"tn-workspace-stack"));
            if(stack)gtk_stack_set_visible_child_name(stack,"home");
        }
    }),app);
    g_action_map_add_action(G_ACTION_MAP(gtkApp),G_ACTION(recovery));g_object_unref(recovery);
    initUiStyle();
    initLockWatcher(*app);
    app->core->start();
    auto* core = app->core.get();
    app->shortcuts = std::make_unique<Shortcuts>(
        [core](const string& token) { core->requestSend({}, token); },
        [core](bool available, const string& description) { core->shortcutReady(available, description); });
    app->shortcuts->start(app->core->settings.hotkey);
    app->tray = std::make_unique<Tray>(appId);
    app->tray->start();
}

void cleanup(App& app) {
    if (app.shuttingDown) return;
    app.shuttingDown = true;
    if (app.shortcuts) {
        app.shortcuts->stop();
    }
    if (app.tray) {
        app.tray->stop();
    }
    if (app.core) app.core->shutdown();
    cleanupLockWatcher(app);
    if(app.held){app.held=false;g_application_release(G_APPLICATION(app.gtk));}
}
} // namespace

void showWindow() {
    if(!instance||!instance->core)return;
    instance->core->presentWindow();
}

void sendClipboardFromUi() {
    if (!instance || !instance->core) return;
    instance->core->requestSend();
}

void sendFilesFromUi(){if(instance&&instance->core&&!instance->core->quitting)instance->core->selectSendFiles();}
void openReceiveFolderFromUi(){if(instance&&instance->core&&!instance->core->quitting)instance->core->openReceiveFolder();}
void showSendProgress(){
    if(instance&&instance->core&&!instance->core->quitting)instance->core->progress.show();
}
void showMessage(const string& body, const string& heading, bool error) {
    if (instance && instance->core) instance->core->notify(body, heading, error);
}

void quitApplication() {
    if (!instance || instance->shuttingDown) return;
    cleanup(*instance);
    if (instance->gtk) g_application_quit(G_APPLICATION(instance->gtk));
}

int runApplication(int argc, char** argv) {
    setlocale(LC_ALL, "");
    App app;
    instance = &app;
    app.gtk = GTK_APPLICATION(adw_application_new(
        appId, static_cast<GApplicationFlags>(G_APPLICATION_HANDLES_COMMAND_LINE)));
    if (!app.gtk) return 1;
    g_signal_connect(app.gtk, "startup", G_CALLBACK(onStartup), &app);
    g_signal_connect(app.gtk, "activate", G_CALLBACK(onActivate), &app);
    g_signal_connect(app.gtk, "command-line", G_CALLBACK(onCommandLine), &app);
    int status = g_application_run(G_APPLICATION(app.gtk), argc, argv);
    cleanup(app);
    app.core.reset();
    g_object_unref(app.gtk);
    instance = nullptr;
    return status;
}
} // namespace tn
