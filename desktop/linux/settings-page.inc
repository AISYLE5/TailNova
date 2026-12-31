// SPDX-License-Identifier: BSD-3-Clause
struct AccountWait { GWeakRef application; };
void startAccount(Core& c,bool logout) {
    if(c.accountPending || c.networkPending || c.coreUpdatePending || c.quitting || !c.model.serviceReady)return;
    if(logout){
        if(!validPeerKey(c.model.identity)||!validSession(c.model.session))return;
        c.accountPending=true;c.applyNetworkUi();
        struct Work{GWeakRef app;string identity,session;};
        auto* work=new Work{{},c.model.identity,c.model.session};g_weak_ref_init(&work->app,G_OBJECT(c.app));
        auto task=g_task_new(nullptr,nullptr,+[](GObject*,GAsyncResult* result,gpointer data){
            std::unique_ptr<Work> request(static_cast<Work*>(data));
            auto object=g_weak_ref_get(&request->app);g_weak_ref_clear(&request->app);
            auto ok=g_task_propagate_boolean(G_TASK(result),nullptr);
            if(object){auto* core=static_cast<Core*>(g_object_get_data(G_OBJECT(object),"tn-background-core"));
                if(core&&!core->quitting){core->accountPending=false;core->applyNetworkUi();core->refresh();
                    core->toast(ok?tr("账号状态已更新。","Account status updated."):tr("账号操作未完成。","Account action did not finish."),!ok);}
                g_object_unref(object);}
        },work);
        g_task_set_task_data(task,work,nullptr);
        g_task_run_in_thread(task,+[](GTask* t,gpointer,gpointer data,GCancellable*){
            auto* request=static_cast<Work*>(data);
            try{runBoundLogout(request->identity,request->session);g_task_return_boolean(t,true);}
            catch(...){g_task_return_boolean(t,false);}
        });g_object_unref(task);return;
    }
    GError* e=nullptr;
    auto p=g_subprocess_new(GSubprocessFlags(G_SUBPROCESS_FLAGS_STDOUT_SILENCE|G_SUBPROCESS_FLAGS_STDERR_SILENCE),&e,
        "/usr/lib/tailnova/core/tailscale","--tailnova-gui-account","login",nullptr);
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
            if(i){
                g_object_set_data(G_OBJECT(button),"tn-confirm",GINT_TO_POINTER(1));
                gtk_widget_add_css_class(button,"tn-danger");
            }else g_object_set_data(G_OBJECT(pane),"tn-cancel",button);
            gtk_box_append(GTK_BOX(actions),button);
            g_signal_connect(button,"clicked",G_CALLBACK(+[](GtkButton* b,gpointer user){
                auto& c=*static_cast<Core*>(user);auto stack=GTK_STACK(g_object_get_data(G_OBJECT(c.window),"tn-workspace-stack"));
                auto pane=gtk_stack_get_visible_child(stack);
                const char* observed=(const char*)g_object_get_data(G_OBJECT(pane),"tn-account-id");
                const char* observedSession=(const char*)g_object_get_data(G_OBJECT(pane),"tn-account-session");
                bool proceed=g_object_get_data(G_OBJECT(b),"tn-confirm")&&observed&&observedSession&&c.model.identity==observed&&c.model.session==observedSession;
                gtk_stack_set_visible_child_name(stack,"settings");
                if(!proceed)gtk_widget_grab_focus(c.accountButton);
                if(proceed&&c.model.signedIn&&!c.accountPending)startAccount(c,true);
            }),&c);
        }
        auto keys=gtk_event_controller_key_new();
        g_signal_connect(keys,"key-pressed",G_CALLBACK(+[](GtkEventControllerKey*,guint key,guint,GdkModifierType,gpointer data)->gboolean{
            if(key!=GDK_KEY_Escape)return FALSE;
            g_signal_emit_by_name(g_object_get_data(G_OBJECT(data),"tn-cancel"),"clicked");return TRUE;
        }),pane);
        gtk_widget_add_controller(pane,keys);
        gtk_stack_add_named(stack,pane,"signout");
    }
    g_object_set_data_full(G_OBJECT(pane),"tn-account-id",g_strdup(c.model.identity.c_str()),g_free);
    g_object_set_data_full(G_OBJECT(pane),"tn-account-session",g_strdup(c.model.session.c_str()),g_free);
    gtk_stack_set_visible_child(stack,pane);
    gtk_widget_grab_focus(GTK_WIDGET(g_object_get_data(G_OBJECT(pane),"tn-cancel")));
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
