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
#include "drive-pane.inc"
// This provider is installed on TailNova's display only. Do not change the
// user's GNOME accent, shell, file portal or other applications.
constexpr auto lightPalette = R"CSS(
@define-color tn_bg #ffffff;
@define-color tn_panel #ffffff;
@define-color tn_progress_panel #f6f6f6;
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
@define-color tn_progress_panel #181818;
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
.tn-window stackswitcher button {min-width:72px;padding:3px 8px;}
.tn-window .tn-narrow-tabs {margin:0 8px 4px;}
.tn-window .tn-progress-card {background-color:@tn_progress_panel;border-radius:12px;border:none;box-shadow:none;}
.tn-window progressbar trough {background-color:@tn_edge;border:none;box-shadow:none;min-height:6px;}
.tn-window progressbar progress {background-image:none;background-color:@tn_accent;border:none;box-shadow:none;min-height:6px;}
.tn-window progressbar.tn-progress-success progress {background-color:@tn_online;}
.tn-window .tn-narrow-tabs button {min-width:0;padding:3px 8px;}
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
.tn-hero { padding: 2px 0 4px; }
.tn-hero-title { font-size: 25px; font-weight: bold; }
.tn-hero-subtitle { font-size: 13px; color:@tn_text; }
.tn-status-strip {padding:7px 12px; border-radius:10px; background-color:@tn_progress_panel;}
.tn-hero-count {font-size:12px; color:@tn_muted;}
.tn-group-title {font-size:14px; font-weight:600; color:@tn_muted;}
.tn-window list.tn-section-card {background-color:@tn_progress_panel; border-radius:14px; border:none; box-shadow:none;}
.tn-window list.tn-section-card .subtitle {color:@tn_muted; opacity:1;}
.tn-window list.tn-section-card button {background-color:@tn_bg; border-radius:9px; border-color:@tn_edge;}
.tn-window list.tn-section-card button:hover {background-color:@tn_hover;}
.tn-window list.tn-section-card button.tn-primary {background-color:@tn_accent; color:@tn_inverse;}
.tn-window list.tn-section-card button.tn-primary:disabled {background-color:@tn_control;color:@tn_muted;}
.tn-window .tn-nav button {border-radius:9px; padding:4px 10px;}
.tn-window .tn-nav button:checked {background-color:@tn_accent;color:@tn_inverse;}
.tn-window .tn-global-refresh {border-radius:9px; padding:5px 9px;}
.tn-dot { font-size: 11px; }
.tn-dot-online { color: @tn_online; }
.tn-dot-offline { color: @tn_muted; }
.tn-dot-error { color: @tn_error; }
.tn-page list.boxed-list > row { border: none; box-shadow: none; }
.tn-page list.tn-section-card > row + row {border-top:1px solid @tn_edge;}
)CSS";

