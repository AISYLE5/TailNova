// SPDX-License-Identifier: BSD-3-Clause
#include "tray.hpp"
#include "../common/ui.hpp"

namespace tn {
namespace {
constexpr auto itemXml = R"XML(<node>
<interface name="org.kde.StatusNotifierItem">
  <property name="Category" type="s" access="read"/>
  <property name="Id" type="s" access="read"/>
  <property name="Title" type="s" access="read"/>
  <property name="Status" type="s" access="read"/>
  <property name="WindowId" type="i" access="read"/>
  <property name="IconName" type="s" access="read"/>
  <property name="IconThemePath" type="s" access="read"/>
  <property name="OverlayIconName" type="s" access="read"/>
  <property name="AttentionIconName" type="s" access="read"/>
  <property name="ItemIsMenu" type="b" access="read"/>
  <property name="Menu" type="o" access="read"/>
  <property name="IconPixmap" type="a(iiay)" access="read"/>
  <property name="ToolTip" type="(sa(iiay)ss)" access="read"/>
  <method name="Activate"><arg name="x" type="i" direction="in"/><arg name="y" type="i" direction="in"/></method>
  <method name="SecondaryActivate"><arg name="x" type="i" direction="in"/><arg name="y" type="i" direction="in"/></method>
  <method name="ContextMenu"><arg name="x" type="i" direction="in"/><arg name="y" type="i" direction="in"/></method>
</interface>
</node>)XML";

constexpr auto menuXml = R"XML(<node>
<interface name="com.canonical.dbusmenu">
  <property name="Version" type="u" access="read"/>
  <property name="TextDirection" type="s" access="read"/>
  <property name="Status" type="s" access="read"/>
  <property name="IconThemePath" type="as" access="read"/>
  <method name="GetLayout">
    <arg type="i" direction="in"/><arg type="i" direction="in"/><arg type="as" direction="in"/>
    <arg type="u" direction="out"/><arg type="(ia{sv}av)" direction="out"/>
  </method>
  <method name="GetGroupProperties">
    <arg type="ai" direction="in"/><arg type="as" direction="in"/><arg type="a(ia{sv})" direction="out"/>
  </method>
  <method name="GetProperty">
    <arg type="i" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/>
  </method>
  <method name="Event">
    <arg type="i" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="in"/><arg type="u" direction="in"/>
  </method>
  <method name="EventGroup">
    <arg type="a(isvu)" direction="in"/><arg type="ai" direction="out"/>
  </method>
  <method name="AboutToShow">
    <arg type="i" direction="in"/><arg type="b" direction="out"/>
  </method>
  <method name="AboutToShowGroup">
    <arg type="ai" direction="in"/><arg type="ai" direction="out"/><arg type="ai" direction="out"/>
  </method>
  <signal name="ItemsPropertiesUpdated"><arg type="a(ia{sv})"/><arg type="a(ia{sv})"/></signal>
  <signal name="LayoutUpdated"><arg type="u"/><arg type="i"/></signal>
</interface>
</node>)XML";

GVariant* emptyPixmaps() {
    return g_variant_new_array(G_VARIANT_TYPE("(iiay)"), nullptr, 0);
}

GVariant* itemAttrs(const char* label, bool separator = false,const char* icon=nullptr) {
    GVariantBuilder attrs;
    g_variant_builder_init(&attrs, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&attrs, "{sv}", "label", g_variant_new_string(label));
    g_variant_builder_add(&attrs, "{sv}", "enabled", g_variant_new_boolean(!separator));
    g_variant_builder_add(&attrs, "{sv}", "visible", g_variant_new_boolean(true));
    if (separator) g_variant_builder_add(&attrs, "{sv}", "type", g_variant_new_string("separator"));
    else if(icon)g_variant_builder_add(&attrs,"{sv}","icon-name",g_variant_new_string(icon));
    return g_variant_builder_end(&attrs);
}

GVariant* itemProperties(int id) {
    const char* icon=nullptr;
    switch(id){
    case ui::Open:icon="go-home-symbolic";break;
    case ui::Send:icon="mail-send-symbolic";break;
    case ui::Files:icon="document-open-symbolic";break;
    case ui::ReceiveFolder:icon="folder-open-symbolic";break;
    case ui::Progress:icon="view-list-symbolic";break;
    case ui::Quit:icon="application-exit-symbolic";break;
    }
    for (auto& item : ui::tray)
        if (item.action == id) return itemAttrs(item.label.get(), id == ui::Separator,icon);
    return itemAttrs("");
}

