// SPDX-License-Identifier: BSD-3-Clause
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
struct RoutePrompt { Core* core; GtkWidget* entry; string identity; };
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
    if(!c.networkAvailable()||c.networkDialog)return;
    if(control==ui::Control::BypassRoutes){
        if(c.model.bypassEditable())BypassPage::open(c);
        return;
    }
    if(control!=ui::Control::AdvertiseRoutes)return;
    auto heading=tr("发布子网路由","Advertise subnet routes");
    auto dialog=ADW_MESSAGE_DIALOG(adw_message_dialog_new(c.window,nullptr,nullptr));
    gtk_window_set_title(GTK_WINDOW(dialog),heading);
    auto form=gtk_box_new(GTK_ORIENTATION_VERTICAL,10);
    auto line=[&](const char* value,const char* style){
        auto label=gtk_label_new(value);
        gtk_label_set_wrap(GTK_LABEL(label),TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(label),PANGO_WRAP_WORD_CHAR);
        gtk_label_set_max_width_chars(GTK_LABEL(label),42);
        gtk_label_set_xalign(GTK_LABEL(label),0);
        if(style)gtk_widget_add_css_class(label,style);
        gtk_box_append(GTK_BOX(form),label);
        return label;
    };
    line(heading,"title-2");
    line(ui::routeHelp.get(),nullptr);
    auto entry=gtk_entry_new();gtk_entry_set_max_length(GTK_ENTRY(entry),16384);
    gtk_editable_set_text(GTK_EDITABLE(entry),c.model.prefs->routes.c_str());
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry),"192.168.1.0/24, fd12:3456::/64");
    gtk_box_append(GTK_BOX(form),entry);
    gtk_accessible_update_property(GTK_ACCESSIBLE(entry),GTK_ACCESSIBLE_PROPERTY_LABEL,heading,-1);
    auto error=line(tr("请输入有效的 IPv4/IPv6 CIDR 网段。","Enter valid IPv4/IPv6 CIDR subnets."),"tn-dot-error");
    gtk_widget_set_visible(error,FALSE);
    g_object_set_data(G_OBJECT(entry),"tn-route-error",error);
    adw_message_dialog_set_extra_child(dialog,form);
    gtk_entry_set_activates_default(GTK_ENTRY(entry),TRUE);
    gtk_widget_add_css_class(GTK_WIDGET(dialog),"tn-window");
    adw_message_dialog_add_responses(dialog,"cancel",tr("取消","Cancel"),"save",tr("保存","Save"),nullptr);
    adw_message_dialog_set_default_response(dialog,"save");adw_message_dialog_set_close_response(dialog,"cancel");
    adw_message_dialog_set_response_appearance(dialog,"save",ADW_RESPONSE_SUGGESTED);
    auto* prompt=new RoutePrompt{&c,entry,c.model.identity};
    g_object_set_data_full(G_OBJECT(dialog),"tn-route-prompt",prompt,+[](gpointer p){delete static_cast<RoutePrompt*>(p);});
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog),TRUE);c.networkDialog=true;
    g_signal_connect(entry,"changed",G_CALLBACK(+[](GtkEditable* e,gpointer target){
        auto d=ADW_MESSAGE_DIALOG(target);auto p=static_cast<RoutePrompt*>(g_object_get_data(G_OBJECT(d),"tn-route-prompt"));
        if(!p)return;
        bool valid=true;
        try{normalizeSubnetRoutes(gtk_editable_get_text(e));}
        catch(...){valid=false;}
        adw_message_dialog_set_response_enabled(d,"save",valid);
        auto error=GTK_WIDGET(g_object_get_data(G_OBJECT(e),"tn-route-error"));
        gtk_widget_set_visible(error,!valid);
        if(valid)gtk_widget_remove_css_class(GTK_WIDGET(e),"error");
        else gtk_widget_add_css_class(GTK_WIDGET(e),"error");
        gtk_accessible_update_state(GTK_ACCESSIBLE(e),GTK_ACCESSIBLE_STATE_INVALID,
            valid?GTK_ACCESSIBLE_INVALID_FALSE:GTK_ACCESSIBLE_INVALID_TRUE,-1);
    }),dialog);
    g_signal_connect(dialog,"response",G_CALLBACK(+[](AdwMessageDialog*,const char* response,gpointer data){
        auto* p=static_cast<RoutePrompt*>(data);auto& core=*p->core;core.networkDialog=false;
        if(core.quitting)return;
        if(strcmp(response,"save")){core.scheduleRefresh();return;}
        try{
            require(core.model.identity==p->identity&&core.model.prefs,
                    tr("内核或账号已切换，请刷新重试。","Backend or account changed. Refresh and try again."));
            auto value=normalizeSubnetRoutes(gtk_editable_get_text(GTK_EDITABLE(p->entry)));
            if(value!=core.model.prefs->routes)core.changeNetworkPreference(NetworkSetting::AdvertiseRoutes,value);
        }catch(const Error& e){core.toast(e.hasMessage()?e.what():(tr("请输入有效的 CIDR 子网。","Enter valid CIDR subnets.")),true);}
    }),prompt);
    gtk_window_set_focus(GTK_WINDOW(dialog),entry);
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
        const bool failed=c.networkFeedback.failed&&c.networkFeedback.matches(c.model,control);
        if(failed)gtk_widget_add_css_class(row,"tn-failed");else gtk_widget_remove_css_class(row,"tn-failed");
        bool enabled=(c.networkAvailable()||c.networkPending||c.refreshing)&&c.model.canChange(control);
        string sub;
        if(control<=ui::Control::WebClient)sub=c.networkFeedback.detail(c.model,control);
        if(control<=ui::Control::WebClient){
            if(c.networkFeedback.matches(c.model,control)&&!failed)gtk_widget_add_css_class(row,"tn-pending");
            else gtk_widget_remove_css_class(row,"tn-pending");
        }
        if(ui::networkToggle(control)){
            const bool on=c.model.prefs&&c.model.prefs->enabled(ui::setting(control));
            if(!c.networkFeedback.matches(c.model,control)||failed)adw_switch_row_set_active(ADW_SWITCH_ROW(row),on);
            gtk_widget_set_sensitive(row,enabled&&!(c.networkPending&&c.networkFeedback.matches(c.model,control)));
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row),sub.c_str());
            continue;
        }
        switch(control){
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
