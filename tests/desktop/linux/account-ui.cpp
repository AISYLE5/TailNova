// Run under a disposable GTK display; never exercise a real account action.
#include "../../../desktop/linux/core.hpp"
#include "../../../desktop/common/workspace.hpp"
#include "gtk-fixture.hpp"
#include <adwaita.h>
#include <cassert>
#include <algorithm>
#include <mutex>
#include <future>
#include <glib/gstdio.h>

template <class Match> static GtkWidget *findWidget(GtkWidget *root, const Match &matches) {
    if (matches(root))
        return root;
    for (auto child = gtk_widget_get_first_child(root); child; child = gtk_widget_get_next_sibling(child))
        if (auto hit = findWidget(child, matches))
            return hit;
    return nullptr;
}
static GtkWidget *labelIn(GtkWidget *root, const char *text) {
    return findWidget(
        root, [&](GtkWidget *w) { return GTK_IS_LABEL(w) && !strcmp(gtk_label_get_text(GTK_LABEL(w)), text); });
}
static GtkWidget *entryIn(GtkWidget *root) {
    return findWidget(root, [](GtkWidget *w) { return GTK_IS_ENTRY(w); });
}
static GtkStack *workspace(tn::Core &core) {
    auto stack = GTK_STACK(g_object_get_data(G_OBJECT(core.window), "tn-workspace-stack"));
    assert(stack);
    return stack;
}

static bool updateButton(GtkWidget *w) {
    return findWidget(w, [](GtkWidget *button) {
        return GTK_IS_BUTTON(button) && !g_strcmp0(gtk_button_get_label(GTK_BUTTON(button)), "Check updates") &&
               gtk_widget_get_sensitive(button) && gtk_widget_get_visible(button);
    });
}
static std::string readClipboard(GtkWidget *widget) {
    std::string copied;
    bool done = false;
    std::pair<std::string *, bool *> result{&copied, &done};
    gdk_clipboard_read_text_async(
        gtk_widget_get_clipboard(widget), nullptr,
        +[](GObject *source, GAsyncResult *result, gpointer data) {
            auto *value = static_cast<std::pair<std::string *, bool *> *>(data);
            GError *error = nullptr;
            auto *text = gdk_clipboard_read_text_finish(GDK_CLIPBOARD(source), result, &error);
            assert(!error && text);
            *value->first = text;
            *value->second = true;
            g_free(text);
        },
        &result);
    assert(tn::gtkFixture::wait([&] { return done; }));
    return copied;
}

#include "sharing-ui.inc"
#include "send-ui.inc"