struct AccountWait { GWeakRef application; };
void startAccount(Core& c,bool logout) {
    if(c.accountPending || c.networkPending || c.switchPending || c.coreUpdatePending || c.quitting || activeBackend()!=Backend::Private)return;
    GError* e=nullptr;
    auto p=g_subprocess_new(GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_SILENCE|G_SUBPROCESS_FLAGS_STDERR_SILENCE),&e,
        "/usr/lib/tailnova/core/tailscale","--tailnova-gui-account",logout?"logout":"login",nullptr);
    if(!p){c.toast(tr("无法启动内置账号服务。","Could not start the built-in account helper."),true);g_clear_error(&e);return;}
    c.accountPending=true;c.applyNetworkUi();
    auto w=new AccountWait;g_weak_ref_init(&w->application,G_OBJECT(c.app));
    g_subprocess_wait_check_async(p,nullptr,[](GObject* obj,GAsyncResult* r,gpointer data){
        auto* w=static_cast<AccountWait*>(data);auto o=g_weak_ref_get(&w->application);
        bool ok=g_subprocess_wait_check_finish(G_SUBPROCESS(obj),r,nullptr);
        if(o){auto* core=static_cast<Core*>(g_object_get_data(G_OBJECT(o),"tn-background-core"));
            if(core&&!core->quitting){core->accountPending=false;core->applyNetworkUi();core->refresh();
                core->toast(ok?tr("账号状态已更新。","Account status updated."):
                    tr("操作未完成。请检查系统授权、网络和默认浏览器后重试。","Not completed. Check system authorization, connectivity and the default browser."),!ok);}
            g_object_unref(o);}
        g_weak_ref_clear(&w->application);delete w;
    },w);
    g_object_unref(p);
}
void onAccount(GtkButton*,gpointer data) {
    auto& c=*static_cast<Core*>(data);
    if(c.accountPending||c.networkPending||c.switchPending||c.coreUpdatePending||c.model.official||!c.model.serviceReady)return;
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
struct UpdateWait{GWeakRef app,button;bool core;};
void onVersionCheck(GtkButton* button,gpointer data) {
    auto& core=*static_cast<Core*>(data);GError* e=nullptr;
    bool app=g_object_get_data(G_OBJECT(button),"tn-app-version-check")!=nullptr;
    if(!app && (core.switchPending||core.coreUpdatePending||core.networkPending||activeBackend()!=Backend::Private)){
        core.toast(tr("请通过官方 Tailscale 更新，或在服务就绪后重试。","Update through official Tailscale, or retry once the service is ready."),true);
        return;
    }
    const char* lang=tr("--ui-zh","--ui-en");
    const char* appArgs[]={"/usr/lib/tailnova/tailnova-update","--tailnova-gui-app-check",ui::appVersion(),lang,nullptr};
    const char* coreArgs[]={"/usr/lib/tailnova/tailnova-update","update",lang,nullptr};
    auto p=g_subprocess_newv(app?appArgs:coreArgs,GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_SILENCE|G_SUBPROCESS_FLAGS_STDERR_SILENCE),&e);
    if(!p){g_clear_error(&e);core.toast(tr("无法打开更新器。","Could not open the updater."),true);return;}
    if(!app){core.coreUpdatePending=true;core.applyNetworkUi();}
    gtk_widget_set_sensitive(GTK_WIDGET(button),FALSE);
    auto w=new UpdateWait;w->core=!app;
    g_weak_ref_init(&w->app,G_OBJECT(core.app));g_weak_ref_init(&w->button,G_OBJECT(button));
    g_subprocess_wait_async(p,nullptr,[](GObject* obj,GAsyncResult* r,gpointer data){
        g_subprocess_wait_finish(G_SUBPROCESS(obj),r,nullptr);
        auto w=static_cast<UpdateWait*>(data);
        if(auto button=g_weak_ref_get(&w->button)){gtk_widget_set_sensitive(GTK_WIDGET(button),TRUE);g_object_unref(button);}
        if(auto app=g_weak_ref_get(&w->app)){
            auto core=static_cast<Core*>(g_object_get_data(G_OBJECT(app),"tn-background-core"));
            if(core&&!core->quitting&&w->core){core->coreUpdatePending=false;core->applyNetworkUi();core->refresh();core->updateBackend();}
            g_object_unref(app);
        }
        g_weak_ref_clear(&w->app);g_weak_ref_clear(&w->button);delete w;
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
    auto weak=static_cast<GWeakRef*>(data);
    auto app=g_weak_ref_get(weak);
    auto core=app?static_cast<Core*>(g_object_get_data(G_OBJECT(app),"tn-background-core")):nullptr;
    g_weak_ref_clear(weak);delete weak;
    auto* dialog = GTK_FILE_DIALOG(source);
    GError* error = nullptr;
    GFile* folder = gtk_file_dialog_select_folder_finish(dialog, result, &error);
    if (folder) {
        char* path = g_file_get_path(folder);
        if(path&&core&&!core->quitting)core->setReceiveDir(path);
        g_free(path);
        g_object_unref(folder);
    } else if (error && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED) && core && !core->quitting) {
        core->notify(error->message, tr("选择收件文件夹失败", "Could not choose the receive folder"), true);
    }
    g_clear_error(&error);g_object_unref(dialog);if(app)g_object_unref(app);
}

void onChooseReceiveDir(GtkButton*, gpointer data) {
    auto* core = static_cast<Core*>(data);
    GtkFileDialog* dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, ui::chooseFolder.get());
    auto weak=new GWeakRef;g_weak_ref_init(weak,G_OBJECT(core->app));
    gtk_file_dialog_select_folder(dialog,core->window,nullptr,receiveFolderChosen,weak);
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
    if(core->quitting)return FALSE;
    if(core->switchDialog||core->networkDialog)return TRUE; // modal prompt owns its parent until answered
    core->destroyWindow();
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
    if(!display||g_object_get_data(G_OBJECT(display),"tn-style-installed"))return;
    g_object_set_data(G_OBJECT(display),"tn-style-installed",GINT_TO_POINTER(1));
    auto* manager=adw_style_manager_get_for_display(display);
    auto* provider=gtk_css_provider_new();
    refreshPalette(manager,nullptr,provider);
    g_signal_connect_object(manager,"notify::dark",G_CALLBACK(refreshPalette),provider,G_CONNECT_DEFAULT);
    g_signal_connect_object(manager,"notify::high-contrast",G_CALLBACK(refreshPalette),provider,G_CONNECT_DEFAULT);
    gtk_style_context_add_provider_for_display(display,GTK_STYLE_PROVIDER(provider),GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

// Each shared group uses one native rounded card; row widgets stay intact.
GtkWidget* addCard(GtkWidget* page) {
    GtkWidget* list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(list, "boxed-list");
    gtk_widget_add_css_class(list, "tn-section-card");
    gtk_widget_set_hexpand(list, TRUE);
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
    GtkWidget* hero = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(hero, "tn-hero");
    gtk_widget_set_valign(hero, GTK_ALIGN_CENTER);

    GtkWidget* texts = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_hexpand(texts, TRUE);
    gtk_widget_set_valign(texts, GTK_ALIGN_CENTER);
    GtkWidget* heading = gtk_label_new(ui::sections[(int)which].get());
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_widget_add_css_class(heading, "tn-hero-title");
    gtk_box_append(GTK_BOX(texts), heading);

    GtkWidget* status = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(status,"tn-status-strip");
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
    auto count=gtk_label_new(ui::deviceCountLabel(core.model).c_str());
    gtk_label_set_ellipsize(GTK_LABEL(count),PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(count,"tn-hero-count");
    gtk_widget_set_visible(count,!core.compactLayout&&core.model.state==ui::State::Connected);
    gtk_box_append(GTK_BOX(status),count);core.heroCounts.push_back(count);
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
    if(!c.model.signedIn&&!c.model.official)gtk_widget_add_css_class(c.accountButton,"tn-primary");
    else gtk_widget_remove_css_class(c.accountButton,"tn-primary");
}
void syncBackendButton(Core& c){
    if(!c.backendRow)return;
    bool confirm=c.confirmBackend!=Backend::Unavailable;
    auto text=confirm?ui::confirmSwitch():ui::needsCoreChoice(c.model)?ui::chooseBackend():ui::backendAction(c.model.official);
    presentAction(c.backendButton,text,confirm?"object-select-symbolic":"view-refresh-symbolic",tr("连接内核","Connection backend"),c.compactLayout);
    gtk_widget_set_visible(c.backendCancel,confirm);
    gtk_widget_set_sensitive(c.backendButton,!c.switchPending&&!c.switchDialog&&!c.accountPending&&!c.networkPending&&!c.coreUpdatePending&&!c.model.busy());
    string sub=c.switchPending?c.model.subtitle:confirm?string(ui::switchTarget(c.confirmBackend==Backend::Official))+" · "+ui::switchWarning():
            c.backendNotice.empty()?ui::backendName(c.model.official,c.model.backendKnown):c.backendNotice;
    adw_action_row_set_subtitle(ADW_ACTION_ROW(c.backendRow),sub.c_str());
}
void launchBackendSwitch(Core& c,Backend to){
    if(c.switchPending||c.accountPending||c.networkPending||c.coreUpdatePending||c.quitting)return;
    c.confirmBackend=Backend::Unavailable;c.backendNotice.clear();
    GError* error=nullptr;
    auto p=g_subprocess_new(GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_SILENCE|G_SUBPROCESS_FLAGS_STDERR_SILENCE),&error,
         "/usr/lib/tailnova/tailnova-update","--switch-core",to==Backend::Official?"official":"private",nullptr);
    if(!p){g_clear_error(&error);c.backendNotice=ui::backendResult(5);syncBackendButton(c);return;}
    c.beginBackendSwitch(to);
    if(c.window)if(auto drive=static_cast<DrivePane*>(g_object_get_data(G_OBJECT(c.window),"tn-sharing-pane")))drive->suspendForSwitch();
    auto weak=new GWeakRef;g_weak_ref_init(weak,G_OBJECT(c.app));
    g_subprocess_wait_async(p,nullptr,[](GObject* obj,GAsyncResult* res,gpointer userdata){
        auto w=static_cast<GWeakRef*>(userdata);bool done=g_subprocess_wait_finish(G_SUBPROCESS(obj),res,nullptr);
        auto root=g_weak_ref_get(w);
        if(root){auto core=static_cast<Core*>(g_object_get_data(G_OBJECT(root),"tn-background-core"));
            if(core&&!core->quitting){
                int code=done&&g_subprocess_get_if_exited(G_SUBPROCESS(obj))?g_subprocess_get_exit_status(G_SUBPROCESS(obj)):5;
                core->backendNotice=code?ui::backendResult(code):"";
                core->finishBackendSwitch();core->toast(ui::backendResult(code),code!=0);
                if(core->window)if(auto drive=static_cast<DrivePane*>(g_object_get_data(G_OBJECT(core->window),"tn-sharing-pane")))drive->resumeAfterSwitch();
            }g_object_unref(root);}
        g_weak_ref_clear(w);delete w;
    },weak);g_object_unref(p);
}
void onSwitchBackend(GtkButton*,gpointer data){
    auto& c=*static_cast<Core*>(data);
    if(c.switchPending||c.switchDialog||c.accountPending||c.networkPending||c.coreUpdatePending||c.model.busy())return;
    if(c.confirmBackend!=Backend::Unavailable){launchBackendSwitch(c,c.confirmBackend);return;}
    if(ui::needsCoreChoice(c.model)){
        auto dialog=ADW_MESSAGE_DIALOG(adw_message_dialog_new(c.window,ui::chooseBackend(),ui::switchWarning()));
        adw_message_dialog_add_responses(dialog,"cancel",tr("取消","Cancel"),
            "official",ui::switchTarget(true),"private",ui::switchTarget(false),nullptr);
        adw_message_dialog_set_close_response(dialog,"cancel");adw_message_dialog_set_default_response(dialog,"cancel");
        gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog),TRUE);
        c.switchDialog=true;syncBackendButton(c);
        g_signal_connect(dialog,"response",G_CALLBACK(+[](AdwMessageDialog* d,const char* response,gpointer){
            auto parent=gtk_window_get_transient_for(GTK_WINDOW(d));
            auto core=parent?static_cast<Core*>(g_object_get_data(G_OBJECT(parent),"tn-account-core")):nullptr;
            if(!core||core->quitting)return;
            core->switchDialog=false;
            if(!strcmp(response,"official"))launchBackendSwitch(*core,Backend::Official);
            else if(!strcmp(response,"private"))launchBackendSwitch(*core,Backend::Private);
            else {syncBackendButton(*core);core->scheduleRefresh();}
        }),nullptr);
        gtk_window_present(GTK_WINDOW(dialog));
    }else{
        c.confirmBackend=c.model.official?Backend::Private:Backend::Official;
        c.backendNotice.clear();syncBackendButton(c);
    }
}
void setNavigationCompact(Core& c,bool small){
    if(!c.window)return;
    for(auto [key,visible]:{std::pair{"tn-wide-tabs",!small},{"tn-narrow-tabs",small},{"tn-narrow-title",small}}){
        if(auto w=static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(c.window),key)))gtk_widget_set_visible(w,visible);
    }
    if(c.refreshLabel)gtk_widget_set_visible(c.refreshLabel,!small);
}
void setCompact(Core& c,bool small,GtkWidget* page){
    c.compactLayout=small;
    for(auto pane:c.pageBodies){gtk_widget_set_margin_start(pane,small?ui::compactInset:ui::inset);gtk_widget_set_margin_end(pane,small?ui::compactInset:ui::inset);}
    for(auto icon:c.rowIcons)gtk_widget_set_visible(icon,!small);
    for(auto count:c.heroCounts)gtk_widget_set_visible(count,!small&&c.model.state==ui::State::Connected);
    syncBackendButton(c);
    for(const auto& a:c.adaptiveActions)presentAction(a.widget,a.label,a.icon,a.context,small);
    accountAction(c);
}
void onNetworkSwitch(GObject* object,GParamSpec*,gpointer data){
    auto& c=*static_cast<Core*>(data);
    if(c.updatingUi||c.quitting)return;
    auto control=static_cast<ui::Control>(GPOINTER_TO_INT(g_object_get_data(object,"tn-network-control")));
    c.changeNetworkPreference(ui::setting(control),adw_switch_row_get_active(ADW_SWITCH_ROW(object))?"true":"false");
}
void onExitNode(GSimpleAction*,GVariant* value,gpointer data){
    auto& c=*static_cast<Core*>(data);if(!value||!c.networkAvailable())return;
    string id=g_variant_get_string(value,nullptr);auto& p=*c.model.prefs;
    if((id.empty()&&!p.usingExit())||(!id.empty()&&p.autoExit.empty()&&p.exitID==id))return;
    c.changeNetworkPreference(NetworkSetting::ExitNode,id);
}
struct RoutePrompt { Core* core; GtkWidget* entry; string identity; bool official,bypass; };
void onNetworkAction(GtkButton* button,gpointer data){
    auto& c=*static_cast<Core*>(data);
    auto control=static_cast<ui::Control>(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button),"tn-network-control")));
    if(control==ui::Control::AdminConsole||control==ui::Control::DNSConsole){
        GError* error=nullptr;
        if(!g_app_info_launch_default_for_uri(control==ui::Control::AdminConsole?ui::adminUrl:ui::dnsUrl,nullptr,&error)){
            c.toast(tr("无法打开浏览器。","Could not open the browser."),true);g_clear_error(&error);
        }
        return;
    }
    if(control==ui::Control::IPv4||control==ui::Control::IPv6){
        auto& address=control==ui::Control::IPv4?c.model.ipv4:c.model.ipv6;
        if(c.model.signedIn&&!address.empty()){
            try{putClipboard(address);c.toast(tr("地址已复制。","Address copied."));}
            catch(...){c.toast(tr("无法复制地址。","Could not copy the address."),true);}
        }
        return;
    }
    const bool bypass=control==ui::Control::BypassRoutes;
    if((control!=ui::Control::AdvertiseRoutes&&!bypass)||!c.networkAvailable()||c.networkDialog||
       (bypass&&!c.model.bypassEditable()))return;
    auto dialog=ADW_MESSAGE_DIALOG(adw_message_dialog_new(c.window,
        bypass?tr("绕行规则","Bypass rules"):tr("宣告子网路由","Advertise subnet routes"),
        bypass?ui::bypassHelp.get():ui::routeHelp.get()));
    auto entry=gtk_entry_new();gtk_entry_set_max_length(GTK_ENTRY(entry),4096);
    gtk_editable_set_text(GTK_EDITABLE(entry),bypass?c.model.prefs->bypassRoutes->c_str():c.model.prefs->routes.c_str());
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry),bypass?"192.0.2.1, 198.51.100.0/24":"192.168.1.0/24, fd12:3456::/64");
    adw_message_dialog_set_extra_child(dialog,entry);
    adw_message_dialog_add_responses(dialog,"cancel",tr("取消","Cancel"),"save",tr("保存","Save"),nullptr);
    adw_message_dialog_set_default_response(dialog,"save");adw_message_dialog_set_close_response(dialog,"cancel");
    auto* prompt=new RoutePrompt{&c,entry,c.model.identity,c.model.official,bypass};
    g_object_set_data_full(G_OBJECT(dialog),"tn-route-prompt",prompt,+[](gpointer p){delete static_cast<RoutePrompt*>(p);});
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog),TRUE);c.networkDialog=true;
    g_signal_connect(dialog,"response",G_CALLBACK(+[](AdwMessageDialog*,const char* response,gpointer data){
        auto* p=static_cast<RoutePrompt*>(data);auto& core=*p->core;core.networkDialog=false;
        if(core.quitting)return;
        if(strcmp(response,"save")){core.scheduleRefresh();return;}
        try{
            require(core.model.identity==p->identity&&core.model.official==p->official&&core.model.prefs,
                    tr("内核或账号已切换，请刷新重试。","Backend or account changed. Refresh and try again."));
            if(p->bypass){
                require(core.model.bypassEditable(),tr("当前核心不支持绕行规则。","Bypass rules are unavailable for the current core."));
                auto value=normalizeBypassRoutes(gtk_editable_get_text(GTK_EDITABLE(p->entry)));
                if(value!=*core.model.prefs->bypassRoutes)core.changeNetworkPreference(NetworkSetting::BypassRoutes,value);
            }else{
                auto value=normalizeSubnetRoutes(gtk_editable_get_text(GTK_EDITABLE(p->entry)));
                if(value!=core.model.prefs->routes)core.changeNetworkPreference(NetworkSetting::AdvertiseRoutes,value);
            }
        }catch(const Error& e){core.toast(e.hasMessage()?e.what():(p->bypass?tr("请输入有效的 IPv4 地址或 CIDR。","Enter valid IPv4 addresses or CIDRs."):tr("请输入有效的 CIDR 子网。","Enter valid CIDR subnets.")),true);}
    }),prompt);
    gtk_window_present(GTK_WINDOW(dialog));
}
void armPopoverRefresh(Core& c,GtkWidget* button){
    auto pop=gtk_menu_button_get_popover(GTK_MENU_BUTTON(button));
    if(!pop||g_object_get_data(G_OBJECT(pop),"tn-refresh-connected"))return;
    g_object_set_data(G_OBJECT(pop),"tn-refresh-connected",GINT_TO_POINTER(1));
    g_signal_connect_object(pop,"closed",G_CALLBACK(+[](GtkPopover*,gpointer app){
        if(auto core=static_cast<Core*>(g_object_get_data(G_OBJECT(app),"tn-background-core")))core->resumeRefresh();
    }),G_OBJECT(c.app),G_CONNECT_DEFAULT);
}
void syncNetworkRows(Core& c){
    if(!c.exitButton)return;
    for(auto spec:ui::networkRows){
        auto control=spec.control;int i=int(control)-ui::networkFirst;
        auto row=c.networkRows[i],action=c.networkActions[i];if(!row)continue;
        if(ui::networkToggle(control)){
            const bool on=c.model.prefs&&c.model.prefs->enabled(ui::setting(control));
            adw_switch_row_set_active(ADW_SWITCH_ROW(row),on);
            gtk_widget_set_sensitive(row,c.networkAvailable());
            if(control==ui::Control::AdvertiseExit)adw_action_row_set_subtitle(ADW_ACTION_ROW(row),ui::routeApproval.get());
            else adw_action_row_set_subtitle(ADW_ACTION_ROW(row),c.networkPending?tr("正在应用…","Applying…"):c.model.prefs?"":ui::unavailable.get());
            continue;
        }
        string sub;bool enabled=c.networkAvailable();
        switch(control){
        case ui::Control::ExitNode:sub=c.model.exitLabel();break;
        case ui::Control::AdvertiseRoutes:sub=c.model.routeLabel();break;
        case ui::Control::BypassRoutes:sub=c.model.bypassLabel();enabled=enabled&&c.model.bypassEditable();break;
        case ui::Control::AdminConsole:sub=tr("管理 Tailnet 设备与路由","Manage tailnet devices and routes");enabled=true;break;
        case ui::Control::DNSConsole:sub=tr("管理 Tailnet DNS","Manage tailnet DNS");enabled=true;break;
        case ui::Control::IPv4:case ui::Control::IPv6:{
            auto& address=control==ui::Control::IPv4?c.model.ipv4:c.model.ipv6;
            sub=address.empty()?ui::unavailable.get():address;enabled=c.model.signedIn&&!address.empty();break;}
        default:break;
        }
        adw_action_row_set_subtitle(ADW_ACTION_ROW(row),sub.c_str());
        gtk_widget_set_sensitive(action,enabled);
    }
    vector<std::pair<string,string>> choices{{"",ui::noExit.get()}};
    string selected;
    if(c.model.prefs){
        auto& prefs=*c.model.prefs;
        if(prefs.usingExit())selected=prefs.exitID.empty()?"-":prefs.exitID;
        if(!prefs.autoExit.empty())selected="-";
        for(auto& node:c.model.exitNodes){
            choices.emplace_back(node.id,ui::Devices::exitPeerLabel(node));
            if(prefs.autoExit.empty()&&!prefs.exitIP.empty()&&(prefs.exitIP==node.ipv4||prefs.exitIP==node.ipv6))selected=node.id;
        }
    }
    if(choices!=c.exitChoices){
        auto menu=g_menu_new();
        for(auto& [id,label]:choices){
            auto item=g_menu_item_new(label.c_str(),nullptr);
            g_menu_item_set_action_and_target_value(item,"exit.choose",g_variant_new_string(id.c_str()));
            g_menu_append_item(menu,item);g_object_unref(item);
        }
        gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(c.exitButton),G_MENU_MODEL(menu));g_object_unref(menu);
        armPopoverRefresh(c,c.exitButton);c.exitChoices=std::move(choices);
    }
    auto state=G_SIMPLE_ACTION(g_object_get_data(G_OBJECT(c.exitButton),"tn-exit-choice"));
    if(auto previous=g_action_get_state(G_ACTION(state))){
        if(selected!=g_variant_get_string(previous,nullptr))g_simple_action_set_state(state,g_variant_new_string(selected.c_str()));
        g_variant_unref(previous);
    }
}
struct GtkView {
    Core& core;
    GtkWidget* page;
    GtkWidget* list = nullptr;

