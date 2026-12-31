// SPDX-License-Identifier: BSD-3-Clause
#include "core.hpp"
#include "icons.hpp"

namespace tn {
struct SendPicker::Session : std::enable_shared_from_this<Session> {
    SendPicker& owner;
    PathList paths;
    PeerKeys fixedTargets;
    string identity,session;uint64_t offer=0;std::optional<Payload> captured;
    bool capturing=false;
    GtkWindow* win = nullptr;
    GtkStack* stack=nullptr;GtkWidget *pane=nullptr,*previous=nullptr;
    GtkWidget *list = nullptr, *message = nullptr, *scroll = nullptr,*back=nullptr;
    GtkEventController* keys=nullptr;
    guint deadline = 0;
    bool wasActive = false, busy = false, populated = false;
    vector<ui::Device> shown;
    struct Row {GtkWidget *row,*name,*address;};
    std::map<string,Row> rows;

    Session(SendPicker& parent, PathList files, PeerKeys targets,string id,string token,uint64_t generation)
        : owner(parent), paths(std::move(files)), fixedTargets(std::move(targets)),identity(std::move(id)),session(std::move(token)),offer(generation) {}

    // Only this session may queue a payload. Escape/focus loss while reading
    // invalidates its weak reference. Do not close the focused surface until
    // GTK has finished reading the current Wayland clipboard offer.
    void choose(PeerKeys keys) {
        auto keep = shared_from_this();
        if (!win || keys.empty() || busy || locked || owner.core.quitting) return;
        busy = true;
        if (deadline) { g_source_remove(deadline); deadline = 0; }
        if (!paths.empty()) {
            Payload payload;
            payload.paths = std::move(paths);
            owner.core.queuePayload(std::move(payload), keys,identity,session);
            owner.close();
            return;
        }
        if(captured){owner.core.queuePayload(std::move(*captured),keys,identity,session);owner.close();return;}
        tn::captureClipboard([weak = weak_from_this(), keys = std::move(keys)](Payload payload, string error) {
            auto s = weak.lock();
            if (!s || !s->win || s->owner.core.quitting || locked) return;
            auto& core = s->owner.core;
            if (!error.empty()) core.notify(error, tr("发送失败", "Send failed"), true);
            else core.queuePayload(std::move(payload), keys,s->identity,s->session);
            s->owner.close();
        },offer,this);
    }