// Ask the actual StatusNotifierItem just as a desktop tray host would.
// The GTK launcher provides a private D-Bus for both system/session
// connections. A fake systemd unit is enabled in every case; only the exact
// actual state may report a conflict and no policy query/mutation is allowed.
static void checkOfficialConflict() {
    struct Fake {
        std::string active;
        int activeReads = 0, policyReads = 0;
    };
    Fake fake;
    auto *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    assert(bus);
    auto nameCall = [&](const char *method, GVariant *args) {
        auto *result = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                   "org.freedesktop.DBus", method, args, G_VARIANT_TYPE("(u)"),
                                                   G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, nullptr);
        assert(result);
        guint code = 0;
        g_variant_get(result, "(u)", &code);
        g_variant_unref(result);
        assert(code == 1);
    };
    nameCall("RequestName", g_variant_new("(su)", "org.freedesktop.systemd1", 4u));
    auto *unit = g_dbus_node_info_new_for_xml("<node><interface name='org.freedesktop.systemd1.Unit'>"
                                              "<property name='ActiveState' type='s' access='read'/>"
                                              "<property name='UnitFileState' type='s' access='read'/>"
                                              "</interface></node>",
                                              nullptr);
    assert(unit);
    auto *manager = g_dbus_node_info_new_for_xml(
        "<node><interface name='org.freedesktop.systemd1.Manager'>"
        "<method name='GetUnitFileState'><arg type='s' direction='in'/><arg type='s' direction='out'/></method>"
        "</interface></node>",
        nullptr);
    assert(manager);
    static const GDBusInterfaceVTable unitVtable{nullptr,
                                                 +[](GDBusConnection *, const gchar *, const gchar *,
                                                     const gchar *, const gchar *property, GError **,
                                                     gpointer data) -> GVariant * {
                                                     auto &f = *static_cast<Fake *>(data);
                                                     if (!strcmp(property, "ActiveState")) {
                                                         ++f.activeReads;
                                                         return g_variant_new_string(f.active.c_str());
                                                     }
                                                     if (!strcmp(property, "UnitFileState")) {
                                                         ++f.policyReads;
                                                         return g_variant_new_string("enabled");
                                                     }
                                                     assert(false);
                                                     return nullptr;
                                                 },
                                                 nullptr,
                                                 {}};
    static const GDBusInterfaceVTable managerVtable{
        +[](GDBusConnection *, const gchar *, const gchar *, const gchar *, const gchar *method, GVariant *,
            GDBusMethodInvocation *invocation, gpointer data) {
            auto &f = *static_cast<Fake *>(data);
            assert(!strcmp(method, "GetUnitFileState"));
            ++f.policyReads;
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(s)", "enabled"));
        },
        nullptr,
        nullptr,
        {}};
    auto unitId = g_dbus_connection_register_object(bus, tn::officialUnitPath, unit->interfaces[0], &unitVtable,
                                                    &fake, nullptr, nullptr);
    auto managerId = g_dbus_connection_register_object(bus, "/org/freedesktop/systemd1", manager->interfaces[0],
                                                       &managerVtable, &fake, nullptr, nullptr);
    assert(unitId && managerId);
    auto lookup = [&](bool expected) {
        auto result = std::async(std::launch::async, [] { return tn::officialServiceConflict(); });
        assert(tn::gtkFixture::wait(
            [&] { return result.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready; }));
        assert(result.get() == expected);
    };
    for (auto state : {"inactive", "failed", "", "active-extra", "ActiveState=active"}) {
        fake.active = state;
        lookup(false);
    }
    for (auto state : {"active", "activating", "deactivating", "reloading", "refreshing", "maintenance"}) {
        fake.active = state;
        lookup(true);
    }
    assert(fake.activeReads == 11 && fake.policyReads == 0);
    assert(g_dbus_connection_unregister_object(bus, unitId));
    lookup(false); // missing unit
    assert(fake.policyReads == 0);
    assert(g_dbus_connection_unregister_object(bus, managerId));
    nameCall("ReleaseName", g_variant_new("(s)", "org.freedesktop.systemd1"));
    g_dbus_node_info_unref(unit);
    g_dbus_node_info_unref(manager);
    g_object_unref(bus);
}
static void checkSettingsDefaults()
// The fixture's private config verifies the current schema only. Existing
// multi-device switches are retained while missing/invalid mode defaults.
{
    auto *dir = g_build_filename(g_get_user_config_dir(), "tailnova", nullptr);
    assert(g_mkdir_with_parents(dir, 0700) == 0);
    auto *path = g_build_filename(dir, "config.ini", nullptr);
    GKeyFile *file = g_key_file_new();
    g_key_file_set_string(file, "recipients", "42:pc", "42:one\n42:two");
    assert(g_key_file_save_to_file(file, path, nullptr));
    auto loaded = tn::loadSettings();
    assert((tn::loadAccountSelection("42:pc") == tn::PeerKeys{"42:one", "42:two"}) &&
           loaded.sendMode == tn::SendMode::ChooseEachTime);
    g_key_file_set_string(file, "general", "send_mode", "checked");
    assert(g_key_file_save_to_file(file, path, nullptr));
    loaded = tn::loadSettings();
    assert((tn::loadAccountSelection("42:pc") == tn::PeerKeys{"42:one", "42:two"}) && loaded.sendMode == tn::SendMode::Checked);
    g_key_file_set_string(file, "recipients", "42:pc", "");
    g_key_file_set_string(file, "general", "send_mode", "checked-other");
    assert(g_key_file_save_to_file(file, path, nullptr));
    loaded = tn::loadSettings();
    assert(loaded.selectedPeers.empty() && loaded.sendMode == tn::SendMode::ChooseEachTime);
    g_key_file_free(file);
    g_free(path);
    g_free(dir);
}