GVariant* menuLayout() {
    GVariantBuilder children;
    g_variant_builder_init(&children, G_VARIANT_TYPE("av"));
    for (auto& item : ui::tray) {
        GVariantBuilder nested;
        g_variant_builder_init(&nested, G_VARIANT_TYPE("av"));
        auto* entry = g_variant_new("(i@a{sv}@av)", int(item.action), itemProperties(item.action),
                                    g_variant_builder_end(&nested));
        g_variant_builder_add_value(&children, g_variant_new_variant(entry));
    }
    GVariantBuilder root;
    g_variant_builder_init(&root, G_VARIANT_TYPE("a{sv}"));
    return g_variant_new("(i@a{sv}@av)", 0, g_variant_builder_end(&root), g_variant_builder_end(&children));
}

void activateMenu(int id) {
    ui::activate(id, showWindow, sendClipboardFromUi, sendFilesFromUi, openReceiveFolderFromUi, showSendProgress, quitApplication);
}
} // namespace

Tray::Tray(string serviceName) : serviceName(std::move(serviceName)) {}

Tray::~Tray() { stop(); }

void Tray::watcherAppeared(GDBusConnection* connection, const gchar*, const gchar*, gpointer data) {
    auto* self = static_cast<Tray*>(data);
    g_dbus_connection_call(connection, "org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher",
                           "org.kde.StatusNotifierWatcher", "RegisterStatusNotifierItem",
                           g_variant_new("(s)", self->serviceName.c_str()), nullptr,
                           G_DBUS_CALL_FLAGS_NONE, -1, nullptr, nullptr, nullptr);
}

void Tray::start() {
    stop();
    GError* error = nullptr;
    bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (!bus) {
        g_clear_error(&error);
        return;
    }
    itemInfo = g_dbus_node_info_new_for_xml(itemXml, &error);
    if (!itemInfo) {
        g_clear_error(&error);
        stop();
        return;
    }
    menuInfo = g_dbus_node_info_new_for_xml(menuXml, &error);
    if (!itemInfo || !menuInfo) {
        g_clear_error(&error);
        stop();
        return;
    }
    static const GDBusInterfaceVTable itemTable{&Tray::itemMethod, &Tray::itemProperty, nullptr, {}};
    static const GDBusInterfaceVTable menuTable{&Tray::menuMethod, &Tray::menuProperty, nullptr, {}};
    itemRegistration = g_dbus_connection_register_object(
        bus, "/StatusNotifierItem", itemInfo->interfaces[0], &itemTable, this, nullptr, &error);
    if (!itemRegistration) g_clear_error(&error);
    menuRegistration = g_dbus_connection_register_object(
        bus, "/MenuBar", menuInfo->interfaces[0], &menuTable, this, nullptr, &error);
    if (!menuRegistration) g_clear_error(&error);
    if (!itemRegistration || !menuRegistration) {
        stop();
        return;
    }
    watcher = g_bus_watch_name_on_connection(
        bus, "org.kde.StatusNotifierWatcher", G_BUS_NAME_WATCHER_FLAGS_NONE,
        &Tray::watcherAppeared, nullptr, this, nullptr);
}

void Tray::stop() {
    if (watcher) {
        g_bus_unwatch_name(watcher);
        watcher = 0;
    }
    if (bus && itemRegistration) g_dbus_connection_unregister_object(bus, itemRegistration);
    if (bus && menuRegistration) g_dbus_connection_unregister_object(bus, menuRegistration);
    itemRegistration = menuRegistration = 0;
    if (itemInfo) g_dbus_node_info_unref(itemInfo);
    if (menuInfo) g_dbus_node_info_unref(menuInfo);
    itemInfo = menuInfo = nullptr;
    if (bus) {
        g_object_unref(bus);
        bus = nullptr;
    }
}

void Tray::itemMethod(GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar* method,
                      GVariant*, GDBusMethodInvocation* invocation, gpointer data) {
    (void)data;
    if (g_strcmp0(method, "Activate") == 0 || g_strcmp0(method, "ContextMenu") == 0 ||
        g_strcmp0(method, "SecondaryActivate") == 0) {
        showWindow();
        g_dbus_method_invocation_return_value(invocation, nullptr);
        return;
    }
    g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
                                          "Unknown StatusNotifierItem method");
}

GVariant* Tray::itemProperty(GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar* property,
                             GError**, gpointer data) {
    (void)data;
    if (g_strcmp0(property, "Category") == 0) return g_variant_new_string("ApplicationStatus");
    if (g_strcmp0(property, "Id") == 0) return g_variant_new_string("tailnova");
    if (g_strcmp0(property, "Title") == 0) return g_variant_new_string(title);
    if (g_strcmp0(property, "Status") == 0) return g_variant_new_string("Active");
    if (g_strcmp0(property, "WindowId") == 0) return g_variant_new_int32(0);
    if (g_strcmp0(property, "IconName") == 0) return g_variant_new_string("tailnova");
    if (g_strcmp0(property, "IconThemePath") == 0) return g_variant_new_string("");
    if (g_strcmp0(property, "OverlayIconName") == 0) return g_variant_new_string("");
    if (g_strcmp0(property, "AttentionIconName") == 0) return g_variant_new_string("");
    if (g_strcmp0(property, "ItemIsMenu") == 0) return g_variant_new_boolean(TRUE);
    if (g_strcmp0(property, "Menu") == 0) return g_variant_new_object_path("/MenuBar");
    if (g_strcmp0(property, "IconPixmap") == 0) return emptyPixmaps();
    if (g_strcmp0(property, "ToolTip") == 0)
        return g_variant_new("(s@a(iiay)ss)", "tailnova", emptyPixmaps(), title,
                             tr("Tailscale 剪贴板与 Taildrop 助手", "Tailscale clipboard and Taildrop companion"));
    return nullptr;
}

