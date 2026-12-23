// SPDX-License-Identifier: BSD-3-Clause
#include "core.hpp"
#include <adwaita.h>
#include "../common/workspace.hpp"
#include "taildrive-tutorial.hpp"
#include <cstring>
#include <cstdio>
#include <algorithm>

namespace tn {
namespace {
GtkWidget* addCard(GtkWidget* page);
#include "drive-pane.inc"
// This provider is installed on TailNova's display only. Do not change the
// user's GNOME accent, shell, file portal or other applications.
constexpr auto lightPalette = R"CSS(
@define-color tn_bg #ffffff;
@define-color tn_panel #ffffff;
@define-color tn_text #191919;
@define-color tn_muted #606060;
@define-color tn_edge #d6d6d6;
@define-color tn_control #ededed;
@define-color tn_hover #dedede;
@define-color tn_active #d1d1d1;
@define-color tn_accent #343434;
@define-color tn_inverse #ffffff;
@define-color tn_online #187546;
@define-color tn_error #b3292d;
)CSS";
constexpr auto darkPalette = R"CSS(
@define-color tn_bg #000000;
@define-color tn_panel #101010;
@define-color tn_text #f5f5f5;
@define-color tn_muted #b8b8b8;
@define-color tn_edge #494949;
@define-color tn_control #383838;
@define-color tn_hover #464646;
@define-color tn_active #535353;
@define-color tn_accent #e2e2e2;
@define-color tn_inverse #191919;
@define-color tn_online #61d399;
@define-color tn_error #ff8689;
)CSS";
constexpr auto styleSheet = R"CSS(
.tn-work-row {padding:10px 14px;border-radius:8px;}
.tn-window .boxed-list .tn-work-row {background:transparent;box-shadow:none;border:none;}
.tn-window stackswitcher {margin:5px;}
.tn-window .tn-narrow-tabs {margin:0 8px 4px;}
.tn-window .tn-narrow-tabs button {min-width:0;padding:3px 12px;}
.tn-window label.tn-policy-address link { color: @tn_text; text-decoration-line: underline; }
.tn-window .tn-empty {padding:16px 14px; background:@tn_panel; border-radius:10px; border:1px solid @tn_edge;}
.tn-window button.tn-action {padding:5px 12px; border-radius:7px;}
.tn-window button.tn-share-tab { background-color: transparent; color: @tn_muted; }
.tn-window button.tn-share-tab:hover { background-color: @tn_control; color: @tn_text; }
.tn-window button.tn-share-tab.tn-current, .tn-window .tn-share-list > row:selected { background-color: @tn_active; color: @tn_text; }

.tn-window, .tn-window headerbar, .tn-window toolbarview { background-color: @tn_bg; color: @tn_text; }
.tn-window .boxed-list, .tn-window popover > contents {
  background-color: @tn_panel; color: @tn_text; border-color: @tn_edge;
}
.tn-window .boxed-list > row { background-color: transparent; color: @tn_text; }
.tn-window .boxed-list > row.activatable:hover, .tn-window modelbutton:hover { background-color: @tn_control; }
.tn-window .subtitle, .tn-hero-subtitle { color: @tn_muted; }
.tn-window button, .tn-window button.suggested-action, .tn-window button.destructive-action {
  background-image: none; background-color: @tn_control; color: @tn_text;
  border-color: @tn_edge; box-shadow: none;
}
.tn-window button:hover { background-color: @tn_hover; }
.tn-window button:active, .tn-window button:checked { background-color: @tn_active; }
.tn-window switch { background-image: none; background-color: @tn_muted; color: @tn_panel; }
.tn-window switch:checked, .tn-window check:checked, .tn-window radio:checked {
  background-image: none; background-color: @tn_accent; color: @tn_inverse; border-color: @tn_accent;
}
.tn-window switch slider { background-image: none; background-color: @tn_panel; }
.tn-window switch:checked slider { background-color: @tn_inverse; }
.tn-window :focus-visible { outline-color: @tn_accent; }
.tn-window selection { background-color: @tn_accent; color: @tn_inverse; }
.tn-hero { padding: 4px 2px; }
.tn-hero-title { font-size: 24px; font-weight: bold; }
.tn-hero-subtitle { font-size: 13px; }
.tn-dot { font-size: 11px; }
.tn-dot-online { color: @tn_online; }
.tn-dot-offline { color: @tn_muted; }
.tn-dot-error { color: @tn_error; }
.tn-page list.boxed-list > row { border: none; box-shadow: none; }
)CSS";