    void captureForPicker(){
        if(!win||capturing||captured||!paths.empty() )return;
        capturing=true;
        tn::captureClipboard([weak=weak_from_this()](Payload payload,string error){
            auto s=weak.lock();if(!s||!s->win||s->owner.core.quitting)return;
            s->capturing=false;
            if(!error.empty()){gtk_label_set_text(GTK_LABEL(s->message),error.c_str());return;}
            s->captured=std::move(payload);
            s->owner.devicesUpdated(s->owner.core.model);
        },offer,this);
    }
    void focusChanged() {
        if (!win) return;
        if (gtk_window_is_active(win)) {
            wasActive = true;
            if(fixedTargets.empty()&&paths.empty()&&!captured&&!capturing)captureForPicker();
            if (!fixedTargets.empty() && !busy && deadline) {
                g_source_remove(deadline);deadline=0;
            }
        } else if (wasActive) {
            owner.close();
        }
    }
};

// GTK emits notify::visible-child before completing the corresponding
// GtkSelectionModel change. Removing a page in that signal handler invalidates
// GTK's still-pending position/count notification. Retire the session now, but
// remove its hidden pane only after GTK has completed the selection change.
struct SendPicker::RetiredPane {
    GWeakRef stack{},pane{},previous{};
    guint source=0;
    RetiredPane(GtkStack* parent,GtkWidget* child,GtkWidget* back){
        g_weak_ref_init(&stack,G_OBJECT(parent));g_weak_ref_init(&pane,G_OBJECT(child));
        g_weak_ref_init(&previous,back?G_OBJECT(back):nullptr);
    }
    ~RetiredPane(){g_weak_ref_clear(&stack);g_weak_ref_clear(&pane);g_weak_ref_clear(&previous);}
    bool emitting(){
        auto* obj=static_cast<GObject*>(g_weak_ref_get(&stack));
        bool active=obj&&g_signal_get_invocation_hint(obj);
        if(obj)g_object_unref(obj);
        return active;
    }
    void remove(){
        auto* parent=static_cast<GObject*>(g_weak_ref_get(&stack));
        auto* child=static_cast<GObject*>(g_weak_ref_get(&pane));
        if(parent&&child&&gtk_widget_get_parent(GTK_WIDGET(child))==GTK_WIDGET(parent)){
            auto* back=static_cast<GObject*>(g_weak_ref_get(&previous));
            if(back&&gtk_stack_get_visible_child(GTK_STACK(parent))==GTK_WIDGET(child)&&
                gtk_widget_get_parent(GTK_WIDGET(back))==GTK_WIDGET(parent))
                gtk_stack_set_visible_child(GTK_STACK(parent),GTK_WIDGET(back));
            if(back)g_object_unref(back);
            gtk_stack_remove(GTK_STACK(parent),GTK_WIDGET(child));
        }
        if(child)g_object_unref(child);
        if(parent)g_object_unref(parent);
    }
};
GtkWindow* SendPicker::window() const { return current ? current->win : nullptr; }

void SendPicker::cancelDeferredOpen(){
    if(deferredOpen){g_source_remove(deferredOpen);deferredOpen=0;}
}
bool SendPicker::flushRetired(){
    auto pending=retired;
    if(!pending)return true;
    if(pending->source){
        if(pending->emitting())return false;
        g_source_remove(pending->source);pending->source=0;
        pending->remove();
    }
    retired.reset();return true;
}
void SendPicker::close(){
    cancelDeferredOpen();flushRetired();closeCurrent(false);
}
void SendPicker::closeCurrent(bool fromStackNotify) {
    auto s = std::move(current);
    if (!s) return;
    core.pickerVisibilityChanged();
    if (s->deadline) { g_source_remove(s->deadline); s->deadline = 0; }
    auto* win = s->win;
    s->win = nullptr;
    cancelClipboardCapture(s.get());
    // A stack transition or an external widget reference can keep old controls
    // alive after close. Disconnect every handler using the retired Session.
    g_signal_handlers_disconnect_by_data(win, s.get());
    if(s->list)g_signal_handlers_disconnect_by_data(s->list,s.get());
    if(s->back)g_signal_handlers_disconnect_by_data(s->back,s.get());
    if(s->keys)g_signal_handlers_disconnect_by_data(s->keys,s.get());
    if(s->stack){
        g_signal_handlers_disconnect_by_data(s->stack,s.get());
        if(fromStackNotify||g_signal_get_invocation_hint(s->stack)){
            auto pending=retired=std::make_shared<RetiredPane>(s->stack,s->pane,s->previous);
            pending->source=g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,+[](gpointer data)->gboolean{
                auto pending=*static_cast<std::shared_ptr<RetiredPane>*>(data);
                // Nested main loops during model notification must not remove
                // the page either. The next normal idle is safe.
                if(pending->emitting())return G_SOURCE_CONTINUE;
                pending->source=0;pending->remove();return G_SOURCE_REMOVE;
            },new std::shared_ptr<RetiredPane>(pending),+[](gpointer data){delete static_cast<std::shared_ptr<RetiredPane>*>(data);});
        }else{
            if(gtk_stack_get_visible_child(s->stack)==s->pane && s->previous)gtk_stack_set_visible_child(s->stack,s->previous);
            gtk_stack_remove(s->stack,s->pane);
        }
    }else gtk_window_destroy(win);
}

