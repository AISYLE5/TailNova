// SPDX-License-Identifier: BSD-3-Clause
GtkWidget* makeHome(Core& core,GtkWidget* page){
    auto* card=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);
    gtk_widget_add_css_class(card,"tn-home-card");
    auto* status=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);
    auto* dot=gtk_label_new("●");gtk_widget_add_css_class(dot,"tn-dot");
    gtk_widget_add_css_class(dot,"tn-dot-offline");
    gtk_box_append(GTK_BOX(status),dot);
    auto* subtitle=textLabel(core.model.subtitle.c_str(),"tn-home-title");
    gtk_box_append(GTK_BOX(status),subtitle);
    gtk_widget_set_hexpand(status,TRUE);
    gtk_widget_set_valign(status,GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(card),status);
    core.homeAccount=textLabel(core.model.accountLabel());
    gtk_widget_set_valign(core.homeAccount,GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(core.homeAccount,FALSE);
    gtk_box_append(GTK_BOX(card),core.homeAccount);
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
    core.heroDots.push_back(dot);core.heroSubtitles.push_back(subtitle);core.heroWarnings.push_back(warning);
    gtk_box_append(GTK_BOX(page),card);
    auto* actions=core.homeActions=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);
    gtk_widget_set_margin_top(actions,6);
    auto* send=core.homeSend=button(ui::send.get(),G_CALLBACK(+[](GtkButton*,gpointer p){
        static_cast<Core*>(p)->requestSend({}, {},true);
    }),&core,"suggested-action");
    buttonIcon(send,ui::Icon::Clipboard);
    gtk_widget_add_css_class(send,"tn-send");
    gtk_widget_set_size_request(send,-1,ui::homeQuickHeight);
    gtk_widget_set_valign(send,GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(actions),send);
    auto* files=core.homeFiles=button(ui::sendFilesLabel.get(),G_CALLBACK(+[](GtkButton*,gpointer p){
        static_cast<Core*>(p)->selectSendFiles(true);
    }),&core,"tn-files");
    buttonIcon(files,ui::Icon::File);
    gtk_widget_set_size_request(files,-1,ui::homeQuickHeight);
    gtk_widget_set_valign(files,GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(actions),files);
    gtk_box_append(GTK_BOX(page),actions);
    core.homeDevices=addCard(page);
    auto* modeRow=gtk_list_box_row_new();
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(modeRow),FALSE);
    gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(modeRow),FALSE);gtk_widget_set_focusable(modeRow,FALSE);
    auto* options=gtk_box_new(GTK_ORIENTATION_VERTICAL,0);gtk_widget_add_css_class(options,"tn-device-options");
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(modeRow),options);gtk_list_box_append(GTK_LIST_BOX(core.homeDevices),modeRow);
    auto* mode=core.homeMode=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);
    gtk_widget_add_css_class(mode,"tn-send-mode");
    gtk_widget_set_size_request(mode,-1,ui::homeModeHeight);
    auto* modeLabel=textLabel(ui::sendModeLabel.get());gtk_widget_set_hexpand(modeLabel,TRUE);
    gtk_widget_set_valign(modeLabel,GTK_ALIGN_CENTER);gtk_box_append(GTK_BOX(mode),modeLabel);
    auto* choices=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);gtk_box_set_homogeneous(GTK_BOX(choices),TRUE);
    gtk_widget_set_valign(choices,GTK_ALIGN_CENTER);gtk_box_append(GTK_BOX(mode),choices);
    auto makeMode=[&](const ui::Label& caption,SendMode value){
        auto* b=gtk_toggle_button_new_with_label(caption.get());
        gtk_widget_add_css_class(b,"tn-mode-choice");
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
        auto* keys=gtk_event_controller_key_new();
        g_signal_connect(keys,"key-pressed",G_CALLBACK(+[](GtkEventControllerKey*,guint key,guint,GdkModifierType mods,gpointer data)->gboolean{
            if((mods&gtk_accelerator_get_default_mod_mask())||(key!=GDK_KEY_Left&&key!=GDK_KEY_Right))return FALSE;
            auto& c=*static_cast<Core*>(data);
            auto* target=key==GDK_KEY_Left?c.chooseMode:c.checkedMode;
            gtk_widget_grab_focus(target);
            if(!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(target)))g_signal_emit_by_name(target,"clicked");
            return TRUE;
        }),&core);
        gtk_widget_add_controller(b,keys);
        gtk_box_append(GTK_BOX(choices),b);return b;
    };
    core.chooseMode=makeMode(ui::sendChooseEachTime,SendMode::ChooseEachTime);
    core.checkedMode=makeMode(ui::sendChecked,SendMode::Checked);
    gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(core.checkedMode),GTK_TOGGLE_BUTTON(core.chooseMode));
    gtk_box_append(GTK_BOX(options),mode);
    core.emptyDevices=adw_action_row_new();
    auto settings=gtk_button_new_with_label(ui::sections[int(ui::Page::Settings)].get());
    gtk_widget_set_valign(settings,GTK_ALIGN_CENTER);
    g_signal_connect_swapped(settings,"clicked",G_CALLBACK(+[](Core* c){
        g_signal_emit_by_name(c->navButtons[int(ui::Page::Settings)],"clicked");
        gtk_widget_grab_focus(c->accountButton);
    }),&core);
    adw_action_row_add_suffix(ADW_ACTION_ROW(core.emptyDevices),settings);
    g_object_set_data(G_OBJECT(core.emptyDevices),"tn-sign-in-settings",settings);
    gtk_list_box_append(GTK_LIST_BOX(core.homeDevices),core.emptyDevices);
    // The mode header and placeholder sort ahead of all keyed device rows.
    g_object_set_data(G_OBJECT(modeRow),"tn-order",GINT_TO_POINTER(-1));
    gtk_list_box_set_sort_func(GTK_LIST_BOX(core.homeDevices),+[](GtkListBoxRow* a,GtkListBoxRow* b,gpointer){
        return GPOINTER_TO_INT(g_object_get_data(G_OBJECT(a),"tn-order"))-
               GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b),"tn-order"));
    },nullptr,nullptr);
    return page;
}
Core::PeerRow makePeer(Core& c,const string& key){
    auto* row=adw_action_row_new();
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row),FALSE);
    adw_action_row_set_title_lines(ADW_ACTION_ROW(row),1);
    adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(row),1);
    auto* icon=makeIcon(ui::Icon::Computer);
    gtk_widget_add_css_class(icon,"tn-peer-icon");
    adw_action_row_add_prefix(ADW_ACTION_ROW(row),icon);
    auto* peerSwitch=gtk_switch_new();
    gtk_widget_set_valign(peerSwitch,GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(peerSwitch,"tn-peer-switch");
    g_object_set_data_full(G_OBJECT(peerSwitch),"tn-peer-key",g_strdup(key.c_str()),g_free);
    g_object_set_data(G_OBJECT(row),"tn-peer-switch",peerSwitch);
    adw_action_row_add_suffix(ADW_ACTION_ROW(row),peerSwitch);
    g_signal_connect(peerSwitch,"notify::active",G_CALLBACK(+[](GtkSwitch* b,GParamSpec*,gpointer data){
        auto& core=*static_cast<Core*>(data);
        auto key=static_cast<const char*>(g_object_get_data(G_OBJECT(b),"tn-peer-key"));
        if(!core.updatingUi&&core.settings.sendMode==SendMode::Checked)core.setPeerChecked(key,gtk_switch_get_active(b));
    }),&c);
    gtk_widget_set_size_request(row,-1,ui::homeDeviceHeight);
    return {row,peerSwitch,icon};
}
void updateHome(Core& c){
    if(!c.homeDevices)return;
    gtk_widget_set_visible(c.homeAccount,c.model.signedIn);
    gtk_label_set_text(GTK_LABEL(c.homeAccount),c.model.accountLabel());
    const bool checked=c.settings.sendMode==SendMode::Checked;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(checked?c.checkedMode:c.chooseMode),TRUE);
    bool canSend=checked?c.model.state==ui::State::Connected:c.model.available();
    gtk_widget_set_sensitive(c.homeSend,canSend);
    gtk_widget_set_sensitive(c.homeFiles,checked?c.model.state==ui::State::Connected:c.model.available(false));
    auto list=GTK_LIST_BOX(c.homeDevices);
    gtk_widget_set_visible(c.emptyDevices,!c.model.totalCount());
    auto settings=GTK_WIDGET(g_object_get_data(G_OBJECT(c.emptyDevices),"tn-sign-in-settings"));
    gtk_widget_set_visible(settings,c.model.serviceReady&&!c.model.signedIn);
    if(!c.model.totalCount())
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(c.emptyDevices),c.model.emptyMessage().c_str());
    // Keep widget identity (including keyboard focus) across status and order changes.
    bool reordered=false;
    for(int i=0;i<c.model.totalCount();++i){
        const auto& d=*c.model.device(i);
        auto [it,created]=c.homePeerRows.try_emplace(d.key);
        if(created)it->second=makePeer(c,d.key);
        auto& widget=it->second;auto row=widget.row,peerSwitch=widget.peerSwitch,icon=widget.icon;
        if(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row),"tn-order"))!=i+1){
            g_object_set_data(G_OBJECT(row),"tn-order",GINT_TO_POINTER(i+1));
            reordered|=!created;
        }
        if(created)gtk_list_box_append(list,row);
        if(!widget.shown||*widget.shown!=d){
            if(!widget.shown||widget.shown->mobile!=d.mobile)setIcon(icon,ui::deviceIcon(d.mobile));
            if(d.online)gtk_widget_remove_css_class(icon,"offline");else gtk_widget_add_css_class(icon,"offline");
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row),d.label.c_str());
            const auto state=d.presence();
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row),state);
            const auto desc=d.fullLabel();
            gtk_accessible_update_property(GTK_ACCESSIBLE(row),GTK_ACCESSIBLE_PROPERTY_DESCRIPTION,state,-1);
            gtk_accessible_update_property(GTK_ACCESSIBLE(peerSwitch),GTK_ACCESSIBLE_PROPERTY_LABEL,desc.c_str(),-1);
            widget.shown=d;
        }
        if(created||gtk_widget_get_visible(peerSwitch)!=checked){
            if(!checked&&gtk_widget_has_focus(peerSwitch))gtk_widget_grab_focus(c.chooseMode);
            adw_action_row_set_activatable_widget(ADW_ACTION_ROW(row),checked?peerSwitch:nullptr);
            gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row),checked);
            gtk_widget_set_focusable(row,checked);
            gtk_widget_set_visible(peerSwitch,checked);
        }
        bool selected=containsPeerKey(c.settings.selectedPeers,d.key);
        if(gtk_switch_get_active(GTK_SWITCH(peerSwitch))!=selected)gtk_switch_set_active(GTK_SWITCH(peerSwitch),selected);
    }
    if(c.homePeerRows.size()>size_t(c.model.totalCount())){
        std::erase_if(c.homePeerRows,[&](const auto& entry){
            auto row=entry.second.row;
            int index=GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row),"tn-order"))-1;
            auto device=c.model.device(index);
            if(device&&device->key==entry.first)return false;
            gtk_list_box_remove(list,row);
            return true;
        });
    }
    if(reordered)gtk_list_box_invalidate_sort(list);
}