static void checkNetworkPreferences(tn::Core &core) {
    auto saved = core.model;
    tn::Network n;
    n.online = true;
    n.hasAccount = true;
    n.identity = "42:fixture";
    n.backend = "Running";
    n.pc = "100.64.0.1";
    n.ipv6 = "fd7a:115c:a1e0::1";
    n.exitNodes.push_back({"exit", "100.64.0.2", "", "Fixture exit", true});
    n.prefs = tn::NetworkPrefs{};
    n.prefs->acceptDNS = true;
    n.prefs->advertiseExit = true;
    core.model = tn::ui::Devices::from(std::move(n));
    core.applyNetworkUi();
    auto row = [&](tn::ui::Control k) { return core.networkRows[int(k) - tn::ui::networkFirst]; };
    assert(adw_switch_row_get_active(ADW_SWITCH_ROW(row(tn::ui::Control::AcceptDNS))));
    assert(adw_switch_row_get_active(ADW_SWITCH_ROW(row(tn::ui::Control::AdvertiseExit))));
    assert(!adw_switch_row_get_active(ADW_SWITCH_ROW(row(tn::ui::Control::ShieldsUp))));
    assert(!gtk_widget_is_sensitive(row(tn::ui::Control::SSH)));
    assert(!gtk_widget_is_sensitive(row(tn::ui::Control::WebClient)));
    core.model.sshSupported=core.model.webClientSupported=true;
    core.model.prefs->runSSH=core.model.prefs->runWebClient=true;
    core.applyNetworkUi();
    for(auto capability:{tn::ui::Control::SSH,tn::ui::Control::WebClient}){
        assert(gtk_widget_is_sensitive(row(capability)));
        assert(adw_switch_row_get_active(ADW_SWITCH_ROW(row(capability))));
    }
    assert(g_menu_model_get_n_items(gtk_menu_button_get_menu_model(GTK_MENU_BUTTON(core.exitButton))) == 2);
    for (auto control : {tn::ui::Control::IPv4, tn::ui::Control::IPv6, tn::ui::Control::AdminConsole,
                         tn::ui::Control::DNSConsole})
        assert(gtk_widget_get_sensitive(core.networkActions[int(control) - tn::ui::networkFirst]));
    auto bypass = core.networkActions[int(tn::ui::Control::BypassRoutes) - tn::ui::networkFirst];
    assert(!gtk_widget_get_sensitive(bypass)); // older core: field absent
    core.model.prefs->bypassRoutes = R"([{"name":"","enabled":true,"destination":"192.0.2.1/32","interface":"system","localNetwork":"","protocol":"all","ports":"*","when":"core"}])";
    core.applyNetworkUi();
    assert(gtk_widget_get_sensitive(bypass)); // preconfigure without an exit; no claim of activation
    assert(core.model.bypassState(0).empty());
    auto lan = row(tn::ui::Control::ExitLAN);
    assert(!gtk_widget_is_sensitive(lan) && !gtk_widget_is_sensitive(core.exitButton));
    core.model.prefs->advertiseExit = false;
    core.model.prefs->exitID = "exit";
    core.applyNetworkUi();
    assert(gtk_widget_is_sensitive(lan) && !gtk_widget_is_sensitive(row(tn::ui::Control::AdvertiseExit)));
    auto dns = row(tn::ui::Control::AcceptDNS);
    core.networkPending = true;
    core.networkFeedback.begin(tn::NetworkSetting::AcceptDNS, core.model.identity);
    core.applyNetworkUi();
    assert(gtk_widget_is_sensitive(lan));
    assert(!gtk_widget_is_sensitive(dns) && adw_switch_row_get_active(ADW_SWITCH_ROW(dns)));
    assert(!strcmp(adw_action_row_get_subtitle(ADW_ACTION_ROW(dns)), "Applying…"));
    assert(gtk_widget_has_css_class(dns, "tn-pending"));
    core.networkPending = false;
    core.networkFeedback.complete(false, "Permission denied");
    core.applyNetworkUi();
    assert(!gtk_widget_has_css_class(dns, "tn-pending"));
    assert(!strcmp(adw_action_row_get_subtitle(ADW_ACTION_ROW(dns)), "Permission denied"));
    assert(gtk_widget_is_sensitive(dns) && adw_switch_row_get_active(ADW_SWITCH_ROW(dns)));
    assert(gtk_widget_has_css_class(dns, "tn-failed") && !gtk_widget_has_css_class(lan, "tn-failed"));
    core.networkFeedback = {};
    assert(gtk_widget_get_sensitive(bypass));
    assert(std::string(adw_action_row_get_subtitle(ADW_ACTION_ROW(row(tn::ui::Control::BypassRoutes)))) ==
           core.model.bypassLabel());
    core.serviceConflict = true;
    core.applyNetworkUi();
    assert(gtk_widget_get_sensitive(bypass));
    core.serviceConflict = false;
    core.model.prefs->bypassRoutes = "[]";
    core.applyNetworkUi();
    assert(gtk_widget_get_sensitive(bypass)); // empty list is supported and clearable
    core.model = std::move(saved);
    core.applyNetworkUi();
}

