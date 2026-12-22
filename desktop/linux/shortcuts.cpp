// SPDX-License-Identifier: BSD-3-Clause
#include "shortcuts.hpp"
#include "../common/ui.hpp"

namespace tn {
namespace {
constexpr auto portalName = "org.freedesktop.portal.Desktop";
constexpr auto portalPath = "/org/freedesktop/portal/desktop";
constexpr auto shortcutsInterface = "org.freedesktop.portal.GlobalShortcuts";
constexpr auto shortcutId = "send-clipboard";

void onResponseStatic(GDBusConnection*, const gchar*, const gchar* path, const gchar*,
                      const gchar*, GVariant* parameters, gpointer data) {
    static_cast<Shortcuts*>(data)->response(path, parameters);
}

void onActivatedStatic(GDBusConnection*, const gchar*, const gchar*, const gchar*,
                       const gchar*, GVariant* parameters, gpointer data) {
    static_cast<Shortcuts*>(data)->activated("", parameters);
}
} // namespace

Shortcuts::Shortcuts(Callback activated, Status status)
    : callback(std::move(activated)), onStatus(std::move(status)) {}

Shortcuts::~Shortcuts() { stop(); }

void Shortcuts::setStatus(bool ready, const string& text) {
    g_debug("TailNova: shortcut portal %s (%s)", ready ? "ready" : "unavailable", text.c_str());
    if (onStatus) onStatus(ready, text);
}

void Shortcuts::fail(const string& reason) {
    stage = Stage::Failed;
    if (!reason.empty()) g_debug("TailNova: global shortcut unavailable: %s", reason.c_str());
    setStatus(false, label);
}

void Shortcuts::start(const string& accelerator) {
    stop();
    trigger = parseAccelerator(accelerator);
    label = acceleratorLabel(accelerator);
    if (trigger.empty()) {
        fail("invalid accelerator");
        return;
    }
    GError* error = nullptr;
    bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (!bus) {
        auto detail = error ? error->message : "";
        g_clear_error(&error);
        fail(detail);
        return;
    }
    requestSub = g_dbus_connection_signal_subscribe(
        bus, portalName, "org.freedesktop.portal.Request", "Response", nullptr, nullptr,
        G_DBUS_SIGNAL_FLAGS_NONE, onResponseStatic, this, nullptr);
    stage = Stage::Idle;
    requestCreate();
}

void Shortcuts::requestCreate() {
    pendingToken = "tailnova_create_" + std::to_string(++counter);
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&options, "{sv}", "handle_token", g_variant_new_string(pendingToken.c_str()));
    string sessionToken = "tailnova_session_" + std::to_string(counter);
    g_variant_builder_add(&options, "{sv}", "session_handle_token",
                          g_variant_new_string(sessionToken.c_str()));
    stage = Stage::Creating;
    g_dbus_connection_call(
        bus, portalName, portalPath, shortcutsInterface, "CreateSession",
        g_variant_new("(a{sv})", &options), G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, 30000,
        nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
            auto* self = static_cast<Shortcuts*>(data);
            GError* error = nullptr;
            GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
            if (!reply) {
                auto detail = error ? error->message : "";
                g_clear_error(&error);
                if (self->stage == Stage::Creating) self->fail(detail);
                return;
            }
            g_variant_unref(reply);
        }, this);
}

void Shortcuts::requestBind() {
    pendingToken = "tailnova_bind_" + std::to_string(++counter);
    GVariantBuilder shortcuts;
    g_variant_builder_init(&shortcuts, G_VARIANT_TYPE("a(sa{sv})"));
    GVariantBuilder values;
    g_variant_builder_init(&values, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&values, "{sv}", "description",
                          g_variant_new_string(ui::send.get()));
    g_variant_builder_add(&values, "{sv}", "preferred_trigger", g_variant_new_string(trigger.c_str()));
    g_variant_builder_add(&shortcuts, "(sa{sv})", shortcutId, &values);
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&options, "{sv}", "handle_token", g_variant_new_string(pendingToken.c_str()));
    stage = Stage::Binding;
    g_dbus_connection_call(
        bus, portalName, portalPath, shortcutsInterface, "BindShortcuts",
        g_variant_new("(oa(sa{sv})sa{sv})", sessionPath.c_str(), &shortcuts, "", &options),
        G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, 30000, nullptr,
        [](GObject* source, GAsyncResult* result, gpointer data) {
            auto* self = static_cast<Shortcuts*>(data);
            GError* error = nullptr;
            GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
            if (!reply) {
                auto detail = error ? error->message : "";
                g_clear_error(&error);
                if (self->stage == Stage::Binding) self->fail(detail);
                return;
            }
            g_variant_unref(reply);
        }, this);
}

