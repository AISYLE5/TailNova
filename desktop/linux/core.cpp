// SPDX-License-Identifier: BSD-3-Clause
#include "core.hpp"
#include <glib/gstdio.h>
#include <sys/stat.h>
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/wayland/gdkwayland.h>
#endif

namespace tn {
Core::Core(GtkApplication* app)
    : app(app),
      settings(loadSettings()),
      queue([](const Job& job) { if (!stopped()) job.deliver(); },
            [this](const string& why) { sendFailed(why); }),
      listener([this](const string& text) { return commitClipboard(text); },
               [this](const string& why) { notify(why, tr("剪贴板", "Clipboard"), true); }) {
    shortcutText = acceleratorLabel(settings.hotkey);
}

Core::~Core() { shutdown(); }

void Core::start() {
    resetRuntime();
    queue.start();
    listener.start();
    systemBus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
    if (systemBus) {
        serviceWatch = g_dbus_connection_signal_subscribe(systemBus, "org.freedesktop.systemd1",
            "org.freedesktop.DBus.Properties", "PropertiesChanged", officialUnitPath,
            "org.freedesktop.systemd1.Unit", G_DBUS_SIGNAL_FLAGS_NONE,
            [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant*, gpointer data) {
                static_cast<Core*>(data)->updateBackend();
            }, this, nullptr);
        auto* subscribed = g_dbus_connection_call_sync(systemBus, "org.freedesktop.systemd1", "/org/freedesktop/systemd1",
            "org.freedesktop.systemd1.Manager", "Subscribe", nullptr, nullptr,
            G_DBUS_CALL_FLAGS_NONE, 1500, nullptr, nullptr);
        if (subscribed) g_variant_unref(subscribed);
    }
    watcher = std::make_unique<NetlinkWatcher>([this] {
        updateBackend();
        if (!locked && tailAdapter() != listener.binding) listener.rebind();
    });
    updateBackend();
}

void Core::shutdown() {
    if (quitting.exchange(true)) return;
    picker.close();
    if (window) g_object_set_data(G_OBJECT(window),"tn-account-core",nullptr);
    if (serviceWatch) g_dbus_connection_signal_unsubscribe(systemBus, serviceWatch);
    g_clear_object(&systemBus);
    requestStop();
    collector.reset();
    listener.stop();
    watcher.reset();
    if (refreshThread.joinable()) refreshThread.join();
    queue.stop();
}

void Core::refresh(bool quiet) {
    if (refreshing || quitting) return;
    if (refreshThread.joinable()) refreshThread.join();
    refreshing = true;
    if(!quiet){model={};applyNetworkUi();}
    refreshThread = std::thread([this] {
        struct Result { Core* self; ui::Devices model; };
        g_idle_add([](gpointer data) -> gboolean {
            std::unique_ptr<Result> result(static_cast<Result*>(data));
            if (!result->self->quitting) result->self->networkResult(std::move(result->model));
            return G_SOURCE_REMOVE;
        }, new Result{this, ui::Devices::load()});
    });
}

void Core::networkResult(ui::Devices result) {
    refreshing = false;
    model = std::move(result);
    model.select(settings.defaultPeer);
    applyNetworkUi();
    picker.devicesUpdated(model);
}

void Core::sendFailed(const string& why) {
    if (quitting || stopped()) return;
    notify(why.empty() ? ui::transferFailed.get() : why,
           tr("发送失败", "Send failed"), true);
}

void Core::setDefaultPeer(const string& key) {
    if (key == settings.defaultPeer) return;
    try {
        auto updated = settings;
        updated.defaultPeer = key;
        saveSettings(updated);
        settings = std::move(updated);
        model.select(key);
    } catch (const Error& error) {
        notify(error.what(), title, true);
    }
    applyNetworkUi();
}

void Core::queuePayload(Payload payload, const string& destination) {
    try {
        queue.push(Job{std::move(payload), destination});
        toast(tr("已加入发送队列。", "Added to the send queue."));
    } catch (const std::exception& exc) {
        sendFailed(exc.what());
    }
}

void Core::requestSend(PathList paths, const string& token) {
    if (quitting || locked) return;
    if (settings.defaultPeer.empty()) {
        if (picker.open(std::move(paths), token)) refresh(true);
        return;
    }
    if (!paths.empty()) {
        Payload payload;
        payload.paths = std::move(paths);
        queuePayload(std::move(payload), settings.defaultPeer);
        return;
    }
#ifdef GDK_WINDOWING_WAYLAND
    if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(GTK_WIDGET(window))) &&
        !gtk_window_is_active(window)) {
        // Use a short-lived, visible surface for the compositor-authorized
        // clipboard read; the preferences window stays exactly as it was.
        picker.open({}, token, settings.defaultPeer);
        return;
    }