struct AccountWait { GWeakRef window; };
void startAccount(Core& c,bool logout) {
    if(c.accountPending || c.quitting || activeBackend()!=Backend::Private)return;
    GError* e=nullptr;
    auto p=g_subprocess_new(GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_SILENCE|G_SUBPROCESS_FLAGS_STDERR_SILENCE),&e,
        "/usr/lib/tailnova/core/tailscale","--tailnova-gui-account",logout?"logout":"login",nullptr);
    if(!p){c.toast(tr("无法启动内置账号服务。","Could not start the built-in account helper."),true);g_clear_error(&e);return;}
    c.accountPending=true;c.applyNetworkUi();
    auto w=new AccountWait;g_weak_ref_init(&w->window,G_OBJECT(c.window));
    g_subprocess_wait_check_async(p,nullptr,[](GObject* obj,GAsyncResult* r,gpointer data){
        auto* w=static_cast<AccountWait*>(data);auto o=g_weak_ref_get(&w->window);
        bool ok=g_subprocess_wait_check_finish(G_SUBPROCESS(obj),r,nullptr);
        if(o){auto* core=static_cast<Core*>(g_object_get_data(G_OBJECT(o),"tn-account-core"));
            if(core&&!core->quitting){core->accountPending=false;core->applyNetworkUi();core->refresh();
                core->toast(ok?tr("账号状态已更新。","Account status updated."):
                    tr("操作未完成。请检查系统授权、网络和默认浏览器后重试。","Not completed. Check system authorization, connectivity and the default browser."),!ok);}
            g_object_unref(o);}
        g_weak_ref_clear(&w->window);delete w;
    },w);
    g_object_unref(p);
}
void onAccount(GtkButton*,gpointer data) {
    auto& c=*static_cast<Core*>(data);
    if(c.accountPending||c.model.official||!c.model.serviceReady)return;
    if(!c.model.signedIn){startAccount(c,false);return;}
    auto stack=GTK_STACK(g_object_get_data(G_OBJECT(c.window),"tn-workspace-stack"));if(!stack)return;
    auto pane=gtk_stack_get_child_by_name(stack,"signout");
    if(!pane){
        pane=gtk_box_new(GTK_ORIENTATION_VERTICAL,12);gtk_widget_set_margin_top(pane,28);
        gtk_widget_set_margin_start(pane,24);gtk_widget_set_margin_end(pane,24);
        DrivePane::label(GTK_BOX(pane),tr("退出账号？","Sign out of this device?"),"title-1");
        DrivePane::label(GTK_BOX(pane),tr("这台设备会断开连接，下次使用需要重新登录。","This device will disconnect and must sign in again."),"dim-label");
        auto actions=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,10);gtk_box_append(GTK_BOX(pane),actions);
        for(int i=0;i<2;++i){
            auto button=gtk_button_new_with_label(i?tr("退出登录","Sign out"):tr("取消","Cancel"));
            if(i)g_object_set_data(G_OBJECT(button),"tn-confirm",GINT_TO_POINTER(1));
            gtk_box_append(GTK_BOX(actions),button);
            g_signal_connect(button,"clicked",G_CALLBACK(+[](GtkButton* b,gpointer user){
                auto& c=*static_cast<Core*>(user);auto stack=GTK_STACK(g_object_get_data(G_OBJECT(c.window),"tn-workspace-stack"));
                auto pane=gtk_stack_get_visible_child(stack);
                const char* observed=(const char*)g_object_get_data(G_OBJECT(pane),"tn-account-email");
                bool proceed=g_object_get_data(G_OBJECT(b),"tn-confirm")&&observed&&c.model.accountEmail==observed;
                gtk_stack_set_visible_child_name(stack,"settings");
                if(proceed&&c.model.signedIn&&!c.model.official&&!c.accountPending)startAccount(c,true);
            }),&c);
        }
        gtk_stack_add_named(stack,pane,"signout");
    }
    g_object_set_data_full(G_OBJECT(pane),"tn-account-email",g_strdup(c.model.accountEmail.c_str()),g_free);
    gtk_stack_set_visible_child(stack,pane);
}
void onVersionCheck(GtkButton* button,gpointer data) {
    auto& core=*static_cast<Core*>(data);GError* e=nullptr;
    bool app=g_object_get_data(G_OBJECT(button),"tn-app-version-check")!=nullptr;
    if(!app && activeBackend()!=Backend::Private){
        core.toast(tr("请通过官方 Tailscale 更新，或在服务就绪后重试。","Update through official Tailscale, or retry once the service is ready."),true);
        return;
    }
    const char* lang=tr("--ui-zh","--ui-en");
    const char* appArgs[]={"/usr/lib/tailnova/tailnova-update","--tailnova-gui-app-check",ui::appVersion(),lang,nullptr};
    const char* coreArgs[]={"/usr/lib/tailnova/tailnova-update","update",lang,nullptr};
    auto p=g_subprocess_newv(app?appArgs:coreArgs,GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_SILENCE|G_SUBPROCESS_FLAGS_STDERR_SILENCE),&e);
    if(!p){g_clear_error(&e);core.toast(tr("无法打开更新器。","Could not open the updater."),true);return;}
    gtk_widget_set_sensitive(GTK_WIDGET(button),FALSE);auto w=new GWeakRef;g_weak_ref_init(w,G_OBJECT(button));
    g_subprocess_wait_async(p,nullptr,[](GObject* obj,GAsyncResult* r,gpointer data){g_subprocess_wait_finish(G_SUBPROCESS(obj),r,nullptr);
        auto w=static_cast<GWeakRef*>(data);auto o=g_weak_ref_get(w);
        if(o){
            gtk_widget_set_sensitive(GTK_WIDGET(o),TRUE);
            auto root=gtk_widget_get_root(GTK_WIDGET(o));
            if(root&&!g_object_get_data(G_OBJECT(o),"tn-app-version-check")){
                auto* core=static_cast<Core*>(g_object_get_data(G_OBJECT(root),"tn-account-core"));
                if(core&&!core->quitting)core->refresh();
            }
            g_object_unref(o);
        }
        g_weak_ref_clear(w);delete w;
    },w);g_object_unref(p);
}
void onDefaultDevice(GSimpleAction*,GVariant* value,gpointer data) {
    auto& c=*static_cast<Core*>(data);
    if(c.model.busy() || !value)return;
    const string key=g_variant_get_string(value,nullptr);
    if(key.empty() || std::any_of(c.model.devices.begin(),c.model.devices.end(),[&](const ui::Device& d){return d.key==key;})){
        c.setDefaultPeer(key);c.applyNetworkUi();
    }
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

void refreshPalette(AdwStyleManager* manager, GParamSpec*, GtkCssProvider* provider) {
    // High Contrast is an explicit accessibility choice; respect its system colors.
    string css = adw_style_manager_get_high_contrast(manager) ? "" :
        string(adw_style_manager_get_dark(manager) ? darkPalette : lightPalette) + styleSheet;
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(provider, css.c_str());
#else
    gtk_css_provider_load_from_data(provider, css.c_str(), -1);
#endif
}
void installStyle() {
    auto* display=gdk_display_get_default();
    if(!display)return;
    auto* manager=adw_style_manager_get_for_display(display);
    auto* provider=gtk_css_provider_new();
    refreshPalette(manager,nullptr,provider);
    g_signal_connect_object(manager,"notify::dark",G_CALLBACK(refreshPalette),provider,G_CONNECT_DEFAULT);
    g_signal_connect_object(manager,"notify::high-contrast",G_CALLBACK(refreshPalette),provider,G_CONNECT_DEFAULT);
    gtk_style_context_add_provider_for_display(display,GTK_STYLE_PROVIDER(provider),GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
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

GtkWidget* makeHero(Core& core,ui::Page which) {
    GtkWidget* hero = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, ui::gap);
    gtk_widget_add_css_class(hero, "tn-hero");
    gtk_widget_set_valign(hero, GTK_ALIGN_CENTER);

    GtkWidget* texts = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(texts, TRUE);
    gtk_widget_set_valign(texts, GTK_ALIGN_CENTER);
    GtkWidget* heading = gtk_label_new(ui::sections[(int)which].get());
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

    core.heroDots.push_back(dot);core.heroSubtitles.push_back(subtitle);
    if(which==ui::Page::Settings){core.heroDot=dot;core.heroSubtitle=subtitle;}
    return hero;
}
// Keep the same native control alive across a resize: keyboard focus, open
// popovers and pending async actions never migrate to a second widget.
void presentAction(GtkWidget* w,const char* label,const char* icon,const char* context,bool compact){
    if(GTK_IS_MENU_BUTTON(w)){
        if(compact)gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(w),icon);
        else gtk_menu_button_set_label(GTK_MENU_BUTTON(w),label);
    }else{
        if(compact)gtk_button_set_icon_name(GTK_BUTTON(w),icon);
        else gtk_button_set_label(GTK_BUTTON(w),label);
    }
    const auto name=string(context)+" · "+label;
    gtk_widget_set_tooltip_text(w,compact?name.c_str():nullptr);
    gtk_accessible_update_property(GTK_ACCESSIBLE(w),GTK_ACCESSIBLE_PROPERTY_LABEL,name.c_str(),-1);
}
void accountAction(Core& c){
    if(!c.accountButton)return;
    auto label=c.model.official?tr("由 Tailscale 管理","Managed by Tailscale"):
        c.model.signedIn?tr("退出登录","Sign out"):tr("登录账号","Sign in");
    presentAction(c.accountButton,label,c.model.signedIn?"system-log-out-symbolic":"system-users-symbolic",
                  tr("账号","Account"),c.compactLayout);
}
void syncBackendButton(Core& c){
    if(!c.backendRow)return;
    bool confirm=c.confirmBackend!=Backend::Unavailable;
    auto text=confirm?ui::confirmSwitch():ui::backendAction(c.model.official);
    presentAction(c.backendButton,text,confirm?"object-select-symbolic":"view-refresh-symbolic",tr("连接内核","Connection backend"),c.compactLayout);
    gtk_widget_set_visible(c.backendCancel,confirm);
    gtk_widget_set_sensitive(c.backendButton,!c.switchPending&&!c.accountPending&&!c.model.busy());
    const char* sub=c.switchPending?tr("正在切换…","Switching…"):confirm?ui::switchWarning():
            c.backendNotice.empty()?ui::backendName(c.model.official):c.backendNotice.c_str();
    adw_action_row_set_subtitle(ADW_ACTION_ROW(c.backendRow),sub);
}
void onSwitchBackend(GtkButton* b,gpointer data){
    auto& c=*static_cast<Core*>(data);if(c.switchPending||c.accountPending||c.model.busy())return;
    auto to=c.model.official?Backend::Private:Backend::Official;
    if(c.confirmBackend!=to){c.confirmBackend=to;c.backendNotice.clear();syncBackendButton(c);return;}
    c.confirmBackend=Backend::Unavailable;
    auto current=activeBackend();
    if(current==Backend::Unavailable||current==to){c.backendNotice=tr("服务状态已改变，请刷新。","Service state changed; refresh first.");syncBackendButton(c);c.refresh();return;}
    GError* error=nullptr;
    auto p=g_subprocess_new(GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_SILENCE|G_SUBPROCESS_FLAGS_STDERR_SILENCE),&error,
         "/usr/lib/tailnova/tailnova-update","--switch-core",to==Backend::Official?"official":"private",nullptr);
    if(!p){g_clear_error(&error);c.backendNotice=ui::backendResult(5);syncBackendButton(c);return;}
    c.switchPending=true;syncBackendButton(c);auto weak=new GWeakRef;g_weak_ref_init(weak,G_OBJECT(c.window));
    g_subprocess_wait_async(p,nullptr,[](GObject* obj,GAsyncResult* res,gpointer userdata){
        auto w=static_cast<GWeakRef*>(userdata);bool done=g_subprocess_wait_finish(G_SUBPROCESS(obj),res,nullptr);
        auto root=g_weak_ref_get(w);
        if(root){auto core=static_cast<Core*>(g_object_get_data(G_OBJECT(root),"tn-account-core"));
            if(core&&!core->quitting){
                int code=done&&g_subprocess_get_if_exited(G_SUBPROCESS(obj))?g_subprocess_get_exit_status(G_SUBPROCESS(obj)):5;
                core->switchPending=false;core->backendNotice=code?ui::backendResult(code):"";
                core->toast(ui::backendResult(code),code!=0);syncBackendButton(*core);core->refresh();
                auto drive=static_cast<DrivePane*>(g_object_get_data(G_OBJECT(root),"tn-sharing-pane"));
                if(drive&&drive->process)drive->start();
            }g_object_unref(root);}
        g_weak_ref_clear(w);delete w;
    },weak);g_object_unref(p);
}
void setCompact(Core& c,bool small,GtkWidget* page){
    c.compactLayout=small;
    for(auto [key,visible]:{std::pair{"tn-wide-tabs",!small},{"tn-narrow-tabs",small},{"tn-narrow-title",small}}){
        if(auto w=static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(c.window),key)))gtk_widget_set_visible(w,visible);
    }

    for(auto pane:c.pageBodies){gtk_widget_set_margin_start(pane,small?ui::compactInset:ui::inset);gtk_widget_set_margin_end(pane,small?ui::compactInset:ui::inset);}
    syncBackendButton(c);
    for(const auto& a:c.adaptiveActions)presentAction(a.widget,a.label,a.icon,a.context,small);
    accountAction(c);
}
struct GtkView {
    Core& core;
    GtkWidget* page;
    GtkWidget* list = nullptr;