void Shortcuts::response(const string& path, GVariant* parameters) {
    if (stage != Stage::Creating && stage != Stage::Binding) return;
    if (!g_str_has_suffix(path.c_str(), ("/" + pendingToken).c_str())) return;
    guint32 result = 1;
    GVariant* results = nullptr;
    g_variant_get(parameters, "(u@a{sv})", &result, &results);
    Finally unref{[&] { if (results) g_variant_unref(results); }};
    if (result != 0) {
        fail("portal request was cancelled");
        return;
    }
    if (stage == Stage::Creating) {
        const char* handle = nullptr;
        if (g_variant_lookup(results, "session_handle", "&s", &handle) && handle && *handle) {
            sessionPath = handle;
        } else if (g_variant_lookup(results, "session_handle", "&o", &handle) && handle && *handle) {
            sessionPath = handle;
        }
        if (sessionPath.empty()) {
            fail("portal returned no session handle");
            return;
        }
        sessionSub = g_dbus_connection_signal_subscribe(
            bus, portalName, shortcutsInterface, "Activated", portalPath, nullptr,
            G_DBUS_SIGNAL_FLAGS_NONE, onActivatedStatic, this, nullptr);
        requestBind();
        return;
    }
    // BindShortcuts response: report the trigger description chosen by the desktop.
    string description = label;
    bool bound = false;
    GVariant* shortcuts = nullptr;
    if (g_variant_lookup(results, "shortcuts", "@a(sa{sv})", &shortcuts) && shortcuts) {
        Finally freeShortcuts{[&] { g_variant_unref(shortcuts); }};
        GVariantIter iter;
        g_variant_iter_init(&iter, shortcuts);
        const char* id = nullptr;
        GVariant* values = nullptr;
        while (g_variant_iter_next(&iter, "(&s@a{sv})", &id, &values)) {
            if (g_strcmp0(id, shortcutId) == 0) {
                bound = true;
                const char* triggerDescription = nullptr;
                if (g_variant_lookup(values, "trigger_description", "&s", &triggerDescription) &&
                    triggerDescription && *triggerDescription)
                    description = triggerDescription;
            }
            g_variant_unref(values);
        }
    }
    if (!bound) {
        fail("portal did not bind the shortcut");
        return;
    }
    stage = Stage::Ready;
    setStatus(true, description);
}

void Shortcuts::activated(const string&, GVariant* parameters) {
    if (stage != Stage::Ready) return;
    const char* handle = nullptr;
    const char* id = nullptr;
    if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(osta{sv})"))) return;
    g_variant_get_child(parameters, 0, "&o", &handle);
    g_variant_get_child(parameters, 1, "&s", &id);
    if (sessionPath == handle && g_strcmp0(id, shortcutId) == 0 && callback) {
        GVariant* options = g_variant_get_child_value(parameters, 3);
        const char* token = nullptr;
        g_variant_lookup(options, "activation_token", "&s", &token);
        callback(token ? token : "");
        g_variant_unref(options);
    }
}

void Shortcuts::stop() {
    if (requestSub) {
        g_dbus_connection_signal_unsubscribe(bus, requestSub);
        requestSub = 0;
    }
    if (sessionSub) {
        g_dbus_connection_signal_unsubscribe(bus, sessionSub);
        sessionSub = 0;
    }
    if (bus) {
        g_object_unref(bus);
        bus = nullptr;
    }
    stage = Stage::Idle;
    sessionPath.clear();
    pendingToken.clear();
}
} // namespace tn
