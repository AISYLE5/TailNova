// SPDX-License-Identifier: BSD-3-Clause
#include "core.hpp"
#include "shortcuts.hpp"
#include "tray.hpp"
#include "upgrade-watch.hpp"
#include <adwaita.h>
#include <clocale>
#include <cstdio>
#include <unistd.h>

namespace tn {
struct App {
    GtkApplication* gtk = nullptr;
    std::unique_ptr<Core> core;
    std::unique_ptr<Tray> tray;
    std::unique_ptr<Shortcuts> shortcuts;
    GDBusProxy* lockSession = nullptr;
    GuiUpgradeWatch upgrades;
    bool restart=false,reopenWindow=false;
    bool shuttingDown = false, held=false;
};

namespace {
App* instance = nullptr;
constexpr auto appId = "org.aisyle.TailNova";
constexpr auto reopenAfterUpgrade="--reopen-after-upgrade";
void cleanup(App& app);

bool localGraphicalSession(GDBusConnection* bus,const char* name,const char* path,uid_t uid,bool requireActive) {
    auto* proxy=g_dbus_proxy_new_sync(bus,G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START,nullptr,
        name,path,"org.freedesktop.login1.Session",nullptr,nullptr);
    if(!proxy)return false;
    auto* user=g_dbus_proxy_get_cached_property(proxy,"User");
    auto* active=g_dbus_proxy_get_cached_property(proxy,"Active");
    auto* type=g_dbus_proxy_get_cached_property(proxy,"Type");
    auto* remote=g_dbus_proxy_get_cached_property(proxy,"Remote");
    auto* seat=g_dbus_proxy_get_cached_property(proxy,"Seat");
    guint sessionUid=0;const char* object=nullptr;
    if(user&&g_variant_is_of_type(user,G_VARIANT_TYPE("(uo)")))g_variant_get(user,"(u&o)",&sessionUid,&object);
    bool graphical=user&&object&&sessionUid==uid
        &&(!requireActive||(active&&g_variant_is_of_type(active,G_VARIANT_TYPE_BOOLEAN)&&g_variant_get_boolean(active)))
        &&type&&g_variant_is_of_type(type,G_VARIANT_TYPE_STRING)
        &&(g_str_equal(g_variant_get_string(type,nullptr),"x11")||g_str_equal(g_variant_get_string(type,nullptr),"wayland"))
        &&remote&&g_variant_is_of_type(remote,G_VARIANT_TYPE_BOOLEAN)&&!g_variant_get_boolean(remote)
        &&seat&&g_variant_is_of_type(seat,G_VARIANT_TYPE("(so)"));
    if(graphical){const char* seatId=nullptr;g_variant_get_child(seat,0,"&s",&seatId);graphical=seatId&&*seatId;}
    if(user)g_variant_unref(user);
    if(active)g_variant_unref(active);
    if(type)g_variant_unref(type);
    if(remote)g_variant_unref(remote);
    if(seat)g_variant_unref(seat);
    g_object_unref(proxy);
    return graphical;
}

void updateLock(App& app) {
    // The system bus authenticates logind; unknown, inactive or invalidated
    // properties never grant a background action.
    bool active=false,knownUnlocked=false;
    if(app.lockSession){
        auto* owner=g_dbus_proxy_get_name_owner(app.lockSession);
        auto* sessionActive=g_dbus_proxy_get_cached_property(app.lockSession,"Active");
        auto* hint=g_dbus_proxy_get_cached_property(app.lockSession,"LockedHint");
        active=owner&&sessionActive&&g_variant_is_of_type(sessionActive,G_VARIANT_TYPE_BOOLEAN)&&g_variant_get_boolean(sessionActive);
        knownUnlocked=hint&&g_variant_is_of_type(hint,G_VARIANT_TYPE_BOOLEAN)&&!g_variant_get_boolean(hint);
        g_free(owner);if(sessionActive)g_variant_unref(sessionActive);if(hint)g_variant_unref(hint);
    }
    bool next=!(active&&knownUnlocked);
    if(locked.exchange(next)!=next&&app.core){
        if(next)app.core->cancelSendRequests();
        if(!next)app.core->updateBackend();
    }
}

void initLockWatcher(App& app) {
    locked=true;
    auto* bus=g_bus_get_sync(G_BUS_TYPE_SYSTEM,nullptr,nullptr);
    if(!bus)return;
    Finally done{[&]{g_object_unref(bus);}};
    constexpr auto name="org.freedesktop.login1";
    constexpr auto manager="/org/freedesktop/login1";
    constexpr auto iface="org.freedesktop.login1.Manager";
    auto* reply=g_dbus_connection_call_sync(bus,name,manager,iface,"GetSessionByPID",
        g_variant_new("(u)",guint(getpid())),G_VARIANT_TYPE("(o)"),
        G_DBUS_CALL_FLAGS_NO_AUTO_START,400,nullptr,nullptr);
    // User-service launched applications can lack a session cgroup. Accept
    // only the explicit session belonging to this Unix UID.
    if(!reply)if(auto id=g_getenv("XDG_SESSION_ID");id&&*id)
        reply=g_dbus_connection_call_sync(bus,name,manager,iface,"GetSession",g_variant_new("(s)",id),
            G_VARIANT_TYPE("(o)"),G_DBUS_CALL_FLAGS_NO_AUTO_START,400,nullptr,nullptr);
    if(reply){
        const char* path=nullptr;g_variant_get(reply,"(&o)",&path);
        if(!localGraphicalSession(bus,name,path,getuid(),false)){g_variant_unref(reply);reply=nullptr;}
    }
    // A user-level systemd service may have no session cgroup or XDG_SESSION_ID.
    // In that case, use the sole active local graphical session for this UID.
    // Ambiguous or remote sessions stay locked because their desktop state is
    // not the state of the local display.
    if(!reply){
        auto* sessions=g_dbus_connection_call_sync(bus,name,manager,iface,"ListSessions",nullptr,
            G_VARIANT_TYPE("(a(susso))"),G_DBUS_CALL_FLAGS_NO_AUTO_START,400,nullptr,nullptr);
        if(sessions){
            GVariant* entries=nullptr;g_variant_get(sessions,"(@a(susso))",&entries);g_variant_unref(sessions);
            GVariantIter iter;g_variant_iter_init(&iter,entries);
            const char* id=nullptr;guint uid=0;const char* user=nullptr;const char* seat=nullptr;const char* path=nullptr;
            string candidate;
            while(g_variant_iter_next(&iter,"(&su&s&s&o)",&id,&uid,&user,&seat,&path)){
                if(uid!=getuid()||!id||!*id||!user||!*user||!seat||!*seat)continue;
                if(!localGraphicalSession(bus,name,path,getuid(),true))continue;
                if(!candidate.empty()){candidate.clear();break;}
                candidate=path;
            }
            g_variant_unref(entries);
            if(!candidate.empty())reply=g_variant_new("(o)",candidate.c_str());
        }
    }
    if(!reply)return;
    const char* path;g_variant_get(reply,"(&o)",&path);
    app.lockSession=g_dbus_proxy_new_sync(bus,G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START,nullptr,
        name,path,"org.freedesktop.login1.Session",nullptr,nullptr);
    g_variant_unref(reply);
    if(!app.lockSession)return;
    auto* user=g_dbus_proxy_get_cached_property(app.lockSession,"User");
    guint uid=0;const char* object=nullptr;
    if(user&&g_variant_is_of_type(user,G_VARIANT_TYPE("(uo)")))g_variant_get(user,"(u&o)",&uid,&object);
    if(!object||uid!=getuid()){if(user)g_variant_unref(user);g_clear_object(&app.lockSession);return;}
    g_variant_unref(user);
    g_signal_connect(app.lockSession,"g-properties-changed",G_CALLBACK(+[](GDBusProxy*,GVariant*,const gchar* const*,gpointer ptr){
        updateLock(*static_cast<App*>(ptr));
    }),&app);
    g_signal_connect(app.lockSession,"notify::g-name-owner",G_CALLBACK(+[](GObject*,GParamSpec*,gpointer ptr){
        updateLock(*static_cast<App*>(ptr));
    }),&app);
    updateLock(app);
}

void cleanupLockWatcher(App& app) {g_clear_object(&app.lockSession);}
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
    if(argc==2&&string_view(argv[1])==reopenAfterUpgrade){
        // Lock state may have changed while the old process shut down. This
        // is a restart, not an explicit user gesture, so verify the new
        // primary's state too and never present through a remote instance.
        if(!g_application_command_line_get_is_remote(commandLine)&&unlocked())showWindow();
        return 0;
    }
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
    app->upgrades.startInstalled([app](Fd){
        if(app->shuttingDown||!app->core)return;
        app->restart=true;
        app->reopenWindow=unlocked()&&app->core->windowVisible();
        // Normal shutdown cancels/drains outstanding native operations. Do not
        // replay queued sends or clipboard writes into the replacement process.
        cleanup(*app);g_application_quit(G_APPLICATION(app->gtk));
    });
}

void cleanup(App& app) {
    if (app.shuttingDown) return;
    app.shuttingDown = true;
    app.upgrades.stop();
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
void toggleSendProgress(){
    if(instance&&instance->core&&!instance->core->quitting)instance->core->progress.toggle();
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
    app.shortcuts.reset();app.tray.reset();
    app.core.reset();
    g_object_unref(app.gtk);
    instance = nullptr;
    if(app.restart){
        // The user-session singleton and tray are already gone. Validate the
        // final installed image once more in case dpkg rolled back during
        // shutdown. Do not resurrect a removed package.
        auto next=trustedGuiExecutable(installedGui,0);
        if(!next)return status;
        char* args[]={const_cast<char*>(installedGui),
            const_cast<char*>(app.reopenWindow?reopenAfterUpgrade:"--background"),nullptr};
        ::fexecve(next.get(),args,environ);
        std::perror("TailNova restart after package upgrade");
        return 1;
    }
    return status;
}
} // namespace tn
