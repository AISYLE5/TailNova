// SPDX-License-Identifier: BSD-3-Clause
#include "core.hpp"
#include <adwaita.h>
#include <cstdio>

namespace tn {
namespace {
constexpr auto styleSheet = R"CSS(
.tn-hero { padding: 4px 2px; }
.tn-hero-title { font-size: 24px; font-weight: bold; }
.tn-hero-subtitle { font-size: 13px; color: alpha(@window_fg_color, 0.64); }
.tn-dot { font-size: 11px; }
.tn-dot-online { color: #16a34a; }
.tn-dot-offline { color: #98a2b3; }
.tn-dot-error { color: #e5484d; }
.tn-hero-button { padding: 6px 12px; border-radius: 9999px; min-height: 34px; }
.tn-primary { background-color: #246bfd; color: #ffffff; }
.tn-primary:hover { background-color: #1b57d6; }
.tn-primary:active { background-color: #1748b3; }
.tn-primary:disabled { background-color: alpha(#246bfd, 0.22); color: alpha(#ffffff, 0.65); }
.tn-page list.boxed-list > row { border: none; box-shadow: none; }
)CSS";

void onRefreshClicked(GtkButton*, gpointer data) { static_cast<Core*>(data)->refresh(); }
void onSendClipboardClicked(GtkButton*, gpointer data) {
    auto* core = static_cast<Core*>(data);
    core->model.sendClipboard([&](const string& key) { core->captureClipboard(key); },
                              [&] { showSendPicker(*core, {}); });
}
void onSendPeerChosen(GtkListBox* list, GtkListBoxRow* row, gpointer data) {
    auto* core = static_cast<Core*>(data);
    GtkWidget* popover = gtk_widget_get_ancestor(GTK_WIDGET(row), GTK_TYPE_POPOVER);
    const char* key = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "tailnova-peer-key"));
    auto* paths = static_cast<PathList*>(g_object_get_data(G_OBJECT(list), "tailnova-paths"));
    if (key && paths) {
        Payload payload;
        payload.paths = std::move(*paths);
        core->queuePayload(std::move(payload), key);
    } else if (key) {
        core->captureClipboard(key);
    }
    if (popover) gtk_popover_popdown(GTK_POPOVER(popover));
}
} // namespace

void showSendPicker(Core& core, PathList paths) {
    GtkWidget* popover = gtk_popover_new();
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget* title = gtk_label_new(tr("选择发送设备", "Choose a send device"));
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_widget_add_css_class(title, "dim-label");
    gtk_widget_set_margin_start(title, 12);
    gtk_widget_set_margin_end(title, 12);
    gtk_widget_set_margin_top(title, 10);
    gtk_box_append(GTK_BOX(box), title);
    GtkWidget* list = gtk_list_box_new();
    if (!paths.empty())
        g_object_set_data_full(G_OBJECT(list), "tailnova-paths", new PathList(std::move(paths)),
                               [](gpointer p) { delete static_cast<PathList*>(p); });
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(list, "boxed-list");
    for (const auto& peer : core.model.devices) {
        GtkWidget* row = gtk_list_box_row_new();
        GtkWidget* label = gtk_label_new(peer.label.c_str());
        gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_margin_start(label, 12);
        gtk_widget_set_margin_end(label, 12);
        gtk_widget_set_margin_top(label, 10);
        gtk_widget_set_margin_bottom(label, 10);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), label);
        g_object_set_data_full(G_OBJECT(row), "tailnova-peer-key", g_strdup(peer.key.c_str()), g_free);
        gtk_list_box_append(GTK_LIST_BOX(list), row);
    }
    g_signal_connect(list, "row-activated", G_CALLBACK(onSendPeerChosen), &core);
    auto* scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 260);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), list);
    gtk_box_append(GTK_BOX(box), scroll);
    gtk_popover_set_child(GTK_POPOVER(popover), box);
    gtk_widget_set_size_request(popover, 300, -1);
    gtk_widget_set_parent(popover, core.sendClipboardButton);
    g_signal_connect_swapped(popover, "closed", G_CALLBACK(gtk_widget_unparent), popover);
    gtk_popover_popup(GTK_POPOVER(popover));
}

namespace {
void onPeerSelected(GObject* object, GParamSpec*, gpointer data) {
    auto* core = static_cast<Core*>(data);
    if (core->updatingUi) return;
    guint selected = adw_combo_row_get_selected(ADW_COMBO_ROW(object));
    if (selected == GTK_INVALID_LIST_POSITION) return;
    if (auto key = core->model.choice(int(selected), false)) core->setDefaultPeer(*key);
    else core->applyNetworkUi();
}

void onAutostartChanged(GObject* object, GParamSpec*, gpointer data) {
    auto* core = static_cast<Core*>(data);
    if (core->updatingUi) return;
    bool active = adw_switch_row_get_active(ADW_SWITCH_ROW(object));
    if (active != autostartEnabled()) core->setAutostart(active);
}

void receiveFolderChosen(GObject* source, GAsyncResult* result, gpointer data) {
    auto* core = static_cast<Core*>(data);
    auto* dialog = GTK_FILE_DIALOG(source);
    GError* error = nullptr;
    GFile* folder = gtk_file_dialog_select_folder_finish(dialog, result, &error);
    if (folder) {
        char* path = g_file_get_path(folder);
        if (path && !core->quitting) core->setReceiveDir(path);
        g_free(path);
        g_object_unref(folder);
    } else if (error && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED) && !core->quitting) {
        core->notify(error->message, tr("选择收件文件夹失败", "Could not choose the receive folder"), true);
    }
    g_clear_error(&error);
    g_object_unref(dialog);
}

void onChooseReceiveDir(GtkButton*, gpointer data) {
    auto* core = static_cast<Core*>(data);
    GtkFileDialog* dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, ui::chooseFolder.get());
    gtk_file_dialog_select_folder(dialog, core->window, nullptr, receiveFolderChosen, core);
}