static void checkRouteEditor(tn::Core &core, GtkStack *stack) {
    auto nav=core.navButtons[(int)tn::ui::Page::Settings];
    assert(gtk_widget_grab_focus(nav));
    g_signal_emit_by_name(nav, "clicked");
    assert(gtk_window_get_focus(GTK_WINDOW(core.window))==nav);
    assert(!strcmp(gtk_stack_get_visible_child_name(stack), "settings"));
    // Exercise the actual editor without dispatching any privileged network set.
    {
        auto saved = core.model;
        tn::Network fixture;
        fixture.online = true;
        fixture.hasAccount = true;
        fixture.identity = "42:fixture";
        fixture.protocol=tn::tailnovaProtocol;fixture.session=std::string(32,'a');
        fixture.backend = "Running";
        fixture.prefs = tn::NetworkPrefs{};
        fixture.prefs->links={{"eth0","198.51.100.5","198.51.100.0/24"}};
        fixture.prefs->bypassRoutes = R"([{"name":"","enabled":true,"destination":"192.0.2.1/32","interface":"system","localNetwork":"","protocol":"all","ports":"*","when":"core"}])";
        core.model = tn::ui::Devices::from(std::move(fixture));
        core.applyNetworkUi();
        auto edit = core.networkActions[int(tn::ui::Control::BypassRoutes) - tn::ui::networkFirst];
        assert(gtk_widget_get_sensitive(edit));
        g_signal_emit_by_name(edit, "clicked");
        assert(!strcmp(gtk_stack_get_visible_child_name(stack), "bypass"));
        auto rows = GTK_LIST_BOX(g_object_get_data(G_OBJECT(gtk_stack_get_visible_child(stack)), "tn-rules"));
        g_signal_emit_by_name(rows, "row-activated", gtk_list_box_get_row_at_index(rows, 0));
        assert(core.networkDialog);
        auto currentDialog=[&]()->AdwMessageDialog*{
            auto windows=gtk_window_get_toplevels();
            for(guint i=0;i<g_list_model_get_n_items(windows);++i){
                auto w=GTK_WINDOW(g_list_model_get_item(windows,i));
                if(ADW_IS_MESSAGE_DIALOG(w)&&gtk_window_get_transient_for(w)==core.window&&gtk_widget_get_visible(GTK_WIDGET(w)))
                    return ADW_MESSAGE_DIALOG(w);
                g_object_unref(w);
            }
            return nullptr;
        };
        auto dialog=currentDialog();
        assert(dialog&&adw_message_dialog_has_response(dialog,"delete"));
        auto widget=[&](const char* key){auto w=GTK_WIDGET(g_object_get_data(G_OBJECT(dialog),key));assert(w);return w;};
        auto name=widget("tn-name"),dst=widget("tn-destination"),device=widget("tn-interface"),local=widget("tn-local-network"),ports=widget("tn-ports");
        auto protocol=widget("tn-protocol"),activation=widget("tn-activation"),enabled=widget("tn-enabled");
        assert(tn::gtkFixture::wait([&]{return gtk_widget_get_mapped(dst)&&gtk_widget_get_width(dst)>0;}));
        auto grid=GTK_GRID(gtk_widget_get_parent(dst));
        for(auto field:{name,dst,device,local,ports,protocol,activation,enabled})assert(gtk_widget_get_parent(field)==GTK_WIDGET(grid));
        for(auto field:{name,dst,device,local,ports}){
            assert(GTK_IS_ENTRY(field)&&gtk_widget_get_mapped(field));
            graphene_rect_t current{},reference{};
            assert(gtk_widget_compute_bounds(field,GTK_WIDGET(grid),&current)&&gtk_widget_compute_bounds(dst,GTK_WIDGET(grid),&reference));
            assert(current.origin.x==reference.origin.x&&current.size.width==reference.size.width);
        }
        assert(GTK_IS_MENU_BUTTON(gtk_grid_get_child_at(grid,2,3))&&GTK_IS_MENU_BUTTON(gtk_grid_get_child_at(grid,2,4)));
        assert(!strcmp(gtk_editable_get_text(GTK_EDITABLE(dst)), "192.0.2.1/32"));
        auto set=[&](GtkWidget* field,const char* value){gtk_editable_set_text(GTK_EDITABLE(field),value);};
        auto canSave=[&]{return adw_message_dialog_get_response_enabled(dialog,"save");};
        set(dst,"192.0.2.1:443");assert(!canSave());
        set(dst,"198.51.100.42/24");assert(!canSave());
        set(dst,"198.51.100.0/24");assert(canSave());
        set(name,"office");
        set(device,"");assert(!canSave());
        set(device,"eth0");assert(canSave());
        set(local,"198.51.100.42/24");assert(!canSave());
        set(local,"198.51.100.0/24");assert(canSave());
        assert(!gtk_widget_get_sensitive(ports));
        gtk_drop_down_set_selected(GTK_DROP_DOWN(protocol),1);
        assert(gtk_widget_get_sensitive(ports));
        set(ports,"65536");assert(!canSave());
        set(ports,"443,1000-2000");assert(canSave());
        gtk_drop_down_set_selected(GTK_DROP_DOWN(activation),1);
        gtk_switch_set_active(GTK_SWITCH(enabled),FALSE);
        assert(canSave());
        adw_message_dialog_response(dialog, "cancel");
        assert(!core.networkDialog && !core.networkPending && core.model.prefs->bypassRoutes->find("192.0.2.1/32") != std::string::npos);
        g_object_unref(dialog);
        // Delete remains visible in the footer and still needs its own
        // confirmation; dismissing it must never submit a network edit.
        g_signal_emit_by_name(rows,"row-activated",gtk_list_box_get_row_at_index(rows,0));
        dialog=currentDialog();assert(dialog);
        adw_message_dialog_response(dialog,"delete");g_object_unref(dialog);
        auto confirmation=currentDialog();
        assert(confirmation&&core.networkDialog&&adw_message_dialog_has_response(confirmation,"delete"));
        adw_message_dialog_response(confirmation,"cancel");g_object_unref(confirmation);
        assert(!core.networkDialog&&!core.networkPending&&core.model.prefs->bypassRoutes->find("192.0.2.1/32")!=std::string::npos);

        gtk_stack_set_visible_child_name(stack,"settings");
        tn::gtkFixture::drain();
        core.model = std::move(saved);
        core.applyNetworkUi();
    }

    auto visibleTab = gtk_widget_get_ancestor(gtk_stack_get_visible_child(stack), GTK_TYPE_WINDOW);
    assert(visibleTab == GTK_WIDGET(core.window));
    assert(core.sidebar && gtk_widget_get_mapped(core.sidebar));
    for (auto *nav : core.navButtons)
        assert(nav && gtk_widget_get_mapped(nav) && !gtk_widget_get_has_tooltip(nav));
    assert(!gtk_stack_get_child_by_name(stack, "transfer") &&
           !strcmp(gtk_stack_get_visible_child_name(stack), "settings"));
    assert(gtk_widget_is_ancestor(core.receiveDirRow, gtk_stack_get_visible_child(stack)) &&
           gtk_widget_is_ancestor(core.shortcutRow, gtk_stack_get_visible_child(stack)));
}
static void checkPickerAndAccount(tn::Core &core, GtkStack *stack) {
    auto windowCount = g_list_model_get_n_items(gtk_window_get_toplevels());
    gtk_stack_set_visible_child_name(stack, "settings");
    assert(core.picker.open({}, {}));
    core.picker.devicesUpdated(core.model);
    assert(core.picker.window() == core.window && !strcmp(gtk_stack_get_visible_child_name(stack), "send-target"));
    auto oldPane = GTK_WIDGET(g_object_ref(gtk_stack_get_visible_child(stack)));
    auto oldCancel = labelIn(oldPane, "Cancel send");
    assert(oldCancel);
    auto oldCancelButton = gtk_widget_get_ancestor(oldCancel, GTK_TYPE_BUTTON);
    assert(oldCancelButton);
    gtk_stack_set_visible_child_name(stack, "settings");
    assert(!core.picker.window() && g_list_model_get_n_items(gtk_window_get_toplevels()) == windowCount);
    // Closing the picker from notify::visible-child retires the session now,
    // but must not remove the page until GTK completes its selection update.
    assert(gtk_widget_get_parent(oldPane) == GTK_WIDGET(stack));
    assert(core.picker.open({}, {})); // immediate reopen before the idle runs
    assert(core.picker.window() == core.window && gtk_widget_get_parent(oldPane) == nullptr);
    assert(gtk_stack_get_child_by_name(stack, "send-target") != oldPane);
    g_signal_emit_by_name(oldCancelButton, "clicked"); // stale control is inert
    assert(core.picker.window() == core.window);
    g_object_unref(oldPane);
    gtk_stack_set_visible_child_name(stack, "settings");
    assert(!core.picker.window());
    assert(tn::gtkFixture::wait([&] { return !gtk_stack_get_child_by_name(stack, "send-target"); }));
    // Asking for a recipient must not map Settings, create duplicate windows,
    // or change the default. Cancelling cannot send the clipboard or files.
    gtk_widget_set_visible(GTK_WIDGET(core.window), FALSE);
    assert(core.picker.open({}, {}));
    core.picker.devicesUpdated(core.model);
    auto *chooser = core.picker.window();
    assert(chooser && chooser != core.window && gtk_widget_get_visible(GTK_WIDGET(chooser)));
    assert(gtk_window_get_resizable(chooser));
    assert(!gtk_widget_get_visible(GTK_WIDGET(core.window)));
    assert(!gtk_window_get_transient_for(chooser));
    assert(!core.picker.open({}, {}) && core.picker.window() == chooser);
    gtk_window_close(chooser);
    assert(!core.picker.window() && !gtk_widget_get_visible(GTK_WIDGET(core.window)));
    assert(core.settings.selectedPeers.empty());
    gtk_window_present(core.window);
    gtk_stack_set_visible_child_name(stack, "settings");
    core.model.serviceReady = true;
    core.serviceConflict = true;
    core.applyNetworkUi();
    assert(gtk_widget_get_sensitive(core.accountButton) && gtk_widget_get_sensitive(core.coreUpdateButton));
    core.serviceConflict = false;
    core.model.state = tn::ui::State::Offline;
    core.model.signedIn = false;
    core.applyNetworkUi();
    assert(gtk_widget_get_sensitive(core.accountButton));
    assert(std::string(gtk_button_get_label(GTK_BUTTON(core.accountButton))) == "Sign in");
    core.model.signedIn = true;
    core.model.accountEmail = "me@example.test";
    core.applyNetworkUi();
    assert(std::string(adw_action_row_get_subtitle(ADW_ACTION_ROW(core.accountRow))) == "me@example.test");
    assert(std::string(gtk_button_get_label(GTK_BUTTON(core.accountButton))) == "Sign out");
    g_signal_emit_by_name(core.accountButton, "clicked");
    assert(!strcmp(gtk_stack_get_visible_child_name(stack), "signout"));
    assert(g_list_model_get_n_items(gtk_window_get_toplevels()) == windowCount);
    auto cancel = labelIn(gtk_stack_get_visible_child(stack), "Cancel");
    assert(cancel);
    g_signal_emit_by_name(gtk_widget_get_ancestor(cancel, GTK_TYPE_BUTTON), "clicked");
    assert(!core.accountPending && !strcmp(gtk_stack_get_visible_child_name(stack), "settings"));
    // Closing settings really releases the workspace. The next recipient
    // picker must work without a settings window, and reopening must not use
    // stale widget pointers or duplicate menus/CSS providers.
    assert(core.picker.open({}, {}));
    gtk_stack_set_visible_child_name(stack, "settings");
    assert(!core.picker.window() && gtk_stack_get_child_by_name(stack, "send-target"));
    GWeakRef vanished;
    g_weak_ref_init(&vanished, G_OBJECT(core.window));
    gtk_window_close(core.window); // destroy while retired-pane idle is pending
    assert(!core.window && !core.toastOverlay && !core.homeDevices && core.pageBodies.empty());
    assert(tn::gtkFixture::wait([&] {
        auto old = g_weak_ref_get(&vanished);
        if (!old)
            return true;
        g_object_unref(old);
        return false;
    }));
    g_weak_ref_clear(&vanished);
    assert(core.picker.open({}, {}));
    core.picker.devicesUpdated(core.model);
    assert(core.picker.window() && !core.window && !gtk_window_get_transient_for(core.picker.window()));
    core.picker.close();
    tn::buildWindow(core, g_getenv("TN_TEST_DRIVE_HELPER"));
    assert(core.window && core.homeDevices && core.pageBodies.size() == 4);
    core.applySettingsUi();
    core.applyNetworkUi();
    gtk_window_present(core.window);
    auto lastStack = workspace(core);
    assert(core.picker.open({}, {}));
    gtk_stack_set_visible_child_name(lastStack, "settings");
    assert(!core.picker.window() && gtk_stack_get_child_by_name(lastStack, "send-target"));
}
static void checkWorkspace(GtkApplication *app) {
    checkSettingsDefaults();
    DeliveryLog log;
    tn::Core core(app, [&](const tn::Job &job) { log.record(job); });
    tn::buildWindow(core, g_getenv("TN_TEST_DRIVE_HELPER"));
    assert(updateButton(GTK_WIDGET(core.window)));
    auto stack = workspace(core);
    checkProgress(app);
    assert(core.pageBodies.size()==4 && core.heroDots.size()==1);
    checkNetworkPreferences(core);
    checkSending(core, app, log);
    checkRouteEditor(core, stack);
    checkSharing(core, stack);
    checkPickerAndAccount(core, stack);
    core.shutdown();
    assert(!core.window);
    tn::gtkFixture::drain();
}