    void header(ui::Page which) { gtk_box_append(GTK_BOX(page), makeHero(core,which)); }
    void group(const ui::Label& title,int){
        auto heading=gtk_label_new(title.get());gtk_label_set_xalign(GTK_LABEL(heading),0);
        gtk_widget_add_css_class(heading,"tn-group-title");gtk_widget_set_margin_top(heading,6);
        gtk_widget_set_margin_start(heading,2);gtk_box_append(GTK_BOX(page),heading);
    }
    void card(int, int) { list = addCard(page); }
    void row(const ui::Row& spec, int) {
        GtkWidget* widget = nullptr;
        auto label = spec.label.get();
        if(ui::networkControl(spec.control)){
            auto control=spec.control;int index=int(control)-ui::networkFirst;
            if(ui::networkToggle(control)){
                widget=adw_switch_row_new();
                g_object_set_data(G_OBJECT(widget),"tn-network-control",GINT_TO_POINTER(int(control)));
                g_signal_connect(widget,"notify::active",G_CALLBACK(onNetworkSwitch),&core);
            }else{
                widget=adw_action_row_new();GtkWidget* action=nullptr;
                if(control==ui::Control::ExitNode){
                    action=core.exitButton=gtk_menu_button_new();
                    core.adaptiveActions.push_back({action,ui::select.get(),"pan-down-symbolic",label});
                    auto group=g_simple_action_group_new();
                    auto choose=g_simple_action_new_stateful("choose",G_VARIANT_TYPE_STRING,g_variant_new_string(""));
                    g_signal_connect(choose,"activate",G_CALLBACK(onExitNode),&core);
                    g_action_map_add_action(G_ACTION_MAP(group),G_ACTION(choose));
                    gtk_widget_insert_action_group(action,"exit",G_ACTION_GROUP(group));
                    g_object_set_data(G_OBJECT(action),"tn-exit-choice",choose);
                    g_object_unref(choose);g_object_unref(group);
                }else{
                    bool routes=control==ui::Control::AdvertiseRoutes||control==ui::Control::BypassRoutes;
                    bool copy=control==ui::Control::IPv4||control==ui::Control::IPv6;
                    auto caption=routes?ui::change.get():copy?tr("复制","Copy"):tr("打开","Open");
                    action=button(caption,G_CALLBACK(onNetworkAction),&core);
                    g_object_set_data(G_OBJECT(action),"tn-network-control",GINT_TO_POINTER(int(control)));
                    core.adaptiveActions.push_back({action,caption,routes?"document-edit-symbolic":copy?"edit-copy-symbolic":"external-link-symbolic",label});
                }
                core.networkActions[index]=action;
                gtk_widget_set_valign(action,GTK_ALIGN_CENTER);
                adw_action_row_add_suffix(ADW_ACTION_ROW(widget),action);
            }
            core.networkRows[index]=widget;
        }else switch (spec.control) {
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
        default:return;
        }
        if(ADW_IS_ACTION_ROW(widget)){
            constexpr const char* settingsIcons[]={
                "avatar-default-symbolic","computer-symbolic","network-workgroup-symbolic","folder-symbolic",
                "folder-remote-symbolic","system-shutdown-symbolic","view-refresh-symbolic",
                "emblem-system-symbolic","input-keyboard-symbolic"};
            constexpr const char* networkIcons[]={
                "network-transmit-receive-symbolic","network-wired-symbolic","go-next-symbolic","network-server-symbolic",
                "network-transmit-symbolic","go-jump-symbolic","network-receive-symbolic","security-high-symbolic",
                "emblem-system-symbolic","network-server-symbolic","network-wired-symbolic","network-wired-symbolic"};
            static_assert(sizeof(networkIcons)/sizeof(networkIcons[0])==ui::networkCount);
            static_assert(sizeof(settingsIcons)/sizeof(settingsIcons[0])==ui::networkFirst);
            auto icon=gtk_image_new_from_icon_name(ui::networkControl(spec.control)?networkIcons[int(spec.control)-ui::networkFirst]:settingsIcons[int(spec.control)]);
            gtk_image_set_pixel_size(GTK_IMAGE(icon),18);
            gtk_widget_add_css_class(icon,"dim-label");
            gtk_widget_set_valign(icon,GTK_ALIGN_CENTER);
            adw_action_row_add_prefix(ADW_ACTION_ROW(widget),icon);
            core.rowIcons.push_back(icon);
            adw_action_row_set_title_lines(ADW_ACTION_ROW(widget),ui::networkControl(spec.control)?2:1);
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

void Core::syncRefreshUi(){
    if(!refreshButton)return;
    gtk_widget_set_sensitive(refreshButton,canGlobalRefresh());
    // Keep the toolbar width stable; the status strip and sensitivity show work.
    gtk_widget_set_tooltip_text(refreshButton,refreshing?ui::refreshing.get():ui::refreshAll.get());
    gtk_accessible_update_property(GTK_ACCESSIBLE(refreshButton),GTK_ACCESSIBLE_PROPERTY_LABEL,
        refreshing?ui::refreshing.get():ui::refreshAll.get(),-1);
}
void Core::refreshAll(){
    if(!canGlobalRefresh())return;
    confirmBackend=Backend::Unavailable;
    if(deviceButton)gtk_menu_button_popdown(GTK_MENU_BUTTON(deviceButton));
    if(exitButton)gtk_menu_button_popdown(GTK_MENU_BUTTON(exitButton));
    try{
        applySettingsUi();updateBackend();refresh(false,true);
        if(window)if(auto drive=static_cast<DrivePane*>(g_object_get_data(G_OBJECT(window),"tn-sharing-pane")))drive->refresh();
    }catch(...){refreshing=false;applyNetworkUi();toast(tr("无法刷新，请重试。","Could not refresh. Try again."),true);}
}
void Core::applyNetworkUi() {
    if (!window || updatingUi) return;
    updatingUi = true;
    syncRefreshUi();
    for(auto sub:heroSubtitles)gtk_label_set_text(GTK_LABEL(sub),model.subtitle.c_str());
    for(auto dot:heroDots){
        for(auto css:{"tn-dot-online","tn-dot-offline","tn-dot-error"})gtk_widget_remove_css_class(dot,css);
        gtk_widget_add_css_class(dot,model.state==ui::State::Connected?"tn-dot-online":model.state==ui::State::Failed?"tn-dot-error":"tn-dot-offline");
    }
    auto count=ui::deviceCountLabel(model);
    for(auto w:heroCounts){gtk_label_set_text(GTK_LABEL(w),count.c_str());gtk_widget_set_visible(w,!compactLayout&&!count.empty());}
    if(!model.busy()&&model.backendKnown&&model.serviceReady&&
        ((model.official&&confirmBackend==Backend::Official)||(!model.official&&confirmBackend==Backend::Private)))confirmBackend=Backend::Unavailable;
    syncBackendButton(*this);
    if(coreVersionRow)adw_action_row_set_subtitle(ADW_ACTION_ROW(coreVersionRow),model.coreVersionLabel());
    if(coreUpdateButton)gtk_widget_set_sensitive(coreUpdateButton,model.serviceReady&&!model.official&&!networkPending&&!switchPending&&!accountPending&&!coreUpdatePending);
    if(accountRow) {
        accountAction(*this);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(accountRow),accountPending?tr("正在处理账号请求…","Working…"):
            model.accountLabel());
        gtk_widget_set_sensitive(accountButton,model.serviceReady&&!model.official&&!accountPending&&!networkPending&&!switchPending&&!coreUpdatePending);
    }
    gtk_widget_set_sensitive(deviceButton,!model.busy()&&model.serviceReady&&!switchPending);
    if(switchPending){
        gtk_menu_button_popdown(GTK_MENU_BUTTON(deviceButton));
        gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(deviceButton),nullptr);deviceChoices.clear();
    }
    adw_action_row_set_subtitle(ADW_ACTION_ROW(peerRow),model.busy()?tr("正在读取设备…","Loading devices…"):model.label(model.selected,false));
    if(!model.busy()){
        vector<std::pair<string,string>> choices;
        for(int i=0;i<model.rows(false);++i)if(auto key=model.choice(i,false))
            choices.emplace_back(*key,model.label(i,false));
        if(choices!=deviceChoices){
            auto* menu=g_menu_new();
            for(auto& [key,label]:choices){
                auto* item=g_menu_item_new(label.c_str(),nullptr);
                g_menu_item_set_action_and_target_value(item,"device.choose",g_variant_new_string(key.c_str()));
                g_menu_append_item(menu,item);g_object_unref(item);
            }
            gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(deviceButton),G_MENU_MODEL(menu));g_object_unref(menu);
            armPopoverRefresh(*this,deviceButton);deviceChoices=std::move(choices);
        }
        auto* state=G_SIMPLE_ACTION(g_object_get_data(G_OBJECT(deviceButton),"tn-choice"));
        if(auto old=g_action_get_state(G_ACTION(state))){
            if(settings.defaultPeer!=g_variant_get_string(old,nullptr))g_simple_action_set_state(state,g_variant_new_string(settings.defaultPeer.c_str()));
            g_variant_unref(old);
        }
    }
    syncNetworkRows(*this);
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

void initUiStyle(){installStyle();}

bool Core::windowVisible() const {
    return window&&gtk_widget_get_mapped(GTK_WIDGET(window))&&
        (!windowSurface||!GDK_IS_TOPLEVEL(windowSurface)||!(gdk_toplevel_get_state(GDK_TOPLEVEL(windowSurface))&GDK_TOPLEVEL_STATE_MINIMIZED));
}
void Core::windowVisibilityChanged(){
    if(quitting||!window)return;
    const bool showing=windowVisible();if(showing==windowShowing)return;
    windowShowing=showing;syncStatusWatch();
    if(auto drive=static_cast<DrivePane*>(g_object_get_data(G_OBJECT(window),"tn-sharing-pane"))){
        if(showing)drive->refresh();else drive->windowHidden();
    }
    if(showing){updateBackend();scheduleRefresh();}
    else if(!picker.window()){
        if(refreshTimer){g_source_remove(refreshTimer);refreshTimer=0;}
        refreshAgain=false;
    }
}
bool Core::quietRefreshAllowed() const {
    if(switchPending||accountPending||networkPending||networkDialog||switchDialog||coreUpdatePending)return false;
    if(!windowVisible())return bool(picker.window());
    for(auto button:{deviceButton,exitButton})if(button){
        auto pop=gtk_menu_button_get_popover(GTK_MENU_BUTTON(button));
        if(pop&&gtk_widget_get_visible(GTK_WIDGET(pop)))return false;
    }
    return windowVisible()||picker.window();
}

void Core::refreshVisibleShares(){
    if(!windowVisible()||switchPending)return;
    auto stack=GTK_STACK(g_object_get_data(G_OBJECT(window),"tn-workspace-stack"));
    const char* page=stack?gtk_stack_get_visible_child_name(stack):nullptr;
    if(page&&!strcmp(page,"shares"))if(auto drive=static_cast<DrivePane*>(g_object_get_data(G_OBJECT(window),"tn-sharing-pane")))drive->refresh();
}

void Core::presentWindow(){
    if(quitting)return;
    if(!window)buildWindow(*this);
    gtk_window_present(window);syncStatusWatch();updateBackend();
    refresh(true);
}

void Core::destroyWindow(){
    if(!window)return;
    auto old=window;updatingUi=true;
    if(picker.window()==old)picker.close();
    stopStatusWatch();
    if(refreshTimer){g_source_remove(refreshTimer);refreshTimer=0;}
    refreshAgain=false;
    g_object_set_data(G_OBJECT(old),"tn-account-core",nullptr);
    g_signal_handlers_disconnect_by_data(old,this);
    if(windowSurface){g_signal_handlers_disconnect_by_data(windowSurface,this);g_clear_object(&windowSurface);}
    windowShowing=false;
    if(auto stack=g_object_get_data(G_OBJECT(old),"tn-workspace-stack"))g_signal_handlers_disconnect_by_data(stack,this);
    window=nullptr;updatingUi=true;
    compactLayout=networkPage=networkDialog=switchDialog=false;confirmBackend=Backend::Unavailable;
    toastOverlay=heroSubtitle=heroDot=refreshButton=refreshLabel=nullptr;
    backendRow=backendButton=backendCancel=accountRow=accountButton=coreVersionRow=coreUpdateButton=nullptr;
    peerRow=deviceButton=shortcutRow=receiveDirRow=autostartRow=exitButton=nullptr;
    for(auto& row:networkRows)row=nullptr;
    for(auto& action:networkActions)action=nullptr;
    pageBodies.clear();heroDots.clear();heroSubtitles.clear();heroCounts.clear();rowIcons.clear();
    adaptiveActions.clear();exitChoices.clear();deviceChoices.clear();
    gtk_window_destroy(old);updatingUi=false;
}

void buildWindow(Core& core,const char* driveHelper) {
    if(core.window)return;
    installStyle();
    GtkWidget* window = adw_application_window_new(core.app);
    core.window = GTK_WINDOW(window);
    gtk_widget_add_css_class(window,"tn-window");
    gtk_window_set_title(core.window, title);
    gtk_window_set_icon_name(core.window,"tailnova");
    gtk_window_set_default_size(core.window,800,610);
    gtk_widget_set_size_request(window,ui::minWidth,ui::minHeight);
    g_signal_connect(window, "close-request", G_CALLBACK(onCloseRequest), &core);
    g_signal_connect(window,"notify::is-active",G_CALLBACK(+[](GObject* w,GParamSpec*,gpointer data){
        (void)w;static_cast<Core*>(data)->windowActivity();
    }),&core);

    // Map/unmap covers explicit hide; toplevel state covers compositor minimize
    // without treating another visible, unfocused workspace as background.
    for(auto signal:{"map","unmap"})g_signal_connect_after(window,signal,G_CALLBACK(+[](GtkWidget*,gpointer data){
        static_cast<Core*>(data)->windowVisibilityChanged();
    }),&core);
    g_signal_connect_after(window,"realize",G_CALLBACK(+[](GtkWidget* widget,gpointer data){
        auto& c=*static_cast<Core*>(data);auto* surface=gtk_native_get_surface(GTK_NATIVE(widget));
        if(surface&&GDK_IS_TOPLEVEL(surface)){
            c.windowSurface=GDK_SURFACE(g_object_ref(surface));
            g_signal_connect(surface,"notify::state",G_CALLBACK(+[](GObject*,GParamSpec*,gpointer data){
                static_cast<Core*>(data)->windowVisibilityChanged();
            }),&c);
        }
    }),&core);
    g_signal_connect(window,"unrealize",G_CALLBACK(+[](GtkWidget*,gpointer data){
        auto& c=*static_cast<Core*>(data);
        if(c.windowSurface){g_signal_handlers_disconnect_by_data(c.windowSurface,&c);g_clear_object(&c.windowSurface);}
    }),&core);

    GtkWidget* overlay = adw_toast_overlay_new();
    core.toastOverlay = overlay;
    GtkWidget* toolbar = adw_toolbar_view_new();
    GtkWidget* header = adw_header_bar_new();
    adw_header_bar_set_show_title(ADW_HEADER_BAR(header), TRUE);
    auto brand=gtk_image_new_from_icon_name("tailnova");
    gtk_image_set_pixel_size(GTK_IMAGE(brand),28);
    gtk_widget_set_valign(brand,GTK_ALIGN_CENTER);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header),brand);
    g_object_set_data(G_OBJECT(window),"tn-app-logo",brand);
    core.refreshButton=gtk_button_new();gtk_widget_add_css_class(core.refreshButton,"tn-global-refresh");
    auto refreshContent=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,5);
    gtk_box_append(GTK_BOX(refreshContent),gtk_image_new_from_icon_name("view-refresh-symbolic"));
    core.refreshLabel=gtk_label_new(ui::refreshShort.get());gtk_box_append(GTK_BOX(refreshContent),core.refreshLabel);
    gtk_button_set_child(GTK_BUTTON(core.refreshButton),refreshContent);
    g_signal_connect_swapped(core.refreshButton,"clicked",G_CALLBACK(+[](Core* c){c->refreshAll();}),&core);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header),core.refreshButton);
    g_object_set_data(G_OBJECT(window),"tn-global-refresh",core.refreshButton);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar), header);

    auto* stack=GTK_STACK(gtk_stack_new());gtk_stack_set_hhomogeneous(stack,FALSE);gtk_stack_set_vhomogeneous(stack,FALSE);
    gtk_stack_set_transition_type(stack,GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    auto* tabs=gtk_stack_switcher_new();gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(tabs),stack);gtk_widget_add_css_class(tabs,"tn-nav");
    // GNOME window controls and the tabs need a wide header.
    // Keep window controls accessible and move navigation below them on narrow windows.
    auto titleBox=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,0),compactTitle=gtk_label_new("TailNova");
    gtk_widget_add_css_class(compactTitle,"heading");gtk_box_append(GTK_BOX(titleBox),compactTitle);gtk_box_append(GTK_BOX(titleBox),tabs);
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(header),titleBox);
    auto narrowTabs=gtk_stack_switcher_new();gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(narrowTabs),stack);
    gtk_widget_add_css_class(narrowTabs,"tn-narrow-tabs");gtk_widget_add_css_class(narrowTabs,"tn-nav");gtk_widget_set_halign(narrowTabs,GTK_ALIGN_FILL);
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
    core.pageBodies.clear();core.heroDots.clear();core.heroSubtitles.clear();core.heroCounts.clear();core.rowIcons.clear();
    auto group=[&](ui::Page which){
        auto box=gtk_box_new(GTK_ORIENTATION_VERTICAL,9);gtk_widget_add_css_class(box,"tn-page");
        gtk_widget_set_margin_start(box,ui::inset);gtk_widget_set_margin_end(box,ui::inset);
        gtk_widget_set_margin_top(box,12);gtk_widget_set_margin_bottom(box,ui::inset);
        GtkView view{core,box};
        core.pageBodies.push_back(box);
        if(which==ui::Page::Settings)page=box;
        if(which==ui::Page::Shares){view.header(which);auto shares=DrivePane::create(driveHelper);gtk_box_append(GTK_BOX(box),shares);
            auto ref=static_cast<std::shared_ptr<DrivePane>*>(g_object_get_data(G_OBJECT(shares),"tn-drive"));
            (*ref)->hero=gtk_widget_get_first_child(box);
            g_object_set_data(G_OBJECT(window),"tn-sharing-pane",ref->get());return box;}
        ui::section(view,which);
        return box;
    };
    for(auto which:{ui::Page::Settings,ui::Page::Network,ui::Page::Shares}){
        const int i=static_cast<int>(which);mounted(group(which),ui::pageKeys[i],i);
    }
    g_signal_connect(stack,"notify::visible-child",G_CALLBACK(+[](GObject* stack,GParamSpec*,gpointer p){
        auto c=static_cast<Core*>(p);if(!c->window||c->updatingUi)return;
        c->confirmBackend=Backend::Unavailable;syncBackendButton(*c);
        const char* visible=gtk_stack_get_visible_child_name(GTK_STACK(stack));
        c->networkPage=visible&&!strcmp(visible,"network");
        if(c->networkPage)c->refresh(true);
    }),&core);
    g_object_set_data(G_OBJECT(window),"tn-workspace-stack",stack);
    g_object_set_data(G_OBJECT(window),"tn-account-core",&core);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar),GTK_WIDGET(stack));
    adw_toast_overlay_set_child(ADW_TOAST_OVERLAY(overlay), toolbar);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(window), overlay);
    g_object_set_data(G_OBJECT(page),"tn-core",&core);
    auto* compact=adw_breakpoint_new(adw_breakpoint_condition_new_length(ADW_BREAKPOINT_CONDITION_MAX_WIDTH,
        ui::compactBelow-1,ADW_LENGTH_UNIT_PX));
    g_signal_connect_object(compact,"apply",G_CALLBACK(+[](AdwBreakpoint*,gpointer p){
        auto* w=GTK_WIDGET(p);auto& c=*static_cast<Core*>(g_object_get_data(G_OBJECT(w),"tn-core"));
        setCompact(c,true,w);setNavigationCompact(c,true);
    }),G_OBJECT(page),G_CONNECT_DEFAULT);
    g_signal_connect_object(compact,"unapply",G_CALLBACK(+[](AdwBreakpoint*,gpointer p){
        auto* w=GTK_WIDGET(p);auto& c=*static_cast<Core*>(g_object_get_data(G_OBJECT(w),"tn-core"));
        setCompact(c,false,w);setNavigationCompact(c,false);
    }),G_OBJECT(page),G_CONNECT_DEFAULT);
    adw_application_window_add_breakpoint(ADW_APPLICATION_WINDOW(window),compact);
    auto* navCompact=adw_breakpoint_new(adw_breakpoint_condition_new_and(
        adw_breakpoint_condition_new_length(ADW_BREAKPOINT_CONDITION_MIN_WIDTH,ui::compactBelow,ADW_LENGTH_UNIT_PX),
        adw_breakpoint_condition_new_length(ADW_BREAKPOINT_CONDITION_MAX_WIDTH,ui::navCompactBelow-1,ADW_LENGTH_UNIT_PX)));
    g_signal_connect_object(navCompact,"apply",G_CALLBACK(+[](AdwBreakpoint*,gpointer p){
        setNavigationCompact(*static_cast<Core*>(g_object_get_data(G_OBJECT(p),"tn-core")),true);
    }),G_OBJECT(page),G_CONNECT_DEFAULT);
    g_signal_connect_object(navCompact,"unapply",G_CALLBACK(+[](AdwBreakpoint*,gpointer p){
        setNavigationCompact(*static_cast<Core*>(g_object_get_data(G_OBJECT(p),"tn-core")),false);
    }),G_OBJECT(page),G_CONNECT_DEFAULT);
    adw_application_window_add_breakpoint(ADW_APPLICATION_WINDOW(window),navCompact);
    setCompact(core,false,page);setNavigationCompact(core,false);

    auto* keys=gtk_event_controller_key_new();
    g_signal_connect(keys,"key-pressed",G_CALLBACK(+[](GtkEventControllerKey*,guint key,guint,GdkModifierType mods,gpointer data)->gboolean{
        auto& c=*static_cast<Core*>(data);
        if((mods & gtk_accelerator_get_default_mod_mask())==GDK_CONTROL_MASK && key>=GDK_KEY_1 && key<GDK_KEY_1+ui::pageCount){
            auto stack=GTK_STACK(g_object_get_data(G_OBJECT(c.window),"tn-workspace-stack"));
            gtk_stack_set_visible_child_name(stack,ui::pageKeys[key-GDK_KEY_1]);return TRUE;
        }
        if(key!=GDK_KEY_F5)return FALSE;
        static_cast<Core*>(data)->refreshAll();return TRUE;
    }),&core);
    gtk_event_controller_set_propagation_phase(keys,GTK_PHASE_CAPTURE);
    gtk_widget_add_controller(window,keys);
    if(core.switchPending)if(auto drive=static_cast<DrivePane*>(g_object_get_data(G_OBJECT(window),"tn-sharing-pane")))drive->suspendForSwitch();
    core.applyNetworkUi();
    core.applySettingsUi();
}
} // namespace tn