void onEditShortcut(GtkButton*, gpointer) {
    // The desktop portal owns the binding, so editing happens in system settings.
    const char* candidates[][3] = {
        {"gnome-control-center", "keyboard", nullptr},
        {"systemsettings5", "kcm_keys", nullptr},
        {"systemsettings", "kcm_keys", nullptr},
    };
    for (auto& command : candidates) {
        GError* error = nullptr;
        if (g_spawn_async(nullptr, const_cast<char**>(command), nullptr,
                          GSpawnFlags(G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL |
                                      G_SPAWN_STDERR_TO_DEV_NULL),
                          nullptr, nullptr, nullptr, &error)) {
            g_clear_error(&error);
            return;
        }
        g_clear_error(&error);
    }
    showMessage(tr("请在系统设置的键盘快捷键中修改 TailNova 的快捷键。",
                   "Change the TailNova shortcut in your desktop keyboard settings."),
                tr("快捷键", "Shortcut"));
}

gboolean onCloseRequest(GtkWindow* window, gpointer data) {
    auto* core = static_cast<Core*>(data);
    if (core->quitting) return FALSE;
    gtk_widget_set_visible(GTK_WIDGET(window), FALSE);
    return TRUE;
}

void installStyle() {
    GtkCssProvider* provider = gtk_css_provider_new();
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(provider, styleSheet);
#else
    gtk_css_provider_load_from_data(provider, styleSheet, -1);
#endif
    GdkDisplay* display = gdk_display_get_default();
    if (display)
        gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(provider),
                                                   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

// One rounded card holding several rows, without a section heading.
GtkWidget* addCard(GtkWidget* page) {
    GtkWidget* list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(list, "boxed-list");
    gtk_widget_set_hexpand(list, TRUE);
    gtk_widget_set_margin_top(list, ui::gap);
    gtk_box_append(GTK_BOX(page), list);
    return list;
}

GtkWidget* button(const char* label, GCallback callback, Core* core, const char* css = nullptr) {
    GtkWidget* result = gtk_button_new_with_label(label);
    if (css) gtk_widget_add_css_class(result, css);
    g_signal_connect(result, "clicked", callback, core);
    return result;
}

GtkWidget* makeHero(Core& core) {
    GtkWidget* hero = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, ui::gap);
    gtk_widget_add_css_class(hero, "tn-hero");
    gtk_widget_set_valign(hero, GTK_ALIGN_CENTER);

    GtkWidget* texts = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(texts, TRUE);
    gtk_widget_set_valign(texts, GTK_ALIGN_CENTER);
    GtkWidget* heading = gtk_label_new(title);
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_widget_add_css_class(heading, "tn-hero-title");
    gtk_box_append(GTK_BOX(texts), heading);

    GtkWidget* status = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget* dot = gtk_label_new("●");
    gtk_widget_add_css_class(dot, "tn-dot");
    gtk_widget_add_css_class(dot, "tn-dot-offline");
    gtk_box_append(GTK_BOX(status), dot);
    GtkWidget* subtitle = gtk_label_new(core.model.subtitle.c_str());
    gtk_label_set_xalign(GTK_LABEL(subtitle), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(subtitle), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(subtitle, TRUE);
    gtk_widget_add_css_class(subtitle, "tn-hero-subtitle");
    gtk_box_append(GTK_BOX(status), subtitle);
    gtk_box_append(GTK_BOX(texts), status);
    gtk_box_append(GTK_BOX(hero), texts);

    GtkWidget* refresh = gtk_button_new_with_label(ui::refresh.get());
    gtk_widget_set_valign(refresh, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(refresh, tr("刷新 Tailscale 状态", "Refresh Tailscale status"));
    gtk_widget_add_css_class(refresh, "tn-hero-button");
    g_signal_connect(refresh, "clicked", G_CALLBACK(onRefreshClicked), &core);
    gtk_box_append(GTK_BOX(hero), refresh);

    core.refreshButton = refresh;
    core.heroDot = dot;
    core.heroSubtitle = subtitle;
    return hero;
}
struct GtkView {
    Core& core;
    GtkWidget* page;
    GtkWidget* list = nullptr;

    void header() { gtk_box_append(GTK_BOX(page), makeHero(core)); }
    void card(int, int) { list = addCard(page); }
    void row(const ui::Row& spec, int) {
        GtkWidget* widget = nullptr;
        auto label = spec.label.get();
        switch (spec.control) {
        case ui::Control::Device:
            core.peerRow = widget = adw_combo_row_new();
            g_signal_connect(widget, "notify::selected", G_CALLBACK(onPeerSelected), &core);
            break;
        case ui::Control::Folder:
        case ui::Control::Shortcut: {
            bool folder = spec.control == ui::Control::Folder;
            widget = adw_action_row_new();
            auto* change = button(ui::change.get(), folder ? G_CALLBACK(onChooseReceiveDir) :
                                  G_CALLBACK(onEditShortcut), &core);
            gtk_widget_set_valign(change, GTK_ALIGN_CENTER);
            adw_action_row_add_suffix(ADW_ACTION_ROW(widget), change);
            if (folder) core.receiveDirRow = widget;
            else {
                core.shortcutRow = widget;
                gtk_widget_set_tooltip_text(widget, tr("由桌面门户管理，可在系统设置中调整或取消。",
                    "Managed by the desktop portal. Change it in system settings."));
            }
            break;
        }
        case ui::Control::Autostart:
            core.autostartRow = widget = adw_switch_row_new();
            g_signal_connect(widget, "notify::active", G_CALLBACK(onAutostartChanged), &core);
            break;
        case ui::Control::Send: {
            auto* send = button(label, G_CALLBACK(onSendClipboardClicked), &core, "tn-primary");
            core.sendClipboardButton = send;
            gtk_widget_set_margin_top(send, 6);
            gtk_widget_set_margin_bottom(send, 6);
            gtk_widget_set_margin_start(send, 6);
            gtk_widget_set_margin_end(send, 6);
            widget = gtk_list_box_row_new();
            gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(widget), FALSE);
            gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(widget), send);
            break;
        }
        }
        if (spec.control != ui::Control::Send) {
            adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(widget), FALSE);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(widget), label);
        }
        if (spec.control != ui::Control::Shortcut)
            gtk_widget_set_size_request(widget, -1, spec.height);
        gtk_list_box_append(GTK_LIST_BOX(list), widget);
    }
};
} // namespace