void Tray::menuMethod(GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar* method,
                      GVariant* parameters, GDBusMethodInvocation* invocation, gpointer) {
    if (g_strcmp0(method, "GetLayout") == 0) {
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(u@(ia{sv}av))", 1, menuLayout()));
    } else if (g_strcmp0(method, "GetGroupProperties") == 0) {
        GVariantBuilder properties;
        g_variant_builder_init(&properties, G_VARIANT_TYPE("a(ia{sv})"));
        g_variant_builder_add_value(&properties, g_variant_new("(i@a{sv})", 0, itemProperties(0)));
        for (auto& item : ui::tray)
            g_variant_builder_add_value(&properties, g_variant_new("(i@a{sv})", int(item.action),
                                                                  itemProperties(item.action)));
        g_dbus_method_invocation_return_value(invocation,
                                              g_variant_new("(@a(ia{sv}))", g_variant_builder_end(&properties)));
    } else if (g_strcmp0(method, "GetProperty") == 0) {
        gint id = 0;
        const gchar* name = nullptr;
        g_variant_get(parameters, "(i&s)", &id, &name);
        auto* props = g_variant_ref_sink(itemProperties(id));
        auto* value = g_variant_lookup_value(props, name, nullptr);
        g_dbus_method_invocation_return_value(invocation,
            g_variant_new("(v)", value ? value : g_variant_new_string(g_str_equal(name, "type") ? "standard" : "")));
        if (value) g_variant_unref(value);
        g_variant_unref(props);
    } else if (g_strcmp0(method, "Event") == 0) {
        gint id = 0;
        const gchar* event = nullptr;
        GVariant* data = nullptr;
        guint32 timestamp = 0;
        g_variant_get(parameters, "(i&s@vu)", &id, &event, &data, &timestamp);
        if (data) g_variant_unref(data);
        if (g_strcmp0(event, "clicked") == 0) activateMenu(id);
        g_dbus_method_invocation_return_value(invocation, nullptr);
    } else if (g_strcmp0(method, "EventGroup") == 0) {
        GVariantIter* events = nullptr;
        g_variant_get(parameters, "(a(isvu))", &events);
        GVariant* entry = nullptr;
        while ((entry = g_variant_iter_next_value(events))) {
            gint id = 0;
            const gchar* event = nullptr;
            GVariant* data = nullptr;
            guint32 timestamp = 0;
            g_variant_get(entry, "(i&s@vu)", &id, &event, &data, &timestamp);
            if (data) g_variant_unref(data);
            if (g_strcmp0(event, "clicked") == 0) activateMenu(id);
            g_variant_unref(entry);
        }
        g_variant_iter_free(events);
        GVariantBuilder errors;
        g_variant_builder_init(&errors, G_VARIANT_TYPE("ai"));
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(@ai)", g_variant_builder_end(&errors)));
    } else if (g_strcmp0(method, "AboutToShow") == 0) {
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(b)", FALSE));
    } else if (g_strcmp0(method, "AboutToShowGroup") == 0) {
        GVariantBuilder empty;
        g_variant_builder_init(&empty, G_VARIANT_TYPE("ai"));
        GVariant* first = g_variant_builder_end(&empty);
        g_variant_builder_init(&empty, G_VARIANT_TYPE("ai"));
        GVariant* second = g_variant_builder_end(&empty);
        g_dbus_method_invocation_return_value(invocation,
                                              g_variant_new("(@ai@ai)", first, second));
    } else {
        g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
                                              "Unknown DBusMenu method");
    }
}

GVariant* Tray::menuProperty(GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar* property,
                             GError**, gpointer) {
    if (g_strcmp0(property, "Version") == 0) return g_variant_new_uint32(3);
    if (g_strcmp0(property, "TextDirection") == 0) return g_variant_new_string("ltr");
    if (g_strcmp0(property, "Status") == 0) return g_variant_new_string("normal");
    if (g_strcmp0(property, "IconThemePath") == 0) return g_variant_new_strv(nullptr, 0);
    return nullptr;
}
} // namespace tn
