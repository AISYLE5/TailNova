// SPDX-License-Identifier: BSD-3-Clause
struct GtkView {
    Core& core;
    GtkWidget* page;
    GtkWidget* list = nullptr;

    void group(const ui::Label& title,int){
        auto heading=gtk_label_new(title.get());gtk_label_set_xalign(GTK_LABEL(heading),0);
        gtk_widget_add_css_class(heading,"tn-group-title");gtk_widget_set_margin_top(heading,list?ui::groupGap-8:4);
        gtk_widget_set_margin_start(heading,2);gtk_box_append(GTK_BOX(page),heading);
    }
    void card(int, int) { list = addCard(page); }
    void row(const ui::Row& spec, int) {
        GtkWidget *widget=nullptr,*iconAction=nullptr;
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
                    auto caption=control==ui::Control::BypassRoutes?tr("管理","Manage"):routes?ui::change.get():copy?tr("复制","Copy"):tr("打开","Open");
                    action=button(caption,G_CALLBACK(onNetworkAction),&core);
                    if(copy)gtk_widget_add_css_class(action,"tn-quiet");
                    g_object_set_data(G_OBJECT(action),"tn-network-control",GINT_TO_POINTER(int(control)));
                    core.adaptiveActions.push_back({action,caption,routes?"document-edit-symbolic":copy?"edit-copy-symbolic":"external-link-symbolic",label});
                }
                core.networkActions[index]=iconAction=action;
                gtk_widget_set_valign(action,GTK_ALIGN_CENTER);
                adw_action_row_add_suffix(ADW_ACTION_ROW(widget),action);
            }
            core.networkRows[index]=widget;
        }else switch (spec.control) {
        case ui::Control::AppUpdate:
        case ui::Control::CoreUpdate: {
            bool app=spec.control==ui::Control::AppUpdate;
            widget=adw_action_row_new();auto check=button(tr("检查更新","Check updates"),G_CALLBACK(onVersionCheck),&core);
            iconAction=check;
            core.adaptiveActions.push_back({check,tr("检查更新","Check updates"),"view-refresh-symbolic",label});
            if(app)g_object_set_data(G_OBJECT(check),"tn-app-version-check",GINT_TO_POINTER(1));
            else {core.coreVersionRow=widget;core.coreUpdateButton=check;}
            adw_action_row_set_subtitle(ADW_ACTION_ROW(widget),app?ui::appVersion():core.model.coreVersionLabel());
            gtk_widget_set_valign(check,GTK_ALIGN_CENTER);adw_action_row_add_suffix(ADW_ACTION_ROW(widget),check);break;
        }
        case ui::Control::Folder:{
            core.receiveDirRow=widget=adw_action_row_new();
            auto open=button(tr("打开","Open"),G_CALLBACK(+[](GtkButton*,gpointer p){static_cast<Core*>(p)->openReceiveFolder();}),&core);
            auto change=button(ui::change.get(),G_CALLBACK(onChooseReceiveDir),&core);
            for(auto w:{open,change}){
                gtk_widget_set_valign(w,GTK_ALIGN_CENTER);
                adw_action_row_add_suffix(ADW_ACTION_ROW(widget),w);
            }
            core.adaptiveActions.push_back({open,tr("打开","Open"),"folder-open-symbolic",label});
            core.adaptiveActions.push_back({change,ui::change.get(),"document-edit-symbolic",label});
            break;
        }
        case ui::Control::Shortcut:{
            core.shortcutRow=widget=adw_action_row_new();
            auto key=button(ui::setKey.get(),G_CALLBACK(onEditShortcut),&core);
            gtk_widget_set_valign(key,GTK_ALIGN_CENTER);
            adw_action_row_add_suffix(ADW_ACTION_ROW(widget),key);
            core.adaptiveActions.push_back({key,ui::setKey.get(),"input-keyboard-symbolic",label});
            break;
        }
        case ui::Control::Drive:return; // Shown as a workspace page.
        case ui::Control::Account:
            core.accountRow=widget=adw_action_row_new();
            core.accountButton=button(tr("登录账号","Sign in"),G_CALLBACK(onAccount),&core);
            iconAction=core.accountButton;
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
            addRowIcon(core,widget,spec.control,iconAction);
            adw_action_row_set_title_lines(ADW_ACTION_ROW(widget),2);
            adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(widget),2);
        }
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(widget),FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(widget),label);
        gtk_widget_set_size_request(widget,-1,spec.height);
        gtk_list_box_append(GTK_LIST_BOX(list), widget);
    }
};