void Core::toast(const string& body, bool error) {
    if (!toastOverlay || body.empty()) return;
    AdwToast* item = adw_toast_new(body.c_str());
    if (error) adw_toast_set_timeout(item, 6);
    adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(toastOverlay), item);
}

void Core::applyNetworkUi() {
    if (!window || updatingUi) return;
    updatingUi = true;
    gtk_label_set_text(GTK_LABEL(heroSubtitle), model.subtitle.c_str());
    for (auto css : {"tn-dot-online", "tn-dot-offline", "tn-dot-error"})
        gtk_widget_remove_css_class(heroDot, css);
    gtk_widget_add_css_class(heroDot, model.busy() ? "tn-dot-offline" :
                             model.state == ui::State::Connected ? "tn-dot-online" : "tn-dot-error");
    gtk_widget_set_sensitive(refreshButton, !model.busy());
    gtk_widget_set_sensitive(sendClipboardButton, model.available());
    gtk_widget_set_sensitive(peerRow, !model.busy());
    if (!model.busy()) {
        auto* rows = gtk_string_list_new(nullptr);
        for (int i = 0; i < model.rows(false); ++i)
            gtk_string_list_append(rows, model.label(i, false));
        adw_combo_row_set_model(ADW_COMBO_ROW(peerRow), G_LIST_MODEL(rows));
        g_object_unref(rows);
        adw_combo_row_set_selected(ADW_COMBO_ROW(peerRow), model.selected);
    }
    updatingUi = false;
}