int main(int argc, char **argv) {
    if (!tn::gtkFixture::isolated() || !g_getenv("TN_TEST_DRIVE_HELPER"))
        return 2;
    // This fixture registers the application without g_application_run; name it before GTK initializes its recent
    // manager.
    g_set_prgname("tailnova-account-fixture");
    g_set_application_name("TailNova GTK Fixture");
    adw_init();
    checkOfficialConflict();
    auto *app = gtk_application_new("org.aisyle.TailNova.AccountFixture", G_APPLICATION_NON_UNIQUE);
    assert(g_application_register(G_APPLICATION(app), nullptr, nullptr));

    const char *mode = argc == 1 ? "" : argv[1];
    struct Scenario {
        const char *name;
        void (*run)(GtkApplication *);
    };
    const Scenario scenarios[] = {{"", checkWorkspace},
                                  {"--sharing-native-picker", checkNativePicker},
                                  {"--sharing-permissions", checkPermissions}};
    for (auto scenario : scenarios) {
        if (argc > 2 || strcmp(mode, scenario.name))
            continue;
        scenario.run(app);
        g_object_unref(app);
        printf("PASS GTK %s\n", *mode ? mode : "workspace");
        return 0;
    }
    fprintf(stderr, "Unknown GTK scenario: %s\n", mode);
    g_object_unref(app);
    return 2;
}