    void header(ui::Page which) { gtk_box_append(GTK_BOX(page), makeHero(core,which)); }
    void card(int, int) { list = addCard(page); }
    void row(const ui::Row& spec, int) {
        GtkWidget* widget = nullptr;
        auto label = spec.label.get();
        switch (spec.control) {
        case ui::Control::Backend:{
            core.backendRow=widget=adw_action_row_new();
            core.backendButton=button(ui::backendAction(core.model.official),G_CALLBACK(onSwitchBackend),&core);
            core.backendCancel=gtk_button_new_from_icon_name("window-close-symbolic");
            gtk_widget_set_tooltip_text(core.backendCancel,tr("取消切换","Cancel switch"));
            gtk_accessible_update_property(GTK_ACCESSIBLE(core.backendCancel),GTK_ACCESSIBLE_PROPERTY_LABEL,tr("取消切换","Cancel switch"),-1);
            g_signal_connect(core.backendCancel,"clicked",G_CALLBACK(+[](GtkButton*,gpointer data){auto& c=*static_cast<Core*>(data);c.confirmBackend=Backend::Unavailable;syncBackendButton(c);}),&core);
            for(auto w:{core.backendButton,core.backendCancel}){gtk_widget_set_valign(w,GTK_ALIGN_CENTER);adw_action_row_add_suffix(ADW_ACTION_ROW(widget),w);}
            syncBackendButton(core);break;}
        case ui::Control::AppUpdate:
        case ui::Control::CoreUpdate: {
            bool app=spec.control==ui::Control::AppUpdate;
            widget=adw_action_row_new();auto check=button(tr("检查更新","Check updates"),G_CALLBACK(onVersionCheck),&core);
            core.adaptiveActions.push_back({check,tr("检查更新","Check updates"),"view-refresh-symbolic",label});
            if(app)g_object_set_data(G_OBJECT(check),"tn-app-version-check",GINT_TO_POINTER(1));
            else {core.coreVersionRow=widget;core.coreUpdateButton=check;}
            adw_action_row_set_subtitle(ADW_ACTION_ROW(widget),app?ui::appVersion():core.model.coreVersionLabel());
            gtk_widget_set_valign(check,GTK_ALIGN_CENTER);adw_action_row_add_suffix(ADW_ACTION_ROW(widget),check);break;
        }
        case ui::Control::Drive:return; // Shown as a workspace page.
        case ui::Control::Account:
            core.accountRow=widget=adw_action_row_new();
            core.accountButton=button(tr("登录账号","Sign in"),G_CALLBACK(onAccount),&core);
            gtk_widget_set_valign(core.accountButton,GTK_ALIGN_CENTER);
            adw_action_row_add_suffix(ADW_ACTION_ROW(widget),core.accountButton);
            break;
        case ui::Control::Device: {
            core.peerRow=widget=adw_action_row_new();
            auto* menu=core.deviceButton=gtk_menu_button_new();
            gtk_menu_button_set_label(GTK_MENU_BUTTON(menu),ui::select.get());
            core.adaptiveActions.push_back({menu,ui::select.get(),"pan-down-symbolic",label});
            gtk_widget_set_valign(menu,GTK_ALIGN_CENTER);
            auto* group=g_simple_action_group_new();
            auto* choose=g_simple_action_new_stateful("choose",G_VARIANT_TYPE_STRING,g_variant_new_string(""));
            g_signal_connect(choose,"activate",G_CALLBACK(onDefaultDevice),&core);
            g_action_map_add_action(G_ACTION_MAP(group),G_ACTION(choose));
            gtk_widget_insert_action_group(menu,"device",G_ACTION_GROUP(group));
            g_object_set_data(G_OBJECT(menu),"tn-choice",choose);
            g_object_unref(choose);g_object_unref(group);
            adw_action_row_add_suffix(ADW_ACTION_ROW(widget),menu);break;
        }
        case ui::Control::Folder:
        case ui::Control::Shortcut: {
            bool folder = spec.control == ui::Control::Folder;
            widget = adw_action_row_new();
            auto* change = button(folder?ui::change.get():ui::setKey.get(), folder ? G_CALLBACK(onChooseReceiveDir) :
                                  G_CALLBACK(onEditShortcut), &core);
            core.adaptiveActions.push_back({change,folder?ui::change.get():ui::setKey.get(),folder?"folder-open-symbolic":"input-keyboard-symbolic",label});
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
        }
        if(ADW_IS_ACTION_ROW(widget)){
            adw_action_row_set_title_lines(ADW_ACTION_ROW(widget),1);
            adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(widget),2);
        }
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(widget),FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(widget),label);
        gtk_widget_set_size_request(widget,-1,spec.height);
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
    for(auto sub:heroSubtitles)gtk_label_set_text(GTK_LABEL(sub),model.subtitle.c_str());
    for(auto dot:heroDots){
        for(auto css:{"tn-dot-online","tn-dot-offline","tn-dot-error"})gtk_widget_remove_css_class(dot,css);
        gtk_widget_add_css_class(dot,model.busy()?"tn-dot-offline":model.state==ui::State::Connected?"tn-dot-online":"tn-dot-error");
    }
    if(!model.busy() && ((model.official && confirmBackend==Backend::Official)||(!model.official&&confirmBackend==Backend::Private)))confirmBackend=Backend::Unavailable;
    syncBackendButton(*this);
    if(coreVersionRow)adw_action_row_set_subtitle(ADW_ACTION_ROW(coreVersionRow),model.coreVersionLabel());
    if(coreUpdateButton)gtk_widget_set_sensitive(coreUpdateButton,model.serviceReady&&!model.official);
    if(accountRow) {
        accountAction(*this);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(accountRow),accountPending?tr("正在处理账号请求…","Working…"):
            model.accountLabel());
        gtk_widget_set_sensitive(accountButton,model.serviceReady&&!model.official&&!accountPending);
    }
    gtk_widget_set_sensitive(deviceButton,!model.busy()&&model.serviceReady);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(peerRow),model.busy()?tr("正在读取设备…","Loading devices…"):model.label(model.selected,false));
    if(!model.busy()){
        auto* menu=g_menu_new();
        for(int i=0;i<model.rows(false);++i){
            auto key=model.choice(i,false);if(!key)continue;
            auto* item=g_menu_item_new(model.label(i,false),nullptr);
            g_menu_item_set_action_and_target_value(item,"device.choose",g_variant_new_string(key->c_str()));
            g_menu_append_item(menu,item);g_object_unref(item);
        }
        auto* state=G_SIMPLE_ACTION(g_object_get_data(G_OBJECT(deviceButton),"tn-choice"));
        g_simple_action_set_state(state,g_variant_new_string(settings.defaultPeer.c_str()));
        gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(deviceButton),G_MENU_MODEL(menu));g_object_unref(menu);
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
    updatingUi = false;
}