bool SendPicker::open(PathList paths, const string& token, PeerKeys fixedTargets,const string& identity,const string& session,uint64_t offer) {
    if (core.quitting || locked) return false;
    cancelDeferredOpen();
    if(!flushRetired()){
        // An immediate reopen from a nested stack signal must wait for the old
        // page to retire, otherwise we could create duplicate send-target pages.
        struct Open {SendPicker* picker;std::weak_ptr<int> life;PathList paths;string token;PeerKeys targets;string identity,session;uint64_t offer;};
        deferredOpen=g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,+[](gpointer data)->gboolean{
            auto& req=*static_cast<Open*>(data);
            if(!req.life.lock()||req.picker->core.quitting)return G_SOURCE_REMOVE;
            if(req.picker->retired&&req.picker->retired->emitting())return G_SOURCE_CONTINUE;
            req.picker->deferredOpen=0;
            bool choose=req.targets.empty();
            if(req.picker->open(std::move(req.paths),req.token,std::move(req.targets),req.identity,req.session,req.offer)&&choose)req.picker->core.refresh(true);
            return G_SOURCE_REMOVE;
        },new Open{this,core.lifetime(),std::move(paths),token,std::move(fixedTargets),identity,session,offer},+[](gpointer data){delete static_cast<Open*>(data);});
        return false;
    }
    if (current && !current->busy &&
        (current->paths != paths || current->fixedTargets != fixedTargets||current->identity!=identity||current->session!=session||current->offer!=offer)) close();
    if (current) {
        if (!token.empty()) gtk_window_set_startup_id(current->win, token.c_str());
        gtk_window_present(current->win);
        return false;
    }
    auto s = current = std::make_shared<Session>(*this, std::move(paths), std::move(fixedTargets),identity,session,offer);
    if(core.window && gtk_widget_get_visible(GTK_WIDGET(core.window)))
        s->stack=GTK_STACK(g_object_get_data(G_OBJECT(core.window),"tn-workspace-stack"));
    auto* win = s->win=s->stack?core.window:GTK_WINDOW(gtk_window_new());
    core.pickerVisibilityChanged();
    if(!s->stack)gtk_window_set_application(win, core.app);
    const bool chooser=s->fixedTargets.empty();
    if(!s->stack){gtk_window_set_decorated(win,TRUE);
    gtk_window_set_resizable(win,chooser);
    gtk_window_set_title(win, tr("发送到", "Send to"));}
    gtk_widget_add_css_class(GTK_WIDGET(win), "tn-window");
    auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(box,"tn-send-picker");
    for (auto set : {gtk_widget_set_margin_top, gtk_widget_set_margin_bottom,
                     gtk_widget_set_margin_start, gtk_widget_set_margin_end}) set(box, 8);
    if(s->stack){
        s->previous=gtk_stack_get_visible_child(s->stack);s->pane=box;
        gtk_stack_add_named(s->stack,box,"send-target");gtk_stack_set_visible_child(s->stack,box);
        g_signal_connect(s->stack,"notify::visible-child",G_CALLBACK(+[](GtkStack* stack,GParamSpec*,gpointer data){
            auto s=static_cast<Session*>(data);if(gtk_stack_get_visible_child(stack)!=s->pane)s->owner.closeCurrent(true);
        }),s.get());
        auto back=s->back=gtk_button_new_with_label(tr("取消发送","Cancel send"));gtk_widget_set_halign(back,GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(box),back);
        g_signal_connect_swapped(back,"clicked",G_CALLBACK(+[](Session* s){s->owner.close();}),s.get());
    }else gtk_window_set_child(win,box);
    auto* heading = gtk_label_new(s->fixedTargets.empty() ? tr("发送到", "Send to") :
                                                       tr("发送当前剪贴板", "Send current clipboard"));
    gtk_label_set_xalign(GTK_LABEL(heading), 0);
    gtk_widget_add_css_class(heading, "tn-send-picker-title");
    gtk_box_append(GTK_BOX(box), heading);
    gtk_widget_set_visible(heading,!s->stack);
    s->message = gtk_label_new(tr("正在获取设备…", "Loading devices…"));
    gtk_label_set_xalign(GTK_LABEL(s->message), 0);
    gtk_label_set_wrap(GTK_LABEL(s->message), TRUE);
    gtk_box_append(GTK_BOX(box), s->message);
    gtk_widget_set_visible(s->message, s->fixedTargets.empty());
    if(!chooser){
        auto* confirm=gtk_button_new_with_label(tr("确认发送当前剪贴板","Confirm sending current clipboard"));
        gtk_box_append(GTK_BOX(box),confirm);
        g_signal_connect_swapped(confirm,"clicked",G_CALLBACK(+[](Session* s){s->choose(s->fixedTargets);}),s.get());
    }

    s->list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(s->list), GTK_SELECTION_SINGLE);
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(s->list), TRUE);
    gtk_widget_add_css_class(s->list, "boxed-list");
    s->scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(s->scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(s->scroll,FALSE);
    gtk_widget_set_valign(s->scroll,GTK_ALIGN_START);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(s->scroll), 290);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(s->scroll), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(s->scroll), s->list);
    gtk_box_append(GTK_BOX(box), s->scroll);
    gtk_widget_set_visible(s->scroll, FALSE);
    if(!s->stack)gtk_window_set_default_size(win,chooser?360:240,-1);

    g_signal_connect(s->list, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, gpointer p) {
        auto* key = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "tn-peer-key"));
        if (key&&gtk_widget_is_sensitive(GTK_WIDGET(row))) static_cast<Session*>(p)->choose(PeerKeys{key});
    }), s.get());
    auto* keys = s->keys=gtk_event_controller_key_new();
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
    if (!s->fixedTargets.empty()) {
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
    if (!s || !s->fixedTargets.empty() || s->busy) return;
    if(!s->identity.empty()&&(model.identity!=s->identity||(!s->session.empty()&&model.session!=s->session))){
        // A transient Loading state is not an account change; never leave an old
        // selectable row active while checking a different epoch.
        while(auto* row=gtk_widget_get_first_child(s->list))gtk_list_box_remove(GTK_LIST_BOX(s->list),row);
        s->rows.clear();s->shown.clear();s->populated=false;
        gtk_widget_set_visible(s->scroll,FALSE);gtk_widget_set_visible(s->message,TRUE);
        gtk_label_set_text(GTK_LABEL(s->message),tr("账号或会话已切换，发送已取消。","Account or session changed. Send cancelled."));
        return;
    }
    if(s->paths.empty()&&!s->captured&&!s->identity.empty())return;
    const bool isText=s->captured&&s->captured->isText();
    vector<ui::Device> eligible;
    for(const auto& peer:model.devices)if(peer.canSend(isText))eligible.push_back(peer);
    if(eligible==s->shown&&s->populated)return;
    // Preserve row positions and keys while the picker is open. An offline
    // row becomes disabled rather than letting another device move under the
    // pointer. New devices append; the next picker opens in normal sort order.
    s->shown=std::move(eligible);
    for(auto& [key,entry]:s->rows)gtk_widget_set_sensitive(entry.row,FALSE);
    for(const auto& peer:s->shown){
        auto it=s->rows.find(peer.key);
        if(it==s->rows.end()){
            auto* row=gtk_list_box_row_new();
            auto* body=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,10);
            for(auto margin:{gtk_widget_set_margin_start,gtk_widget_set_margin_end})margin(body,10);
            for(auto margin:{gtk_widget_set_margin_top,gtk_widget_set_margin_bottom})margin(body,6);
            auto* icon=makeIcon(ui::deviceIcon(peer.mobile));
            gtk_widget_add_css_class(icon,"tn-peer-icon");
            gtk_widget_set_valign(icon,GTK_ALIGN_CENTER);gtk_box_append(GTK_BOX(body),icon);
            auto* names=gtk_box_new(GTK_ORIENTATION_VERTICAL,2);gtk_widget_set_hexpand(names,TRUE);
            auto* name=gtk_label_new(nullptr);
            gtk_label_set_xalign(GTK_LABEL(name),0);gtk_label_set_ellipsize(GTK_LABEL(name),PANGO_ELLIPSIZE_END);
            gtk_widget_add_css_class(name,"heading");gtk_box_append(GTK_BOX(names),name);
            auto* address=gtk_label_new(nullptr);gtk_label_set_xalign(GTK_LABEL(address),0);
            gtk_widget_add_css_class(address,"dim-label");gtk_label_set_ellipsize(GTK_LABEL(address),PANGO_ELLIPSIZE_END);
            gtk_box_append(GTK_BOX(names),address);gtk_box_append(GTK_BOX(body),names);
            gtk_box_append(GTK_BOX(body),makeIcon(ui::Icon::Next));
            gtk_widget_set_size_request(row,-1,58);gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row),body);
            g_object_set_data_full(G_OBJECT(row),"tn-peer-key",g_strdup(peer.key.c_str()),g_free);
            gtk_list_box_append(GTK_LIST_BOX(s->list),row);
            it=s->rows.emplace(peer.key,Session::Row{row,name,address}).first;
        }
        auto& entry=it->second;
        gtk_label_set_text(GTK_LABEL(entry.name),peer.name.empty()?peer.label.c_str():peer.name.c_str());
        gtk_label_set_text(GTK_LABEL(entry.address),peer.address.c_str());
        gtk_accessible_update_property(GTK_ACCESSIBLE(entry.row),GTK_ACCESSIBLE_PROPERTY_LABEL,peer.label.c_str(),-1);
        gtk_widget_set_sensitive(entry.row,TRUE);
    }
    s->populated=!s->shown.empty();
    gtk_widget_set_visible(s->message,!s->populated);
    gtk_widget_set_visible(s->scroll,!s->rows.empty());
    if(!s->populated)gtk_label_set_text(GTK_LABEL(s->message),model.unavailableReason(isText));

}
} // namespace tn
