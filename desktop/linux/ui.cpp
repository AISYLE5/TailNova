// SPDX-License-Identifier: BSD-3-Clause
#include "core.hpp"
#include <adwaita.h>
#include "../common/workspace.hpp"
#include "../common/theme.hpp"
#include <glib/gstdio.h>
#include "taildrive-tutorial.hpp"
#include <cstring>
#include <cstdio>
#include <algorithm>

namespace tn {
namespace {
#include "drive-pane.inc"
// This provider is installed on TailNova's display only. Do not change the
// user's GNOME accent, shell, file portal or other applications.
string paletteCss(bool dark){
    const auto& p=dark?ui::dark:ui::light;
    string css;auto add=[&](const char* label,unsigned color){char text[96];std::snprintf(text,sizeof text,"@define-color %s #%06x;\n",label,color);css+=text;};
    add("tn_bg",p.bg);add("tn_panel",p.panel);add("tn_sidebar",p.sidebar);
    add("tn_progress_panel",p.panel);add("tn_text",p.ink);add("tn_muted",p.muted);add("tn_edge",p.line);
    add("tn_control",p.tint);add("tn_hover",p.line);add("tn_active",p.tint);add("tn_accent",p.accent);
    add("tn_primary_fill",p.button);add("tn_primary_hover",p.hoverButton);add("tn_inverse",p.onButton);
    add("tn_online",p.good);add("tn_error",p.bad);return css;
}
constexpr auto styleSheet = R"CSS(
.tn-window .tn-progress-card {background-color:@tn_panel;border-radius:12px;border:1px solid @tn_edge;box-shadow:none;}
.tn-window progressbar trough {background-color:@tn_edge;border:none;box-shadow:none;min-height:6px;}
.tn-window progressbar progress {background-image:none;background-color:@tn_accent;border:none;box-shadow:none;min-height:6px;}
.tn-window progressbar.tn-progress-success progress {background-color:@tn_online;}
.tn-window label.tn-policy-address link { color: @tn_text; text-decoration-line: underline; }
.tn-window .tn-empty {padding:16px 14px; background:@tn_panel; border-radius:10px; border:1px solid @tn_edge;}
.tn-window button.tn-action {padding:5px 12px; border-radius:7px;}
.tn-window .tn-share-list > row:selected { background-color: @tn_active; color: @tn_text; }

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
.tn-status-strip {padding:4px 0;border-radius:9px;background-color:@tn_panel;}
.tn-hero-count {font-size:12px; color:@tn_muted;}
.tn-group-title {font-size:14px; font-weight:600; color:@tn_muted;}
.tn-window list.tn-section-card {background-color:@tn_panel; border-radius:12px; border:1px solid @tn_edge; box-shadow:none;}
.tn-window list.tn-section-card .subtitle {color:@tn_muted; opacity:1;}
.tn-window list.tn-section-card button {background-color:@tn_bg; border-radius:9px; border-color:@tn_edge;}
.tn-window list.tn-section-card button:hover {background-color:@tn_hover;}
.tn-window list.tn-section-card button.tn-primary {background-color:@tn_primary_fill; color:@tn_inverse;}
.tn-window list.tn-section-card button.tn-primary:disabled {background-color:@tn_control;color:@tn_muted;}
.tn-window list.tn-section-card button.tn-primary:hover {background-color:@tn_primary_hover;}
.tn-window list.tn-section-card button.tn-share-danger {color:@tn_error;}
.tn-window list.tn-section-card button.tn-share-danger:disabled {color:@tn_muted;}
.tn-window .tn-share-form {background:@tn_bg;border-radius:9px;padding:8px;}
.tn-window .tn-share-form entry {background:@tn_panel;color:@tn_text;border-color:@tn_edge;}
.tn-window .tn-address-slot {background:@tn_bg;color:@tn_text;border:1px solid @tn_edge;border-radius:8px;padding:8px;font-family:monospace;}
 .tn-window switch.tn-peer-switch slider { background-color: #ffffff; }
.tn-window .tn-device-options {padding:8px 12px;}
.tn-window .tn-send-mode {background:transparent;padding:0;}
.tn-window list.tn-section-card button.tn-mode-choice {background:@tn_bg;color:@tn_text;border:1px solid @tn_edge;padding:5px 8px;font-size:12px;}
.tn-window list.tn-section-card button.tn-mode-choice:first-child {border-radius:8px 0 0 8px;}
.tn-window list.tn-section-card button.tn-mode-choice:last-child {border-radius:0 8px 8px 0;}
.tn-window list.tn-section-card button.tn-mode-choice:checked {background:@tn_primary_fill;color:@tn_inverse;border-color:@tn_primary_fill;}
 .tn-window .tn-sidebar {background-color:@tn_sidebar;border-right:1px solid @tn_edge;padding:8px 6px;}
.tn-sidebar .tn-brand {font-size:16px;font-weight:700;}
.tn-sidebar .tn-nav-version {font-size:12px;color:@tn_muted;}
.tn-window button.tn-nav-button {background:@tn_sidebar;border:none;border-left:3px solid transparent;box-shadow:none;border-radius:9px;padding:8px;}
.tn-window button.tn-nav-button:hover {background:@tn_control;}
.tn-window button.tn-nav-button.tn-nav-selected {background:@tn_control;color:@tn_accent;font-weight:700;border-left-color:@tn_accent;}
.tn-window headerbar windowcontrols button {background:transparent;border:none;}
.tn-window headerbar windowcontrols button:hover {background:@tn_control;}
.tn-window button.tn-home-action {background:@tn_panel;color:@tn_text;border:1px solid @tn_edge;border-radius:9px;padding:8px 10px;}
.tn-window button.tn-home-action:hover {background:@tn_control;}
.tn-window button.tn-home-primary {background:@tn_primary_fill;color:@tn_inverse;border-color:@tn_primary_fill;}
.tn-window button.tn-home-primary:hover {background:@tn_primary_hover;}
.tn-window button.tn-home-action:disabled {background:@tn_control;color:@tn_muted;border-color:@tn_edge;}
.tn-window .tn-home-card {background:@tn_panel;border:1px solid @tn_edge;border-radius:12px;padding:12px;}
.tn-window .tn-home-title {font-size:17px;font-weight:600;}
.tn-window .tn-page-title {font-size:21px;font-weight:700;}
.tn-window .tn-online-device {background:@tn_panel;}
.tn-window .tn-peer-icon {color:@tn_accent;background:@tn_control;padding:8px;border-radius:9px;}
.tn-window .tn-send-picker {padding:14px;}
.tn-window .tn-send-picker-title {font-size:20px;font-weight:650;}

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
    if(c.accountPending || c.networkPending || c.coreUpdatePending || c.quitting || activeBackend()!=Backend::Private)return;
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
    if(c.accountPending||c.networkPending||c.coreUpdatePending||!c.model.serviceReady)return;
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
                if(proceed&&c.model.signedIn&&!c.accountPending)startAccount(c,true);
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
    if(!app && (core.coreUpdatePending||core.networkPending||activeBackend()!=Backend::Private)){
        core.toast(tr("请在自带内核服务就绪后重试。","Retry once the bundled core service is ready."),true);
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
    if(core->networkDialog)return TRUE; // modal prompt owns its parent until answered
    core->destroyWindow();
    return TRUE;
}

void refreshPalette(AdwStyleManager* manager, GParamSpec*, GtkCssProvider* provider) {
    // High Contrast is an explicit accessibility choice; respect its system colors.
    string css = adw_style_manager_get_high_contrast(manager) ? "" :
        paletteCss(adw_style_manager_get_dark(manager)) + styleSheet;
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

GtkWidget* textLabel(const char* value,const char* css=nullptr){
    auto* label=gtk_label_new(value);gtk_label_set_xalign(GTK_LABEL(label),0);
    gtk_label_set_ellipsize(GTK_LABEL(label),PANGO_ELLIPSIZE_END);
    if(css)gtk_widget_add_css_class(label,css);
    return label;
}
GtkWidget* makeHome(Core& core,GtkWidget* page){
    auto* card=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);
    gtk_widget_add_css_class(card,"tn-home-card");
    gtk_box_append(GTK_BOX(card),textLabel(ui::thisDevice.get(),"tn-home-title"));
    auto* status=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);
    gtk_widget_add_css_class(status,"tn-status-strip");
    auto* dot=gtk_label_new("●");gtk_widget_add_css_class(dot,"tn-dot");
    gtk_widget_add_css_class(dot,"tn-dot-offline");
    gtk_box_append(GTK_BOX(status),dot);
    auto* subtitle=textLabel(core.model.subtitle.c_str(),"tn-home-title");
    gtk_widget_set_hexpand(subtitle,TRUE);gtk_box_append(GTK_BOX(status),subtitle);
    gtk_box_append(GTK_BOX(card),status);
    core.homeAccount=textLabel(core.model.accountLabel(),"dim-label");gtk_box_append(GTK_BOX(card),core.homeAccount);
    core.homeInfo=textLabel(core.model.coreVersionLabel(),"dim-label");gtk_box_append(GTK_BOX(card),core.homeInfo);
    auto* warning=textLabel(ui::conflictWarning.get(),"tn-dot-error");
    gtk_label_set_ellipsize(GTK_LABEL(warning),PANGO_ELLIPSIZE_NONE);gtk_label_set_wrap(GTK_LABEL(warning),TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(warning),PANGO_WRAP_WORD_CHAR);gtk_label_set_selectable(GTK_LABEL(warning),TRUE);
    gtk_widget_set_visible(warning,core.serviceConflict);gtk_box_append(GTK_BOX(card),warning);
    core.commandActions=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    auto copyCommand=[&](const ui::Label& caption,const char* command){
        auto* item=gtk_button_new_with_label(caption.get());
        g_object_set_data(G_OBJECT(item),"tn-command",const_cast<char*>(command));
        g_signal_connect(item,"clicked",G_CALLBACK(+[](GtkWidget* b,gpointer data){
            auto& c=*static_cast<Core*>(data);
            if(!gtk_widget_get_visible(b))return;
            gdk_clipboard_set_text(gtk_widget_get_clipboard(b),static_cast<const char*>(g_object_get_data(G_OBJECT(b),"tn-command")));
            c.toast(ui::commandCopied.get());
        }),&core);
        gtk_widget_add_css_class(item,"tn-action");gtk_box_append(GTK_BOX(core.commandActions),item);return item;
    };
    core.copyStop=copyCommand(ui::copyStopCommand,ui::stopOfficialCommand);
    core.copyStart=copyCommand(ui::copyStartCommand,ui::startCoreCommand);
    gtk_widget_set_visible(core.commandActions,FALSE);gtk_box_append(GTK_BOX(card),core.commandActions);
    core.heroDot=dot;core.heroSubtitle=subtitle;core.heroDots.push_back(dot);core.heroSubtitles.push_back(subtitle);core.heroWarnings.push_back(warning);
    gtk_box_append(GTK_BOX(page),card);
    gtk_box_append(GTK_BOX(page),textLabel(ui::quickActions.get(),"tn-group-title"));
    auto* actions=core.homeActions=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);
    gtk_box_set_homogeneous(GTK_BOX(actions),TRUE);
    auto quick=[&](const ui::Label& label,const char* icon,GCallback callback,bool primary){
        auto b=gtk_button_new();gtk_widget_add_css_class(b,"tn-home-action");
        if(primary)gtk_widget_add_css_class(b,"tn-home-primary");
        auto contents=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);gtk_widget_set_halign(contents,GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(contents),gtk_image_new_from_icon_name(icon));
        gtk_box_append(GTK_BOX(contents),textLabel(label.get()));gtk_button_set_child(GTK_BUTTON(b),contents);
        gtk_widget_set_size_request(b,-1,ui::homeQuickHeight);
        gtk_widget_set_tooltip_text(b,label.get());gtk_accessible_update_property(GTK_ACCESSIBLE(b),GTK_ACCESSIBLE_PROPERTY_LABEL,label.get(),-1);
        g_signal_connect(b,"clicked",callback,&core);gtk_box_append(GTK_BOX(actions),b);return b;
    };
    core.homeSend=quick(ui::send,"mail-send-symbolic",G_CALLBACK(+[](GtkButton*,gpointer p){static_cast<Core*>(p)->requestSend();}),true);
    core.homeProgress=quick(ui::progressLabel,"view-list-symbolic",G_CALLBACK(+[](GtkButton*,gpointer p){static_cast<Core*>(p)->progress.show();}),false);
    gtk_box_append(GTK_BOX(page),actions);
    auto* folderCard=addCard(page);
    auto* folder=core.homeFolder=core.receiveDirRow=adw_action_row_new();
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(folder),FALSE);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(folder),ui::receiveFolderLabel.get());
    adw_action_row_set_subtitle(ADW_ACTION_ROW(folder),core.settings.receiveDir.c_str());
    adw_action_row_set_title_lines(ADW_ACTION_ROW(folder),1);
    adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(folder),2);
    auto* folderAction=button(tr("打开","Open"),G_CALLBACK(+[](GtkButton*,gpointer p){static_cast<Core*>(p)->openReceiveFolder();}),&core);
    auto* change=button(ui::change.get(),G_CALLBACK(onChooseReceiveDir),&core);
    for(auto* w:{folderAction,change}){gtk_widget_set_valign(w,GTK_ALIGN_CENTER);adw_action_row_add_suffix(ADW_ACTION_ROW(folder),w);}
    core.adaptiveActions.push_back({folderAction,tr("打开","Open"),"folder-open-symbolic",ui::receiveFolderLabel.get()});
    core.adaptiveActions.push_back({change,ui::change.get(),"document-edit-symbolic",ui::receiveFolderLabel.get()});
    gtk_widget_set_size_request(folder,-1,ui::homeFolderHeight);gtk_list_box_append(GTK_LIST_BOX(folderCard),folder);
    auto* shortcut=core.shortcutRow=adw_action_row_new();
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(shortcut),FALSE);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(shortcut),tr("设置快捷键","Set shortcut"));
    adw_action_row_set_title_lines(ADW_ACTION_ROW(shortcut),1);adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(shortcut),2);
    auto* keyAction=button(ui::setKey.get(),G_CALLBACK(onEditShortcut),&core);
    gtk_widget_set_valign(keyAction,GTK_ALIGN_CENTER);adw_action_row_add_suffix(ADW_ACTION_ROW(shortcut),keyAction);
    gtk_widget_set_tooltip_text(shortcut,tr("由桌面门户管理。请在系统设置中调整。","Managed by the desktop portal. Change it in system settings."));
    core.adaptiveActions.push_back({keyAction,ui::setKey.get(),"input-keyboard-symbolic",tr("设置快捷键","Set shortcut")});
    gtk_widget_set_size_request(shortcut,-1,ui::homeShortcutHeight(false));gtk_list_box_append(GTK_LIST_BOX(folderCard),shortcut);

    auto* devicesHead=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);
    auto* label=textLabel(ui::devicesLabel.get(),"tn-group-title");gtk_widget_set_hexpand(label,TRUE);gtk_box_append(GTK_BOX(devicesHead),label);
    auto* count=textLabel("0","dim-label");gtk_box_append(GTK_BOX(devicesHead),count);
    core.homeClear=button(tr("清空","Clear"),G_CALLBACK(+[](GtkButton*,gpointer p){static_cast<Core*>(p)->clearPeerSelection();}),&core);
    gtk_widget_set_tooltip_text(core.homeClear,tr("清空所有已勾选设备","Clear all checked devices"));
    gtk_widget_add_css_class(core.homeClear,"flat");gtk_widget_set_valign(core.homeClear,GTK_ALIGN_CENTER);
    core.heroCounts.push_back(count);gtk_box_append(GTK_BOX(page),devicesHead);
    core.homeDevices=addCard(page);
    auto* modeRow=gtk_list_box_row_new();
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(modeRow),FALSE);
    gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(modeRow),FALSE);gtk_widget_set_focusable(modeRow,FALSE);
    auto* options=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);gtk_widget_add_css_class(options,"tn-device-options");
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(modeRow),options);gtk_list_box_append(GTK_LIST_BOX(core.homeDevices),modeRow);
    auto* mode=core.homeMode=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);
    gtk_widget_add_css_class(mode,"tn-send-mode");
    gtk_widget_set_size_request(mode,-1,ui::homeModeHeight(false));
    auto* modeLabel=textLabel(ui::sendModeLabel.get());gtk_widget_set_hexpand(modeLabel,TRUE);
    gtk_widget_set_valign(modeLabel,GTK_ALIGN_CENTER);gtk_box_append(GTK_BOX(mode),modeLabel);
    auto* choices=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,0);gtk_box_set_homogeneous(GTK_BOX(choices),TRUE);
    gtk_widget_set_size_request(choices,260,-1);
    gtk_widget_add_css_class(choices,"linked");gtk_box_append(GTK_BOX(mode),choices);
    auto makeMode=[&](const ui::Label& caption,SendMode value){
        auto* b=gtk_toggle_button_new_with_label(caption.get());
        gtk_widget_add_css_class(b,"tn-mode-choice");gtk_widget_set_tooltip_text(b,caption.get());
        gtk_accessible_update_property(GTK_ACCESSIBLE(b),GTK_ACCESSIBLE_PROPERTY_LABEL,caption.get(),-1);
        auto* label=GTK_LABEL(gtk_button_get_child(GTK_BUTTON(b)));
        gtk_label_set_ellipsize(label,PANGO_ELLIPSIZE_NONE);
        gtk_label_set_wrap(label,TRUE);gtk_label_set_wrap_mode(label,PANGO_WRAP_WORD_CHAR);
        gtk_label_set_justify(label,GTK_JUSTIFY_CENTER);gtk_label_set_xalign(label,0.5f);
        g_object_set_data(G_OBJECT(b),"tn-send-mode",GINT_TO_POINTER(int(value)));
        g_signal_connect_after(b,"clicked",G_CALLBACK(+[](GtkToggleButton* b,gpointer data){
            auto& core=*static_cast<Core*>(data);
            if(!core.updatingUi){
                auto value=static_cast<SendMode>(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b),"tn-send-mode")));
                core.setSendMode(value);
            }
        }),&core);
        gtk_box_append(GTK_BOX(choices),b);return b;
    };
    core.chooseMode=makeMode(ui::sendChooseEachTime,SendMode::ChooseEachTime);
    core.checkedMode=makeMode(ui::sendChecked,SendMode::Checked);
    gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(core.checkedMode),GTK_TOGGLE_BUTTON(core.chooseMode));
    gtk_box_append(GTK_BOX(options),mode);
    auto* hint=gtk_label_new(ui::selectDevicesHint.get());gtk_label_set_xalign(GTK_LABEL(hint),0);
    gtk_label_set_wrap(GTK_LABEL(hint),TRUE);gtk_label_set_wrap_mode(GTK_LABEL(hint),PANGO_WRAP_WORD_CHAR);
    gtk_widget_add_css_class(hint,"dim-label");gtk_widget_set_hexpand(hint,TRUE);
    auto* hintLine=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);gtk_box_append(GTK_BOX(hintLine),hint);
    gtk_box_append(GTK_BOX(hintLine),core.homeClear);gtk_box_append(GTK_BOX(options),hintLine);
    return page;
}
void updateHome(Core& c){
    if(!c.homeDevices)return;
    gtk_label_set_text(GTK_LABEL(c.homeAccount),c.model.accountLabel());
    gtk_label_set_text(GTK_LABEL(c.homeInfo),c.model.ipv6.empty()?c.model.coreVersionLabel():c.model.ipv6.c_str());
    const bool checked=c.settings.sendMode==SendMode::Checked;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(checked?c.checkedMode:c.chooseMode),TRUE);
    gtk_widget_set_sensitive(c.homeSend,checked?c.model.state==ui::State::Connected:c.model.available());
    gtk_widget_set_visible(c.homeClear,!c.settings.selectedPeers.empty());
    auto totals=std::to_string(c.settings.selectedPeers.size())+tr(" 已勾选"," selected");
    gtk_label_set_text(GTK_LABEL(c.heroCounts.front()),totals.c_str());
    vector<std::pair<string,string>> next;
    for(int i=0;i<c.model.totalCount();++i)if(auto* p=c.model.device(i))
        next.emplace_back(p->key,p->label+(p->online?"\nonline":"\noffline"));
    if(next.empty())next.emplace_back("",c.model.busy()?ui::refreshing.get():tr("没有设备","No devices"));
    if(next!=c.homePeerRows){
        c.homePeerRows=std::move(next);
        // Mode buttons and their keyboard focus survive any peer-list refresh.
        auto* header=gtk_widget_get_first_child(c.homeDevices);
        while(auto* w=gtk_widget_get_next_sibling(header))gtk_list_box_remove(GTK_LIST_BOX(c.homeDevices),w);
        if(!c.model.totalCount()){
            auto* row=adw_action_row_new();adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row),c.homePeerRows.front().second.c_str());
            gtk_widget_set_size_request(row,-1,ui::homeDeviceHeight);gtk_list_box_append(GTK_LIST_BOX(c.homeDevices),row);return;
        }
        for(int i=0;i<c.model.totalCount();++i){
            auto* peer=c.model.device(i);if(!peer)continue;
            auto* row=adw_action_row_new();
            adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row),FALSE);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row),peer->name.empty()?peer->label.c_str():peer->name.c_str());
            auto sub=peer->address+" · "+(peer->online?ui::onlineLabel.get():ui::offlineLabel.get());
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row),sub.c_str());
            adw_action_row_set_title_lines(ADW_ACTION_ROW(row),1);adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(row),1);
            auto* icon=gtk_image_new_from_icon_name(peer->mobile?"phone-symbolic":"computer-symbolic");gtk_image_set_pixel_size(GTK_IMAGE(icon),18);
            gtk_widget_add_css_class(icon,"tn-peer-icon");gtk_widget_set_valign(icon,GTK_ALIGN_CENTER);adw_action_row_add_prefix(ADW_ACTION_ROW(row),icon);
            auto* dot=gtk_label_new("●");gtk_widget_add_css_class(dot,peer->online?"tn-dot-online":"tn-dot-offline");
            adw_action_row_add_suffix(ADW_ACTION_ROW(row),dot);
            auto* toggle=gtk_switch_new();gtk_widget_set_valign(toggle,GTK_ALIGN_CENTER);
            gtk_widget_add_css_class(toggle,"tn-peer-switch");
            gtk_accessible_update_property(GTK_ACCESSIBLE(toggle),GTK_ACCESSIBLE_PROPERTY_LABEL,peer->label.c_str(),-1);
            g_object_set_data_full(G_OBJECT(toggle),"tn-peer-key",g_strdup(peer->key.c_str()),g_free);
            g_object_set_data(G_OBJECT(row),"tn-peer-switch",toggle);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row),toggle);
            adw_action_row_set_activatable_widget(ADW_ACTION_ROW(row),toggle);
            g_signal_connect(toggle,"notify::active",G_CALLBACK(+[](GObject* b,GParamSpec*,gpointer data){
                auto& core=*static_cast<Core*>(data);
                const auto* key=static_cast<const char*>(g_object_get_data(b,"tn-peer-key"));
                if(key&&!core.updatingUi)core.setPeerChecked(key,gtk_switch_get_active(GTK_SWITCH(b)));
            }),&c);
            gtk_widget_set_size_request(row,-1,ui::homeDeviceHeight);gtk_list_box_append(GTK_LIST_BOX(c.homeDevices),row);
        }
    }
    for(auto* row=gtk_widget_get_first_child(c.homeDevices);row;row=gtk_widget_get_next_sibling(row)){
        auto* toggle=static_cast<GtkSwitch*>(g_object_get_data(G_OBJECT(row),"tn-peer-switch"));
        if(!toggle)continue;
        const auto* key=static_cast<const char*>(g_object_get_data(G_OBJECT(toggle),"tn-peer-key"));
        gtk_switch_set_active(toggle,key&&containsPeerKey(c.settings.selectedPeers,key));
    }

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
    auto label=c.model.signedIn?tr("退出登录","Sign out"):tr("登录账号","Sign in");
    presentAction(c.accountButton,label,c.model.signedIn?"system-log-out-symbolic":"system-users-symbolic",
                  tr("账号","Account"),c.compactLayout);
    if(!c.model.signedIn)gtk_widget_add_css_class(c.accountButton,"tn-primary");
    else gtk_widget_remove_css_class(c.accountButton,"tn-primary");
}
void setNavigationCompact(Core& c,bool small){
    if(!c.window||!c.sidebar)return;
    gtk_widget_set_size_request(c.sidebar,small?ui::navNarrow-2:ui::navWide-2,-1);
    auto* scroll=GTK_SCROLLED_WINDOW(c.sidebarScroll);
    int width=small?ui::navNarrow:ui::navWide;
    if(small)gtk_scrolled_window_set_min_content_width(scroll,width);
    gtk_scrolled_window_set_max_content_width(scroll,width);
    if(!small)gtk_scrolled_window_set_min_content_width(scroll,width);
    if(c.navVersion)gtk_widget_set_visible(c.navVersion,!small);
    if(c.brandLabel)gtk_widget_set_visible(c.brandLabel,!small);
    for(int i=0;i<ui::pageCount;++i)if(c.navLabels[i]){gtk_widget_set_visible(c.navLabels[i],!small);gtk_widget_set_halign(gtk_button_get_child(GTK_BUTTON(c.navButtons[i])),small?GTK_ALIGN_CENTER:GTK_ALIGN_FILL);}
    if(c.refreshLabel)gtk_widget_set_visible(c.refreshLabel,!small);
}
void setCompact(Core& c,bool small,GtkWidget* page){
    c.compactLayout=small;
    for(auto pane:c.pageBodies){gtk_widget_set_margin_start(pane,small?ui::compactInset:ui::inset);gtk_widget_set_margin_end(pane,small?ui::compactInset:ui::inset);}
    for(auto icon:c.rowIcons)gtk_widget_set_visible(icon,!small);
    if(c.homeActions)gtk_orientable_set_orientation(GTK_ORIENTABLE(c.homeActions),small?GTK_ORIENTATION_VERTICAL:GTK_ORIENTATION_HORIZONTAL);
    if(c.commandActions)gtk_orientable_set_orientation(GTK_ORIENTABLE(c.commandActions),small?GTK_ORIENTATION_VERTICAL:GTK_ORIENTATION_HORIZONTAL);
    if(auto drive=static_cast<DrivePane*>(g_object_get_data(G_OBJECT(c.window),"tn-sharing-pane")))drive->setCompact(small);
    if(c.homeMode){
        gtk_orientable_set_orientation(GTK_ORIENTABLE(c.homeMode),small?GTK_ORIENTATION_VERTICAL:GTK_ORIENTATION_HORIZONTAL);
        gtk_widget_set_size_request(c.homeMode,-1,ui::homeModeHeight(small));
        gtk_widget_set_size_request(gtk_widget_get_last_child(c.homeMode),small?-1:260,-1);
    }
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
struct RoutePrompt { Core* core; GtkWidget* entry; string identity; bool bypass; };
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
    gtk_widget_add_css_class(GTK_WIDGET(dialog),"tn-window");
    adw_message_dialog_add_responses(dialog,"cancel",tr("取消","Cancel"),"save",tr("保存","Save"),nullptr);
    adw_message_dialog_set_default_response(dialog,"save");adw_message_dialog_set_close_response(dialog,"cancel");
    adw_message_dialog_set_response_appearance(dialog,"save",ADW_RESPONSE_SUGGESTED);
    auto* prompt=new RoutePrompt{&c,entry,c.model.identity,bypass};
    g_object_set_data_full(G_OBJECT(dialog),"tn-route-prompt",prompt,+[](gpointer p){delete static_cast<RoutePrompt*>(p);});
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog),TRUE);c.networkDialog=true;
    g_signal_connect(entry,"changed",G_CALLBACK(+[](GtkEditable* e,gpointer target){
        auto d=ADW_MESSAGE_DIALOG(target);auto p=static_cast<RoutePrompt*>(g_object_get_data(G_OBJECT(d),"tn-route-prompt"));
        if(!p)return;bool valid=true;
        try{if(p->bypass)normalizeBypassRoutes(gtk_editable_get_text(e));else normalizeSubnetRoutes(gtk_editable_get_text(e));}
        catch(...){valid=false;}
        adw_message_dialog_set_response_enabled(d,"save",valid);
        adw_message_dialog_set_body(d,valid?(p->bypass?ui::bypassHelp.get():ui::routeHelp.get()):tr("请输入有效的 IP 地址或 CIDR。","Enter valid IP addresses or CIDRs."));
    }),dialog);
    g_signal_connect(dialog,"response",G_CALLBACK(+[](AdwMessageDialog*,const char* response,gpointer data){
        auto* p=static_cast<RoutePrompt*>(data);auto& core=*p->core;core.networkDialog=false;
        if(core.quitting)return;
        if(strcmp(response,"save")){core.scheduleRefresh();return;}
        try{
            require(core.model.identity==p->identity&&core.model.prefs,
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
        case ui::Control::Autostart:
            core.autostartRow = widget = adw_switch_row_new();
            g_signal_connect(widget, "notify::active", G_CALLBACK(onAutostartChanged), &core);
            break;
        default:return;
        }
        if(ADW_IS_ACTION_ROW(widget)){
            constexpr const char* networkIcons[]={
                "network-transmit-receive-symbolic","network-wired-symbolic","go-next-symbolic","network-server-symbolic",
                "network-transmit-symbolic","go-jump-symbolic","network-receive-symbolic","security-high-symbolic",
                "emblem-system-symbolic","network-server-symbolic","network-wired-symbolic","network-wired-symbolic"};
            static_assert(sizeof(networkIcons)/sizeof(networkIcons[0])==ui::networkCount);
            auto name=ui::networkControl(spec.control)?networkIcons[int(spec.control)-ui::networkFirst]:
                spec.control==ui::Control::Account?"avatar-default-symbolic":spec.control==ui::Control::Autostart?"system-shutdown-symbolic":
                spec.control==ui::Control::AppUpdate?"view-refresh-symbolic":"emblem-system-symbolic";
            auto icon=gtk_image_new_from_icon_name(name);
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

void Core::selectSendFiles(){
    if(quitting||locked||fileDialogPending)return;
    if(settings.sendMode==SendMode::Checked&&settings.selectedPeers.empty()){showNoCheckedRecipients();return;}
    fileDialogPending=true;
    auto dialog=gtk_file_dialog_new();gtk_file_dialog_set_title(dialog,ui::sendFilesLabel.get());
    auto weak=new GWeakRef;g_weak_ref_init(weak,G_OBJECT(app));
    gtk_file_dialog_open_multiple(dialog,window,nullptr,+[](GObject* source,GAsyncResult* result,gpointer data){
        auto weak=static_cast<GWeakRef*>(data);auto app=g_weak_ref_get(weak);
        g_weak_ref_clear(weak);delete weak;
        auto core=app?static_cast<Core*>(g_object_get_data(G_OBJECT(app),"tn-background-core")):nullptr;
        GError* error=nullptr;auto files=gtk_file_dialog_open_multiple_finish(GTK_FILE_DIALOG(source),result,&error);
        PathList paths;
        if(files){
            for(guint i=0;i<g_list_model_get_n_items(files);++i){
                auto file=G_FILE(g_list_model_get_item(files,i));auto path=g_file_get_path(file);
                if(path){paths.emplace_back(path);g_free(path);}g_object_unref(file);
            }
            g_object_unref(files);
        }
        if(core){core->fileDialogPending=false;if(!core->quitting&&!paths.empty())core->requestSend(std::move(paths));}
        g_clear_error(&error);if(app)g_object_unref(app);g_object_unref(source);
    },weak);
}
void Core::openReceiveFolder(){
    if(quitting)return;
    if(g_mkdir_with_parents(settings.receiveDir.c_str(),0700)!=0){
        notify(tr("无法打开接收目录。","Cannot open the receive folder."),title,true);return;
    }
    GError* error=nullptr;auto uri=g_filename_to_uri(settings.receiveDir.c_str(),nullptr,&error);
    if(!uri||!g_app_info_launch_default_for_uri(uri,nullptr,&error))
        notify(tr("无法打开接收目录。","Cannot open the receive folder."),title,true);
    g_free(uri);g_clear_error(&error);
}
// A repeated send without checked recipients uses one native notice. Once
// the user resolves the selection or changes mode, discard its stale advice.
void Core::showNoCheckedRecipients(){
    if(windowVisible()&&toastOverlay){
        if(noCheckedToast)return;
        auto* item=adw_toast_new(ui::noCheckedRecipients.get());adw_toast_set_timeout(item,6);
        noCheckedToast=G_OBJECT(item);g_object_add_weak_pointer(noCheckedToast,reinterpret_cast<gpointer*>(&noCheckedToast));
        adw_toast_overlay_add_toast(ADW_TOAST_OVERLAY(toastOverlay),item);
    }else if(app){
        auto* note=g_notification_new(tr("发送失败","Send failed"));
        g_notification_set_body(note,ui::noCheckedRecipients.get());
        g_application_send_notification(G_APPLICATION(app),"message",note);g_object_unref(note);
    }
}

void Core::dismissNoCheckedRecipients(){
    if(!noCheckedToast)return;
    auto* item=ADW_TOAST(noCheckedToast);
    g_object_remove_weak_pointer(noCheckedToast,reinterpret_cast<gpointer*>(&noCheckedToast));
    noCheckedToast=nullptr;adw_toast_dismiss(item);
}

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
    for(auto warning:heroWarnings){
        const bool startAdvice=!serviceConflict&&!model.busy()&&model.state==ui::State::Failed&&!model.serviceReady;
        const auto message=startAdvice?NativeString(ui::coreStartAdvice.get()):
            serviceConflict&&!model.busy()&&model.state!=ui::State::Connected
                ?ui::conflictMessage():NativeString(ui::conflictWarning.get());
        gtk_label_set_text(GTK_LABEL(warning),message.c_str());
        gtk_widget_set_visible(warning,serviceConflict||startAdvice);
    }
    if(commandActions){
        const bool stop=serviceConflict&&!model.busy()&&model.state!=ui::State::Connected;
        const bool start=stop||(!serviceConflict&&!model.busy()&&model.state==ui::State::Failed&&!model.serviceReady);
        gtk_widget_set_visible(copyStop,stop);gtk_widget_set_visible(copyStart,start);
        gtk_widget_set_visible(commandActions,stop||start);
    }
    for(auto dot:heroDots){
        for(auto css:{"tn-dot-online","tn-dot-offline","tn-dot-error"})gtk_widget_remove_css_class(dot,css);
        gtk_widget_add_css_class(dot,model.state==ui::State::Connected?"tn-dot-online":model.state==ui::State::Failed?"tn-dot-error":"tn-dot-offline");
    }
    updateHome(*this);
    if(settings.sendMode!=SendMode::Checked||!settings.selectedPeers.empty())dismissNoCheckedRecipients();
    if(coreVersionRow)adw_action_row_set_subtitle(ADW_ACTION_ROW(coreVersionRow),model.coreVersionLabel());
    if(coreUpdateButton)gtk_widget_set_sensitive(coreUpdateButton,model.serviceReady&&!networkPending&&!accountPending&&!coreUpdatePending);
    if(accountRow) {
        accountAction(*this);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(accountRow),accountPending?tr("正在处理账号请求…","Working…"):
            model.accountLabel());
        gtk_widget_set_sensitive(accountButton,model.serviceReady&&!accountPending&&!networkPending&&!coreUpdatePending);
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
    if(accountPending||networkPending||networkDialog||coreUpdatePending)return false;
    if(!windowVisible())return bool(picker.window());
    if(exitButton){
        auto pop=gtk_menu_button_get_popover(GTK_MENU_BUTTON(exitButton));
        if(pop&&gtk_widget_get_visible(GTK_WIDGET(pop)))return false;
    }
    return windowVisible()||picker.window();
}

void Core::refreshVisibleShares(){
    if(!windowVisible())return;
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
    dismissNoCheckedRecipients();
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
    compactLayout=networkPage=networkDialog=false;
    toastOverlay=heroSubtitle=heroDot=refreshButton=refreshLabel=nullptr;
    accountRow=accountButton=coreVersionRow=coreUpdateButton=nullptr;
    shortcutRow=receiveDirRow=autostartRow=exitButton=nullptr;
    for(auto& row:networkRows)row=nullptr;
    for(auto& action:networkActions)action=nullptr;
    pageBodies.clear();heroDots.clear();heroSubtitles.clear();heroCounts.clear();heroWarnings.clear();rowIcons.clear();
    commandActions=copyStop=copyStart=nullptr;
    homePeerRows.clear();homeActions=homeSend=homeProgress=homeAccount=homeInfo=homeDevices=homeFolder=homeClear=nullptr;
    homeMode=chooseMode=checkedMode=nullptr;
    sidebar=sidebarScroll=brandLabel=navVersion=pageTitle=nullptr;for(auto& n:navButtons)n=nullptr;for(auto& n:navLabels)n=nullptr;
    adaptiveActions.clear();exitChoices.clear();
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
    gtk_window_set_default_size(core.window,920,690);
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
    adw_header_bar_set_show_title(ADW_HEADER_BAR(header), FALSE);
    auto shell=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,0);
    auto side=core.sidebar=gtk_box_new(GTK_ORIENTATION_VERTICAL,5);gtk_widget_add_css_class(side,"tn-sidebar");
    gtk_widget_set_size_request(side,ui::navWide,-1);
    auto navScroll=core.sidebarScroll=gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(navScroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(navScroll),side);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(navScroll),FALSE);
    gtk_widget_set_vexpand(navScroll,TRUE);gtk_widget_set_hexpand(navScroll,FALSE);gtk_box_append(GTK_BOX(shell),navScroll);
    auto brandRow=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);gtk_widget_set_size_request(brandRow,-1,44);
    auto brand=gtk_image_new_from_icon_name("tailnova");gtk_image_set_pixel_size(GTK_IMAGE(brand),28);
    gtk_widget_set_halign(brand,GTK_ALIGN_CENTER);gtk_widget_set_valign(brand,GTK_ALIGN_CENTER);
    gtk_widget_set_margin_start(brand,6);gtk_box_append(GTK_BOX(brandRow),brand);
    core.brandLabel=textLabel("TailNova","tn-brand");gtk_box_append(GTK_BOX(brandRow),core.brandLabel);
    gtk_box_append(GTK_BOX(side),brandRow);
    g_object_set_data(G_OBJECT(window),"tn-app-logo",brand);
    core.refreshButton=gtk_button_new();gtk_widget_add_css_class(core.refreshButton,"tn-global-refresh");
    auto refreshContent=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,5);
    gtk_box_append(GTK_BOX(refreshContent),gtk_image_new_from_icon_name("view-refresh-symbolic"));
    core.refreshLabel=gtk_label_new(ui::refreshShort.get());gtk_box_append(GTK_BOX(refreshContent),core.refreshLabel);
    gtk_button_set_child(GTK_BUTTON(core.refreshButton),refreshContent);
    g_signal_connect_swapped(core.refreshButton,"clicked",G_CALLBACK(+[](Core* c){c->refreshAll();}),&core);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header),core.refreshButton);
    g_object_set_data(G_OBJECT(window),"tn-global-refresh",core.refreshButton);
    core.pageTitle=gtk_label_new(ui::sections[0].get());gtk_widget_add_css_class(core.pageTitle,"tn-page-title");
    gtk_label_set_ellipsize(GTK_LABEL(core.pageTitle),PANGO_ELLIPSIZE_END);
    gtk_widget_set_margin_start(core.pageTitle,8);adw_header_bar_pack_start(ADW_HEADER_BAR(header),core.pageTitle);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar),header);
    gtk_widget_set_hexpand(toolbar,TRUE);
    gtk_box_append(GTK_BOX(shell),toolbar);
    auto* stack=GTK_STACK(gtk_stack_new());gtk_stack_set_hhomogeneous(stack,FALSE);gtk_stack_set_vhomogeneous(stack,FALSE);
    gtk_stack_set_transition_type(stack,GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    constexpr const char* navIcons[]={"go-home-symbolic","network-workgroup-symbolic","folder-remote-symbolic","emblem-system-symbolic"};
    for(int i=0;i<ui::pageCount;++i){
        auto nav=core.navButtons[i]=gtk_button_new();gtk_widget_add_css_class(nav,"tn-nav-button");
        auto row=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);gtk_widget_set_halign(row,GTK_ALIGN_CENTER);
        auto icon=gtk_image_new_from_icon_name(navIcons[i]);gtk_image_set_pixel_size(GTK_IMAGE(icon),18);gtk_box_append(GTK_BOX(row),icon);
        auto label=core.navLabels[i]=textLabel(ui::sections[i].get());gtk_widget_set_hexpand(label,TRUE);gtk_box_append(GTK_BOX(row),label);
        gtk_widget_set_size_request(nav,-1,42);gtk_button_set_child(GTK_BUTTON(nav),row);
        gtk_widget_set_tooltip_text(nav,ui::sections[i].get());gtk_accessible_update_property(GTK_ACCESSIBLE(nav),GTK_ACCESSIBLE_PROPERTY_LABEL,ui::sections[i].get(),-1);
        g_object_set_data(G_OBJECT(nav),"tn-page",GINT_TO_POINTER(i));
        g_signal_connect(nav,"clicked",G_CALLBACK(+[](GtkButton* button,gpointer target){
            auto stack=GTK_STACK(target);int i=GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button),"tn-page"));
            gtk_stack_set_visible_child_name(stack,ui::pageKeys[i]);
        }),stack);
        gtk_box_append(GTK_BOX(side),nav);
    }
    gtk_widget_add_css_class(core.navButtons[0],"tn-nav-selected");
    auto spacer=gtk_box_new(GTK_ORIENTATION_VERTICAL,0);gtk_widget_set_vexpand(spacer,TRUE);gtk_box_append(GTK_BOX(side),spacer);
    core.navVersion=textLabel(ui::appVersion(),"tn-nav-version");gtk_widget_set_margin_start(core.navVersion,8);
    gtk_box_append(GTK_BOX(side),core.navVersion);
    g_object_set_data(G_OBJECT(window),"tn-sidebar",side);
    GtkWidget *page=nullptr;
    auto mounted=[&](GtkWidget* content,const char* id,int index){
        auto scroll=gtk_scrolled_window_new();gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
        auto col=ADW_CLAMP(adw_clamp_new());adw_clamp_set_unit(col,ADW_LENGTH_UNIT_PX);
        adw_clamp_set_maximum_size(col,ui::pageWidthLimit(static_cast<ui::Page>(index)));adw_clamp_set_child(col,content);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),GTK_WIDGET(col));
        gtk_stack_add_titled(stack,scroll,id,ui::sections[index].get());
    };
    core.pageBodies.clear();core.heroDots.clear();core.heroSubtitles.clear();core.heroCounts.clear();core.heroWarnings.clear();core.rowIcons.clear();
    auto group=[&](ui::Page which){
        auto box=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);gtk_widget_add_css_class(box,"tn-page");
        gtk_widget_set_margin_start(box,ui::inset);gtk_widget_set_margin_end(box,ui::inset);
        gtk_widget_set_margin_top(box,10);gtk_widget_set_margin_bottom(box,ui::inset);
        GtkView view{core,box};
        core.pageBodies.push_back(box);
        if(which==ui::Page::Settings)page=box;
        if(which==ui::Page::Home){makeHome(core,box);return box;}
        if(which==ui::Page::Shares){auto shares=DrivePane::create(core,driveHelper);gtk_box_append(GTK_BOX(box),shares);
            auto ref=static_cast<std::shared_ptr<DrivePane>*>(g_object_get_data(G_OBJECT(shares),"tn-drive"));
            g_object_set_data(G_OBJECT(window),"tn-sharing-pane",ref->get());return box;}
        ui::section(view,which);
        return box;
    };
    for(auto which:{ui::Page::Home,ui::Page::Network,ui::Page::Shares,ui::Page::Settings}){
        const int i=static_cast<int>(which);mounted(group(which),ui::pageKeys[i],i);
    }
    g_signal_connect(stack,"notify::visible-child",G_CALLBACK(+[](GObject* stack,GParamSpec*,gpointer p){
        auto c=static_cast<Core*>(p);if(!c->window||c->updatingUi)return;
        const char* visible=gtk_stack_get_visible_child_name(GTK_STACK(stack));
        for(int i=0;i<ui::pageCount;++i)if(visible&&!strcmp(visible,ui::pageKeys[i])){
            gtk_label_set_text(GTK_LABEL(c->pageTitle),ui::sections[i].get());
            for(int j=0;j<ui::pageCount;++j){
                if(i==j)gtk_widget_add_css_class(c->navButtons[j],"tn-nav-selected");
                else gtk_widget_remove_css_class(c->navButtons[j],"tn-nav-selected");
            }
            break;
        }
        if(visible&&!strcmp(visible,"send-target"))gtk_label_set_text(GTK_LABEL(c->pageTitle),tr("发送到","Send to"));
        if(visible&&!strcmp(visible,"signout"))gtk_label_set_text(GTK_LABEL(c->pageTitle),tr("退出登录","Sign out"));
        c->networkPage=visible&&!strcmp(visible,"network");
        if(c->networkPage)c->refresh(true);
    }),&core);
    g_object_set_data(G_OBJECT(window),"tn-workspace-stack",stack);
    g_object_set_data(G_OBJECT(window),"tn-account-core",&core);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar),GTK_WIDGET(stack));
    adw_toast_overlay_set_child(ADW_TOAST_OVERLAY(overlay), shell);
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
        if(key==GDK_KEY_F6){
            auto* focus=gtk_window_get_focus(c.window);
            auto* stack=GTK_STACK(g_object_get_data(G_OBJECT(c.window),"tn-workspace-stack"));
            if(focus&&(gtk_widget_is_ancestor(focus,c.sidebar)||focus==c.refreshButton)){
                auto* content=gtk_stack_get_visible_child(stack);
                if(!gtk_widget_child_focus(content,GTK_DIR_TAB_FORWARD))gtk_widget_grab_focus(c.refreshButton);
            }else{
                const char* name=gtk_stack_get_visible_child_name(stack);int active=0;
                for(int i=0;i<ui::pageCount;++i)if(name&&!strcmp(name,ui::pageKeys[i]))active=i;
                gtk_widget_grab_focus(c.navButtons[active]);
            }
            return TRUE;
        }
        if(key!=GDK_KEY_F5)return FALSE;
        static_cast<Core*>(data)->refreshAll();return TRUE;
    }),&core);
    gtk_event_controller_set_propagation_phase(keys,GTK_PHASE_CAPTURE);
    gtk_widget_add_controller(window,keys);
    core.applyNetworkUi();
    core.applySettingsUi();
}
} // namespace tn