void buildWindow(Core& core,const char* driveHelper) {
    installStyle();
    GtkWidget* window = adw_application_window_new(core.app);
    core.window = GTK_WINDOW(window);
    gtk_widget_add_css_class(window,"tn-window");
    gtk_window_set_title(core.window, title);
    gtk_window_set_default_size(core.window,800,610);
    gtk_widget_set_size_request(window,ui::minWidth,ui::minHeight);
    g_signal_connect(window, "close-request", G_CALLBACK(onCloseRequest), &core);

    GtkWidget* overlay = adw_toast_overlay_new();
    core.toastOverlay = overlay;
    GtkWidget* toolbar = adw_toolbar_view_new();
    GtkWidget* header = adw_header_bar_new();
    adw_header_bar_set_show_title(ADW_HEADER_BAR(header), TRUE);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar), header);

    auto* stack=GTK_STACK(gtk_stack_new());gtk_stack_set_hhomogeneous(stack,FALSE);gtk_stack_set_vhomogeneous(stack,FALSE);
    gtk_stack_set_transition_type(stack,GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    auto* tabs=gtk_stack_switcher_new();gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(tabs),stack);
    // GNOME window controls and both tabs need around 400 px on one line.
    // Keep window controls accessible and move navigation below them on narrow windows.
    auto titleBox=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,0),compactTitle=gtk_label_new("TailNova");
    gtk_widget_add_css_class(compactTitle,"heading");gtk_box_append(GTK_BOX(titleBox),compactTitle);gtk_box_append(GTK_BOX(titleBox),tabs);
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header),titleBox);
    auto narrowTabs=gtk_stack_switcher_new();gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(narrowTabs),stack);
    gtk_widget_add_css_class(narrowTabs,"tn-narrow-tabs");gtk_widget_set_halign(narrowTabs,GTK_ALIGN_FILL);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar),narrowTabs);
    g_object_set_data(G_OBJECT(window),"tn-wide-tabs",tabs);g_object_set_data(G_OBJECT(window),"tn-narrow-title",compactTitle);
    g_object_set_data(G_OBJECT(window),"tn-narrow-tabs",narrowTabs);
    GtkWidget *page=nullptr;
    auto mounted=[&](GtkWidget* content,const char* id,int index){
        auto scroll=gtk_scrolled_window_new();gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
        auto col=ADW_CLAMP(adw_clamp_new());adw_clamp_set_unit(col,ADW_LENGTH_UNIT_PX);
        adw_clamp_set_maximum_size(col,ui::pageWidthLimit(static_cast<ui::Page>(index)));adw_clamp_set_child(col,content);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),GTK_WIDGET(col));
        gtk_stack_add_titled(stack,scroll,id,ui::sections[index].get());
    };
    core.pageBodies.clear();core.heroDots.clear();core.heroSubtitles.clear();
    auto group=[&](ui::Page which){
        auto box=gtk_box_new(GTK_ORIENTATION_VERTICAL,9);gtk_widget_add_css_class(box,"tn-page");
        gtk_widget_set_margin_start(box,ui::inset);gtk_widget_set_margin_end(box,ui::inset);
        gtk_widget_set_margin_top(box,12);gtk_widget_set_margin_bottom(box,ui::inset);
        GtkView view{core,box};
        core.pageBodies.push_back(box);view.header(which);
        if(which==ui::Page::Settings)page=box;
        if(which==ui::Page::Shares){auto shares=DrivePane::create(driveHelper);gtk_box_append(GTK_BOX(box),shares);
            auto ref=static_cast<std::shared_ptr<DrivePane>*>(g_object_get_data(G_OBJECT(shares),"tn-drive"));
            (*ref)->hero=gtk_widget_get_first_child(box);gtk_widget_set_visible((*ref)->hero,FALSE);
            g_object_set_data(G_OBJECT(window),"tn-sharing-pane",ref->get());return box;}
        view.card(0,0);for(auto r:ui::settings)if(ui::onPage(r.control,which))view.row(r,0);
        return box;
    };
    for(auto which:{ui::Page::Settings,ui::Page::Shares}){
        const int i=static_cast<int>(which);mounted(group(which),ui::pageKeys[i],i);
    }
    g_signal_connect(stack,"notify::visible-child",G_CALLBACK(+[](GObject*,GParamSpec*,gpointer p){auto c=static_cast<Core*>(p);c->confirmBackend=Backend::Unavailable;syncBackendButton(*c);}),&core);
    g_object_set_data(G_OBJECT(window),"tn-workspace-stack",stack);
    g_object_set_data(G_OBJECT(window),"tn-account-core",&core);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar),GTK_WIDGET(stack));
    adw_toast_overlay_set_child(ADW_TOAST_OVERLAY(overlay), toolbar);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(window), overlay);
    g_object_set_data(G_OBJECT(page),"tn-core",&core);
    auto* compact=adw_breakpoint_new(adw_breakpoint_condition_new_length(ADW_BREAKPOINT_CONDITION_MAX_WIDTH,
        ui::compactBelow-1,ADW_LENGTH_UNIT_PX));
    g_signal_connect_object(compact,"apply",G_CALLBACK(+[](AdwBreakpoint*,gpointer p){
        auto* w=GTK_WIDGET(p);setCompact(*static_cast<Core*>(g_object_get_data(G_OBJECT(w),"tn-core")),true,w);
    }),G_OBJECT(page),G_CONNECT_DEFAULT);
    g_signal_connect_object(compact,"unapply",G_CALLBACK(+[](AdwBreakpoint*,gpointer p){
        auto* w=GTK_WIDGET(p);setCompact(*static_cast<Core*>(g_object_get_data(G_OBJECT(w),"tn-core")),false,w);
    }),G_OBJECT(page),G_CONNECT_DEFAULT);
    adw_application_window_add_breakpoint(ADW_APPLICATION_WINDOW(window),compact);
    setCompact(core,false,page);

    auto* keys=gtk_event_controller_key_new();
    g_signal_connect(keys,"key-pressed",G_CALLBACK(+[](GtkEventControllerKey*,guint key,guint,GdkModifierType mods,gpointer data)->gboolean{
        auto& c=*static_cast<Core*>(data);
        if((mods & gtk_accelerator_get_default_mod_mask())==GDK_CONTROL_MASK && key>=GDK_KEY_1 && key<GDK_KEY_1+ui::pageCount){
            auto stack=GTK_STACK(g_object_get_data(G_OBJECT(c.window),"tn-workspace-stack"));
            gtk_stack_set_visible_child_name(stack,ui::pageKeys[key-GDK_KEY_1]);return TRUE;
        }
        if(key!=GDK_KEY_F5)return FALSE;
        static_cast<Core*>(data)->refresh();return TRUE;
    }),&core);
    gtk_widget_add_controller(window,keys);
    guint poll=g_timeout_add_seconds(15,+[](gpointer data)->gboolean{
        auto& c=*static_cast<Core*>(data);
        if(!c.quitting && gtk_window_is_active(c.window) && !c.accountPending){
            auto* pop=gtk_menu_button_get_popover(GTK_MENU_BUTTON(c.deviceButton));
            if(!pop || !gtk_widget_get_visible(GTK_WIDGET(pop)))c.refresh(true);
        }
        return G_SOURCE_CONTINUE;
    },&core);
    g_object_set_data_full(G_OBJECT(window),"tn-status-poll",GUINT_TO_POINTER(poll),+[](gpointer id){g_source_remove(GPOINTER_TO_UINT(id));});
    core.applyNetworkUi();
    core.applySettingsUi();
}
} // namespace tn