#endif
    captureClipboard(settings.defaultPeer);
}

void Core::captureClipboard(const string& destination) {
    if (clipboardPending) return;
    clipboardPending = true;
    tn::captureClipboard([this, destination](Payload payload, string error) {
        clipboardPending = false;
        if (quitting) return;
        if (!error.empty()) {
            notify(error, tr("发送失败", "Send failed"), true);
            return;
        }
        queuePayload(std::move(payload), destination);
    });
}

bool Core::commitClipboard(const string& text) {
    struct Commit {
        string text;
        std::promise<bool> promise;
        Deadline until;
    };
    auto* commit = new Commit{text, {}, nowMs() + 5000};
    auto future = commit->promise.get_future();
    g_idle_add([](gpointer data) -> gboolean {
        auto* state = static_cast<Commit*>(data);
        bool ok = true;
        try {
            require(unlocked() && nowMs() < state->until);
            putClipboard(state->text);
        } catch (...) {
            ok = false;
        }
        state->promise.set_value(ok);
        delete state;
        return G_SOURCE_REMOVE;
    }, commit);
    if (future.wait_for(std::chrono::seconds(5)) != std::future_status::ready) return false;
    return future.get();
}

void Core::updateBackend() {
    if (quitting) return;
    auto current = activeBackend();
    if (source == current) return;
    source = current;
    startCollector(); // cancel the old long-lived Taildrop get before switching accounts
    listener.rebind();
    if (window) refresh(true);
}

void Core::startCollector() {
    collector.reset();
    if (source == Backend::Unavailable) return;
    collector = std::make_unique<FileCollector>(
        settings.receiveDir, [this](const string& why) {
            if (!quitting && !stopped()) notify(why, tr("自动收件", "Auto-receive"), true);
        }, source == Backend::Official);
    collector->start();
}

void Core::setReceiveDir(const string& directory) {
    if (directory.empty() || directory == settings.receiveDir) return;
    try {
        auto updated = settings;
        updated.receiveDir = directory;
        saveSettings(updated);
        settings = std::move(updated);
    } catch (const Error& error) {
        notify(error.what(), title, true);
        return;
    }
    startCollector();
    applySettingsUi();
}

void Core::setAutostart(bool enabled) {
    try {
        tn::setAutostart(enabled);
    } catch (const std::exception& exc) {
        notify(exc.what() && *exc.what() ? exc.what() : ui::autostartFailed.get(),
               tr("自动启动", "Autostart"), true);
    }
    applySettingsUi();
}

void Core::shortcutReady(bool available, const string& description) {
    shortcutAvailable = available;
    shortcutText = description.empty() ? acceleratorLabel(settings.hotkey) : description;
    applySettingsUi();
}

void Core::rebindClipboardListener() { listener.rebind(); }

void Core::notify(const string& body, const string& heading, bool error) {
    struct Message {
        Core* self;
        string body, heading;
        bool error;
    };
    g_idle_add([](gpointer data) -> gboolean {
        auto* message = static_cast<Message*>(data);
        Core* self = message->self;
        if (!self->quitting) {
            self->toast(message->body, message->error);
            if (message->error && self->app) {
                GNotification* note = g_notification_new(message->heading.c_str());
                g_notification_set_body(note, message->body.c_str());
                g_application_send_notification(G_APPLICATION(self->app), "message", note);
                g_object_unref(note);
            }
        }
        delete message;
        return G_SOURCE_REMOVE;
    }, new Message{this, body, heading, error});
}
} // namespace tn
