// SPDX-License-Identifier: BSD-3-Clause
#include "core.hpp"

namespace tn {
struct SendPicker::Session : std::enable_shared_from_this<Session> {
    SendPicker& owner;
    PathList paths;
    string fixedTarget;
    GtkWindow* win = nullptr;
    GtkStack* stack=nullptr;GtkWidget *pane=nullptr,*previous=nullptr;
    GtkWidget *list = nullptr, *message = nullptr, *scroll = nullptr;
    guint focusTimer = 0, deadline = 0;
    bool wasActive = false, busy = false, populated = false;

    Session(SendPicker& parent, PathList files, string target)
        : owner(parent), paths(std::move(files)), fixedTarget(std::move(target)) {}

    // Only this session may queue a payload. Escape/focus loss while reading
    // invalidates its weak reference. Do not close the focused surface until
    // GTK has finished reading the current Wayland clipboard offer.
    void choose(string key) {
        auto keep = shared_from_this();
        if (key.empty() || busy || locked || owner.core.quitting) return;
        busy = true;
        if (deadline) { g_source_remove(deadline); deadline = 0; }
        if (!paths.empty()) {
            Payload payload;
            payload.paths = std::move(paths);
            owner.core.queuePayload(std::move(payload), key);
            owner.close();
            return;
        }
        tn::captureClipboard([weak = weak_from_this(), key = std::move(key)](Payload payload, string error) {
            auto s = weak.lock();
            if (!s || !s->win || s->owner.core.quitting || locked) return;
            auto& core = s->owner.core;
            if (!error.empty()) core.notify(error, tr("发送失败", "Send failed"), true);
            else core.queuePayload(std::move(payload), key);
            s->owner.close();
        });
    }