void Core::applySettingsUi() {
    if (!window || updatingUi) return;
    updatingUi = true;
    if (autostartRow) adw_switch_row_set_active(ADW_SWITCH_ROW(autostartRow), autostartEnabled());
    if (receiveDirRow) {
        adw_action_row_set_subtitle(ADW_ACTION_ROW(receiveDirRow), settings.receiveDir.c_str());
        gtk_widget_set_tooltip_text(receiveDirRow, settings.receiveDir.c_str());
    }
    if (shortcutRow) {
        string label = shortcutText;
        if (!shortcutAvailable)
            label += " · " + string(tr("当前桌面不可用", "unavailable on this desktop"));
        adw_action_row_set_subtitle(ADW_ACTION_ROW(shortcutRow), label.c_str());
    }
    if (sendClipboardButton) {
        string tip = ui::send.get();
        if (shortcutAvailable) tip += " (" + shortcutText + ")";
        gtk_widget_set_tooltip_text(sendClipboardButton, tip.c_str());
    }
    updatingUi = false;
}

void buildWindow(Core& core) {
    installStyle();
    GtkWidget* window = adw_application_window_new(core.app);
    core.window = GTK_WINDOW(window);
    gtk_window_set_title(core.window, title);
    gtk_window_set_default_size(core.window, ui::defaultWidth, -1);
    g_signal_connect(window, "close-request", G_CALLBACK(onCloseRequest), &core);

    GtkWidget* overlay = adw_toast_overlay_new();
    core.toastOverlay = overlay;
    GtkWidget* toolbar = adw_toolbar_view_new();
    GtkWidget* header = adw_header_bar_new();
    adw_header_bar_set_show_title(ADW_HEADER_BAR(header), FALSE);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar), header);

    GtkWidget* page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_add_css_class(page, "tn-page");
    gtk_widget_set_margin_start(page, ui::inset);
    gtk_widget_set_margin_end(page, ui::inset);
    gtk_widget_set_margin_top(page, 4);
    gtk_widget_set_margin_bottom(page, ui::inset);
    GtkView view{core, page};
    ui::layout(view);

    GtkWidget* scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_hexpand(scroll, TRUE);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_widget_set_size_request(scroll, ui::minWidth, ui::minHeight);
    auto* column = ADW_CLAMP(adw_clamp_new());
    adw_clamp_set_unit(column, ADW_LENGTH_UNIT_PX);
    adw_clamp_set_maximum_size(column, ui::maxPageWidth);
    adw_clamp_set_tightening_threshold(column, ui::maxPageWidth);
    adw_clamp_set_child(column, page);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(column));
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar), scroll);
    adw_toast_overlay_set_child(ADW_TOAST_OVERLAY(overlay), toolbar);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(window), overlay);

    core.applyNetworkUi();
    core.applySettingsUi();
}
} // namespace tn
