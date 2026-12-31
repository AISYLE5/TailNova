// SPDX-License-Identifier: BSD-3-Clause
#include "core.hpp"
#include "../common/bypass.hpp"
#include "../common/drive.hpp"
#include <sys/stat.h>
#include <cstdlib>
#include <thread>
#include <charconv>
#include <chrono>
#include "icons.hpp"
#include <adwaita.h>
#include "../common/workspace.hpp"
#include "../common/theme.hpp"
#include <glib/gstdio.h>
#include "taildrive-tutorial.hpp"
#include <cmath>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <utility>

namespace tn {
namespace {
#include "drive-pane.inc"
#include "theme.inc"
#include "settings-page.inc"
gboolean onCloseRequest(GtkWindow* window, gpointer data) {
    auto* core = static_cast<Core*>(data);
    if(core->quitting)return FALSE;
    if(core->networkDialog)return TRUE; // modal prompt owns its parent until answered
    core->destroyWindow();
    return TRUE;
}

#include "components.inc"
#include "home-page.inc"
#include "layout.inc"
#include "navigation.inc"
#include "bypass-page.inc"
#include "network-page.inc"
#include "preference-rows.inc"
} // namespace

void Core::selectSendFiles(bool displayed){
    if(quitting||locked||fileDialogPending)return;
    withSendScope([this](string identity,string session){
    if(quitting||locked||fileDialogPending)return;
    auto selected=settings.selectionIdentity==identity?settings.selectedPeers:loadAccountSelection(identity);
    if(settings.sendMode==SendMode::Checked&&selected.empty()){showNoCheckedRecipients();return;}
    fileDialogPending=true;fileDialogCancel=g_cancellable_new();
    auto dialog=gtk_file_dialog_new();gtk_file_dialog_set_title(dialog,ui::sendFilesLabel.get());
    struct FileRequest{GWeakRef weak;string identity,session;SendMode mode;PeerKeys selected;uint64_t epoch;};
    auto request=new FileRequest{{},identity,session,settings.sendMode,std::move(selected),sendEpoch};g_weak_ref_init(&request->weak,G_OBJECT(app));
    gtk_file_dialog_open_multiple(dialog,window,fileDialogCancel,+[](GObject* source,GAsyncResult* result,gpointer data){
        auto request=static_cast<FileRequest*>(data);auto app=g_weak_ref_get(&request->weak);
        auto identity=std::move(request->identity),session=std::move(request->session);auto mode=request->mode;auto selected=std::move(request->selected);auto epoch=request->epoch;g_weak_ref_clear(&request->weak);delete request;
        auto core=app?static_cast<Core*>(g_object_get_data(G_OBJECT(app),"tn-background-core")):nullptr;
        GError* error=nullptr;auto files=gtk_file_dialog_open_multiple_finish(GTK_FILE_DIALOG(source),result,&error);
        PathList paths;
        if(files){
            auto count=g_list_model_get_n_items(files);
            if(count>maxFileItems){if(core)core->sendFailed(tr("文件过多，请分批发送。","Too many files. Send smaller batches."));count=0;}
            for(guint i=0;i<count;++i){
                auto file=G_FILE(g_list_model_get_item(files,i));auto path=g_file_get_path(file);
                if(path){paths.emplace_back(path);g_free(path);}g_object_unref(file);
            }
            g_object_unref(files);
        }
        if(core){core->fileDialogPending=false;g_clear_object(&core->fileDialogCancel);if(!core->quitting&&!paths.empty()&&core->sendEpoch==epoch)core->requestScoped(std::move(paths),{},identity,session,mode,std::move(selected));}
        g_clear_error(&error);if(app)g_object_unref(app);g_object_unref(source);
    },request);
    },displayed);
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
    const bool busy=(refreshing&&!quietRefreshing)||refreshAllQueued;
    auto label=busy?ui::refreshing.get():ui::refreshAll.get();
    gtk_accessible_update_property(GTK_ACCESSIBLE(refreshButton),GTK_ACCESSIBLE_PROPERTY_LABEL,label,-1);
}
void Core::refreshAll(){
    if(!canGlobalRefresh())return;
    // A click during an automatic read requests one full refresh after it finishes.
    if(quietRefreshing){
        refreshAllQueued=true;
        syncRefreshUi();
        return;
    }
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
        auto tone=model.state==ui::State::Connected?"tn-dot-online":model.state==ui::State::Failed?"tn-dot-error":"tn-dot-offline";
        if(gtk_widget_has_css_class(dot,tone))continue;
        for(auto css:{"tn-dot-online","tn-dot-offline","tn-dot-error"})gtk_widget_remove_css_class(dot,css);
        gtk_widget_add_css_class(dot,tone);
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
    if(auto page=BypassPage::get(*this))page->sync();
    updatingUi = false;
}

void Core::applySettingsUi() {
    if (!window || updatingUi) return;
    updatingUi = true;
    if (autostartRow) adw_switch_row_set_active(ADW_SWITCH_ROW(autostartRow), autostartEnabled());
    if (receiveDirRow) {
        adw_action_row_set_subtitle(ADW_ACTION_ROW(receiveDirRow), settings.receiveDir.c_str());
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
    if(!showing&&sidebarTick)setNavigationCompact(*this,false);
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
    statusUiVisible=picker.window()!=nullptr;
    if(refreshTimer){g_source_remove(refreshTimer);refreshTimer=0;}
    refreshAgain=refreshAllQueued=false;
    g_object_set_data(G_OBJECT(old),"tn-account-core",nullptr);
    g_signal_handlers_disconnect_by_data(old,this);
    if(windowSurface){g_signal_handlers_disconnect_by_data(windowSurface,this);g_clear_object(&windowSurface);}
    windowShowing=false;
    if(auto stack=g_object_get_data(G_OBJECT(old),"tn-workspace-stack"))g_signal_handlers_disconnect_by_data(stack,this);
    stopSidebarMotion(*this);
    window=nullptr;updatingUi=true;
    compactLayout=networkPage=networkDialog=false;
    toastOverlay=refreshButton=refreshLabel=nullptr;
    accountRow=accountButton=coreVersionRow=coreUpdateButton=nullptr;
    shortcutRow=receiveDirRow=autostartRow=exitButton=nullptr;
    for(auto& row:networkRows)row=nullptr;
    for(auto& action:networkActions)action=nullptr;
    pageBodies.clear();heroDots.clear();heroSubtitles.clear();heroWarnings.clear();rowIcons.clear();
    commandActions=copyStop=copyStart=nullptr;
    homePeerRows.clear();homeActions=homeFiles=homeSend=homeProgress=homeAccount=homeDevices=nullptr;
    progressLabel=emptyDevices=nullptr;
    homeMode=chooseMode=checkedMode=nullptr;
    sidebarToggle=sidebar=sidebarScroll=brandLabel=navVersion=pageTitle=nullptr;for(auto& n:navButtons)n=nullptr;for(auto& n:navLabels)n=nullptr;
    adaptiveActions.clear();exitChoices.clear();
    gtk_window_destroy(old);updatingUi=false;
}

#include "window-shell.inc"
} // namespace tn