    void focusChanged() {
        if (gtk_window_is_active(win)) {
            wasActive = true;
            if (!fixedTarget.empty() && !busy && !focusTimer) {
                // Allow GTK to finish dispatching the new seat selection.
                focusTimer = g_idle_add([](gpointer data) -> gboolean {
                    auto* s = static_cast<Session*>(data);
                    s->focusTimer = 0;
                    if (gtk_window_is_active(s->win)) s->choose(s->fixedTarget);
                    return G_SOURCE_REMOVE;
                }, this);
            }
        } else if (wasActive) {
            owner.close();
        }
    }
};

GtkWindow* SendPicker::window() const { return current ? current->win : nullptr; }

void SendPicker::close() {
    auto s = std::move(current);
    if (!s) return;
    if (s->focusTimer) { g_source_remove(s->focusTimer); s->focusTimer = 0; }
    if (s->deadline) { g_source_remove(s->deadline); s->deadline = 0; }
    auto* win = s->win;
    s->win = nullptr;
    g_signal_handlers_disconnect_by_data(win, s.get());
    if(s->stack){
        g_signal_handlers_disconnect_by_data(s->stack,s.get());
        if(gtk_stack_get_visible_child(s->stack)==s->pane && s->previous)gtk_stack_set_visible_child(s->stack,s->previous);
        gtk_stack_remove(s->stack,s->pane);
    }else gtk_window_destroy(win);
}

bool SendPicker::open(PathList paths, const string& token, string fixedTarget) {
    if (core.quitting || locked) return false;
    if (current && !current->busy &&
        (current->paths != paths || current->fixedTarget != fixedTarget)) close();
    if (current) {
        if (!token.empty()) gtk_window_set_startup_id(current->win, token.c_str());
        gtk_window_present(current->win);
        return false;
    }
    auto s = current = std::make_shared<Session>(*this, std::move(paths), std::move(fixedTarget));
    if(core.window && gtk_widget_get_visible(GTK_WIDGET(core.window)))
        s->stack=GTK_STACK(g_object_get_data(G_OBJECT(core.window),"tn-workspace-stack"));
    auto* win = s->win=s->stack?core.window:GTK_WINDOW(gtk_window_new());
    if(!s->stack)gtk_window_set_application(win, core.app);
    const bool chooser=s->fixedTarget.empty();
    if(!s->stack){gtk_window_set_decorated(win,chooser);
    gtk_window_set_resizable(win,chooser);
    gtk_window_set_title(win, tr("发送到", "Send to"));}
    gtk_widget_add_css_class(GTK_WIDGET(win), "tn-window");
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    for (auto set : {gtk_widget_set_margin_top, gtk_widget_set_margin_bottom,
                     gtk_widget_set_margin_start, gtk_widget_set_margin_end}) set(box, 8);
    if(s->stack){
        s->previous=gtk_stack_get_visible_child(s->stack);s->pane=box;
        gtk_stack_add_named(s->stack,box,"send-target");gtk_stack_set_visible_child(s->stack,box);
        g_signal_connect(s->stack,"notify::visible-child",G_CALLBACK(+[](GtkStack* stack,GParamSpec*,gpointer data){
            auto s=static_cast<Session*>(data);if(gtk_stack_get_visible_child(stack)!=s->pane)s->owner.close();
        }),s.get());
        auto back=gtk_button_new_with_label(tr("取消发送","Cancel send"));gtk_widget_set_halign(back,GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(box),back);
        g_signal_connect_swapped(back,"clicked",G_CALLBACK(+[](Session* s){s->owner.close();}),s.get());
    }else gtk_window_set_child(win,box);
    auto* heading = gtk_label_new(s->fixedTarget.empty() ? tr("发送到", "Send to") :
                                                       tr("正在发送剪贴板…", "Sending clipboard…"));
    gtk_label_set_xalign(GTK_LABEL(heading), 0);
    gtk_widget_add_css_class(heading, "dim-label");
    gtk_box_append(GTK_BOX(box), heading);
    gtk_widget_set_visible(heading,s->stack||!chooser); // the resizable chooser already has a native title bar
    s->message = gtk_label_new(tr("正在获取设备…", "Loading devices…"));
    gtk_label_set_xalign(GTK_LABEL(s->message), 0);
    gtk_label_set_wrap(GTK_LABEL(s->message), TRUE);
    gtk_box_append(GTK_BOX(box), s->message);
    gtk_widget_set_visible(s->message, s->fixedTarget.empty());

    s->list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(s->list), GTK_SELECTION_SINGLE);
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(s->list), TRUE);
    gtk_widget_add_css_class(s->list, "boxed-list");
    s->scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(s->scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(s->scroll,TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(s->scroll), 290);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(s->scroll), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(s->scroll), s->list);
    gtk_box_append(GTK_BOX(box), s->scroll);
    gtk_widget_set_visible(s->scroll, FALSE);
    if(!s->stack)gtk_window_set_default_size(win,chooser?320:190,-1);

    g_signal_connect(s->list, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, gpointer p) {
        auto* key = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "tn-peer-key"));
        if (key) static_cast<Session*>(p)->choose(key);
    }), s.get());
    auto* keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(keys), GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint,
                                                         GdkModifierType, gpointer p) -> gboolean {
        if (key != GDK_KEY_Escape) return FALSE;
        static_cast<Session*>(p)->owner.close();
        return TRUE;
    }), s.get());
    gtk_widget_add_controller(s->stack?box:GTK_WIDGET(win),keys);
    if(!s->stack)g_signal_connect(win, "close-request", G_CALLBACK(+[](GtkWindow*, gpointer p) -> gboolean {
        static_cast<Session*>(p)->owner.close();
        return TRUE;
    }), s.get());
    g_signal_connect(win, "notify::is-active", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer p) {
        static_cast<Session*>(p)->focusChanged();
    }), s.get());
    if (!token.empty()) gtk_window_set_startup_id(win, token.c_str());
    if (!s->fixedTarget.empty()) {
        s->deadline = g_timeout_add_seconds(3, [](gpointer data) -> gboolean {
            auto* s = static_cast<Session*>(data);
            s->deadline = 0;
            s->owner.core.notify(tr("未获得剪贴板焦点，请重新按快捷键。",
                                    "Could not focus the clipboard. Press the shortcut again."),
                                 tr("发送失败", "Send failed"), true);
            s->owner.close();
            return G_SOURCE_REMOVE;
        }, s.get());
    }
    gtk_window_present(win);
    if(s->stack)s->focusChanged();
    return true;
}

void SendPicker::devicesUpdated(const ui::Devices& model) {
    auto s = current;
    if (!s || !s->fixedTarget.empty() || s->populated || s->busy) return;
    if (!model.available()) {
        gtk_label_set_text(GTK_LABEL(s->message), model.unavailableReason());
        return;
    }
    s->populated = true;
    for (const auto& peer : model.devices) {
        auto* row = gtk_list_box_row_new();
        auto* label = gtk_label_new(peer.label.c_str());
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_tooltip_text(label,peer.label.c_str());
        gtk_widget_set_margin_start(label, 10); gtk_widget_set_margin_end(label, 10);
        gtk_widget_set_margin_top(label, 7); gtk_widget_set_margin_bottom(label, 7);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), label);
        g_object_set_data_full(G_OBJECT(row), "tn-peer-key", g_strdup(peer.key.c_str()), g_free);
        gtk_list_box_append(GTK_LIST_BOX(s->list), row);
    }
    gtk_widget_set_visible(s->message, FALSE);
    gtk_widget_set_visible(s->scroll, TRUE);
    if (auto* first = gtk_list_box_get_row_at_index(GTK_LIST_BOX(s->list), 0))
        gtk_widget_grab_focus(GTK_WIDGET(first));
}
} // namespace tn
