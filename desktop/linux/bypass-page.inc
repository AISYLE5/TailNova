// SPDX-License-Identifier: BSD-3-Clause
struct BypassPage {
    Core& c;
    GtkWidget *body{},*summary{},*list{},*add{},*empty{};
    GtkStack* stack{};
    vector<BypassRule> rules;
    string scope,config;
    bool binding=false;
    explicit BypassPage(Core& core):c(core){}
    static BypassPage* get(Core& c){
        return static_cast<BypassPage*>(g_object_get_data(G_OBJECT(c.window),"tn-bypass"));
    }
    static void open(Core& c){
        auto p=get(c);
        if(!p){
            p=new BypassPage(c);
            g_object_set_data_full(G_OBJECT(c.window),"tn-bypass",p,+[](gpointer data){delete static_cast<BypassPage*>(data);});
            p->build();
        }
        gtk_stack_set_visible_child_name(p->stack,"bypass");
        p->sync();
    }
    void build(){
        stack=GTK_STACK(g_object_get_data(G_OBJECT(c.window),"tn-workspace-stack"));
        auto scroll=gtk_scrolled_window_new();
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
        body=gtk_box_new(GTK_ORIENTATION_VERTICAL,12);
        gtk_widget_add_css_class(body,"tn-page");
        for(auto margin:{gtk_widget_set_margin_start,gtk_widget_set_margin_end,gtk_widget_set_margin_bottom})margin(body,ui::inset);
        gtk_widget_set_margin_top(body,ui::sectionTop);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),body);
        gtk_stack_add_named(stack,scroll,"bypass");
        auto bar=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);
        auto back=gtk_button_new_from_icon_name("go-previous-symbolic");
        gtk_accessible_update_property(GTK_ACCESSIBLE(back),GTK_ACCESSIBLE_PROPERTY_LABEL,tr("返回网络","Back to network"),-1);
        g_signal_connect_swapped(back,"clicked",G_CALLBACK(+[](GtkStack* stack){gtk_stack_set_visible_child_name(stack,"network");}),stack);
        summary=gtk_label_new("");gtk_label_set_xalign(GTK_LABEL(summary),0);
        gtk_label_set_ellipsize(GTK_LABEL(summary),PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(summary,TRUE);
        add=gtk_button_new_with_label(tr("＋ 添加规则","+ Add rule"));
        gtk_widget_add_css_class(add,"suggested-action");
        g_signal_connect_swapped(add,"clicked",G_CALLBACK(+[](BypassPage* p){p->edit(-1);}),this);
        for(auto w:{back,summary,add})gtk_box_append(GTK_BOX(bar),w);
        gtk_box_append(GTK_BOX(body),bar);
        list=gtk_list_box_new();gtk_list_box_set_selection_mode(GTK_LIST_BOX(list),GTK_SELECTION_NONE);
        gtk_widget_add_css_class(list,"boxed-list");gtk_widget_add_css_class(list,"tn-section-card");
        g_signal_connect(list,"row-activated",G_CALLBACK(+[](GtkListBox*,GtkListBoxRow* row,gpointer data){
            static_cast<BypassPage*>(data)->edit(gtk_list_box_row_get_index(row));
        }),this);
        gtk_box_append(GTK_BOX(body),list);
        g_object_set_data(G_OBJECT(scroll),"tn-rules",list);
        empty=gtk_label_new(tr("暂无绕行规则","No bypass rules"));
        gtk_widget_add_css_class(empty,"dim-label");
        gtk_box_append(GTK_BOX(body),empty);
    }
    bool available()const{
        return c.networkAvailable()&&c.model.bypassEditable()&&scope==c.model.identity&&config==*c.model.prefs->bypassRoutes;
    }
    void sync(){
        if(!gtk_widget_get_child_visible(GTK_WIDGET(gtk_stack_get_child_by_name(stack,"bypass"))))return;
        binding=true;
        scope=c.model.identity;
        auto next=c.model.bypassEditable()?*c.model.prefs->bypassRoutes:"[]";
        if(next!=config){config=std::move(next);rules=bypassRules(config);}
        auto label=c.model.bypassLabel();
        gtk_label_set_text(GTK_LABEL(summary),label.c_str());
        gtk_widget_set_sensitive(add,available()&&rules.size()<32);
        gtk_widget_set_sensitive(list,available());
        gtk_widget_set_visible(empty,rules.empty());
        gtk_widget_set_visible(list,!rules.empty());
        for(size_t i=0;i<rules.size();++i){
            auto& r=rules[i];
            auto row=gtk_list_box_get_row_at_index(GTK_LIST_BOX(list),int(i));
            if(!row){
                row=GTK_LIST_BOX_ROW(adw_action_row_new());
                adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row),FALSE);
                gtk_list_box_row_set_activatable(row,TRUE);
                auto sw=gtk_switch_new();gtk_widget_set_valign(sw,GTK_ALIGN_CENTER);
                adw_action_row_add_suffix(ADW_ACTION_ROW(row),sw);
                adw_action_row_add_suffix(ADW_ACTION_ROW(row),gtk_image_new_from_icon_name("go-next-symbolic"));
                g_object_set_data(G_OBJECT(row),"tn-switch",sw);
                g_object_set_data(G_OBJECT(sw),"tn-index",GUINT_TO_POINTER(i));
                g_signal_connect(sw,"notify::active",G_CALLBACK(+[](GtkSwitch* sw,GParamSpec*,gpointer data){
                    auto p=static_cast<BypassPage*>(data);
                    if(p->binding||!p->available())return;
                    auto next=p->rules;
                    auto i=GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(sw),"tn-index"));
                    if(i>=next.size())return;
                    next[i].enabled=gtk_switch_get_active(sw);
                    try{p->c.changeNetworkPreference(NetworkSetting::BypassRoutes,encodeBypass(next));}
                    catch(const Error& e){p->c.toast(e.what(),true);p->sync();}
                }),this);
                gtk_list_box_append(GTK_LIST_BOX(list),GTK_WIDGET(row));
            }
            auto sw=GTK_SWITCH(g_object_get_data(G_OBJECT(row),"tn-switch"));
            if(!c.networkPending)gtk_switch_set_active(sw,r.enabled);
            gtk_accessible_update_property(GTK_ACCESSIBLE(sw),GTK_ACCESSIBLE_PROPERTY_LABEL,r.title().c_str(),-1);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row),r.title().c_str());
            auto sub=r.traffic()+"\n"+r.state(c.model.bypassState(i))+" · "+r.device;
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row),sub.c_str());
        }
        while(auto extra=gtk_list_box_get_row_at_index(GTK_LIST_BOX(list),int(rules.size())))
            gtk_list_box_remove(GTK_LIST_BOX(list),GTK_WIDGET(extra));
        binding=false;
    }
    struct Editor {
        BypassPage& page;
        int index;
        string scope,config;
        GtkWidget *enabled{},*name{},*dst{},*device{},*scopeInput{},*proto{},*ports{},*when{},*error{};
        AdwMessageDialog* dialog{};
        BypassRule original;
        Editor(BypassPage& p,int i):page(p),index(i),scope(p.scope),config(p.config){}
        static string text(GtkWidget* field){return gtk_editable_get_text(GTK_EDITABLE(field));}
        static void attach(GtkGrid* grid,int row,const char* caption,GtkWidget* input){
            auto label=gtk_label_new(caption);
            gtk_label_set_xalign(GTK_LABEL(label),0);
            gtk_label_set_wrap(GTK_LABEL(label),TRUE);
            gtk_widget_set_halign(label,GTK_ALIGN_START);
            gtk_widget_set_valign(label,GTK_ALIGN_CENTER);
            gtk_label_set_mnemonic_widget(GTK_LABEL(label),input);
            gtk_accessible_update_property(GTK_ACCESSIBLE(input),GTK_ACCESSIBLE_PROPERTY_LABEL,caption,-1);
            gtk_grid_attach(grid,label,0,row,1,1);
            gtk_widget_set_hexpand(input,TRUE);
            gtk_widget_set_valign(input,GTK_ALIGN_CENTER);
            gtk_grid_attach(grid,input,1,row,1,1);
        }
        static GtkWidget* field(GtkGrid* grid,int row,const char* caption,const char* hint,const string& value){
            auto input=gtk_entry_new();
            gtk_editable_set_width_chars(GTK_EDITABLE(input),24);
            gtk_editable_set_text(GTK_EDITABLE(input),value.c_str());
            gtk_entry_set_placeholder_text(GTK_ENTRY(input),hint);
            gtk_entry_set_activates_default(GTK_ENTRY(input),TRUE);
            attach(grid,row,caption,input);
            return input;
        }
        using Choice=std::pair<string,string>; // visible label, value
        static void picker(GtkGrid* grid,int row,GtkWidget* input,const char* caption,const vector<Choice>& values){
            auto menu=gtk_menu_button_new();
            gtk_menu_button_set_label(GTK_MENU_BUTTON(menu),caption);
            gtk_widget_set_valign(menu,GTK_ALIGN_CENTER);
            gtk_widget_set_sensitive(menu,!values.empty());
            gtk_accessible_update_property(GTK_ACCESSIBLE(menu),GTK_ACCESSIBLE_PROPERTY_LABEL,caption,-1);
            auto pop=gtk_popover_new();auto choices=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);
            for(auto& [label,value]:values){
                auto b=gtk_button_new_with_label(label.c_str());
                g_object_set_data_full(G_OBJECT(b),"tn-value",g_strdup(value.c_str()),g_free);
                g_signal_connect(b,"clicked",G_CALLBACK(+[](GtkButton* b,gpointer data){
                    gtk_editable_set_text(GTK_EDITABLE(data),static_cast<const char*>(g_object_get_data(G_OBJECT(b),"tn-value")));
                    gtk_popover_popdown(GTK_POPOVER(gtk_widget_get_ancestor(GTK_WIDGET(b),GTK_TYPE_POPOVER)));
                }),input);
                gtk_box_append(GTK_BOX(choices),b);
            }
            auto scroll=gtk_scrolled_window_new();
            gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
            gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll),250);
            gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll),TRUE);
            gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),choices);
            gtk_popover_set_child(GTK_POPOVER(pop),scroll);
            gtk_menu_button_set_popover(GTK_MENU_BUTTON(menu),pop);
            gtk_grid_attach(grid,menu,2,row,1,1);
        }
        static GtkWidget* combo(GtkGrid* grid,int row,const char* caption,const vector<string>& values,size_t selected){
            auto model=gtk_string_list_new(nullptr);
            for(auto& s:values)gtk_string_list_append(model,s.c_str());
            auto input=gtk_drop_down_new(G_LIST_MODEL(model),nullptr);
            gtk_drop_down_set_selected(GTK_DROP_DOWN(input),selected);
            attach(grid,row,caption,input);
            return input;
        }
        BypassRule value()const{
            BypassRule r=original;
            r.enabled=gtk_switch_get_active(GTK_SWITCH(enabled));
            r.name=text(name);r.destination=text(dst);
            r.device=text(device);r.scope=text(scopeInput);
            const vector<string> protocols{"all","tcp","udp","both","icmp"};
            r.protocol=protocols.at(gtk_drop_down_get_selected(GTK_DROP_DOWN(proto)));
            r.ports=r.protocol=="all"||r.protocol=="icmp"?"*":text(ports);
            r.when=gtk_drop_down_get_selected(GTK_DROP_DOWN(when))==0?"core":"exit";
            return r;
        }
        string candidate(){
            auto next=page.rules;
            if(index<0)next.push_back(value());else next.at(index)=value();
            return encodeBypass(next);
        }
        void validate(){
            bool valid=false;
            auto selected=gtk_drop_down_get_selected(GTK_DROP_DOWN(proto));
            gtk_widget_set_sensitive(ports,selected!=0&&selected!=4);
            try{
                auto next=candidate();
                valid=next!=config;
                gtk_widget_set_visible(error,FALSE);
            }catch(const Error& e){
                gtk_label_set_text(GTK_LABEL(error),e.hasMessage()?e.what():tr("请检查输入","Check the rule"));
                gtk_widget_set_visible(error,!text(dst).empty());
            }
            adw_message_dialog_set_response_enabled(dialog,"save",valid);
        }
        void show(){
            auto& c=page.c;
            dialog=ADW_MESSAGE_DIALOG(adw_message_dialog_new(c.window,index<0?tr("添加规则","Add rule"):tr("编辑规则","Edit rule"),nullptr));
            gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog),TRUE);
            gtk_window_set_default_size(GTK_WINDOW(dialog),590,520);
            g_object_set_data_full(G_OBJECT(dialog),"tn-editor",this,+[](gpointer p){delete static_cast<Editor*>(p);});
            auto scroll=gtk_scrolled_window_new();gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
            gtk_widget_set_vexpand(scroll,TRUE);
            gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll),160);
            gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll),420);
            gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll),TRUE);
            auto content=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);
            auto grid=GTK_GRID(gtk_grid_new());
            gtk_grid_set_row_spacing(grid,8);gtk_grid_set_column_spacing(grid,10);
            gtk_widget_set_hexpand(GTK_WIDGET(grid),TRUE);
            gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),GTK_WIDGET(grid));
            gtk_box_append(GTK_BOX(content),scroll);
            enabled=gtk_switch_new();gtk_switch_set_active(GTK_SWITCH(enabled),original.enabled);
            gtk_widget_set_halign(enabled,GTK_ALIGN_START);
            attach(grid,0,tr("启用此规则","Enable rule"),enabled);
            name=field(grid,1,tr("名称（可选）","Name (optional)"),tr("最多 32 个字符","Up to 32 characters"),original.name);
            dst=field(grid,2,tr("目标地址","Destination"),tr("IPv4/IPv6 地址或 CIDR","IPv4/IPv6 address or CIDR"),original.destination);
            device=field(grid,3,tr("出口接口","Interface"),tr("输入接口名或 system","Interface name or system"),original.device);
            vector<Choice> adapters{{"system","system"}},networks;
            for(auto& link:c.model.prefs->links){
                if(std::none_of(adapters.begin(),adapters.end(),[&](const auto& a){return a.second==link.name;}))
                    adapters.emplace_back(link.name,link.name);
                networks.emplace_back(link.network+" · "+link.name,link.network);
            }
            picker(grid,3,device,tr("选择网卡","Choose adapter"),adapters);
            scopeInput=field(grid,4,tr("本机网络（可选）","Local network (optional)"),tr("留空或输入 IPv4/IPv6 CIDR","Empty or IPv4/IPv6 CIDR"),original.scope);
            picker(grid,4,scopeInput,tr("当前网段","Local subnet"),networks);
            vector<string> protocols{"all","tcp","udp","both","icmp"};
            proto=combo(grid,5,tr("协议","Protocol"),{tr("全部","All"),"TCP","UDP","TCP + UDP","ICMP/ICMPv6"},std::find(protocols.begin(),protocols.end(),original.protocol)-protocols.begin());
            ports=field(grid,6,tr("端口","Ports"),tr("* 或 80,443,1000-2000","* or 80,443,1000-2000"),original.ports);
            when=combo(grid,7,tr("生效条件","Activation"),{tr("核心运行时","While core runs"),tr("仅使用出口节点时","Exit node only")},original.when=="exit"?1:0);
            for(auto [key,widget]:std::initializer_list<std::pair<const char*,GtkWidget*>>{{"tn-name",name},{"tn-destination",dst},{"tn-interface",device},{"tn-local-network",scopeInput},{"tn-protocol",proto},{"tn-ports",ports},{"tn-activation",when},{"tn-enabled",enabled}})
                g_object_set_data(G_OBJECT(dialog),key,widget);
            error=gtk_label_new("");gtk_label_set_wrap(GTK_LABEL(error),TRUE);gtk_label_set_xalign(GTK_LABEL(error),0);gtk_widget_add_css_class(error,"error");
            gtk_box_append(GTK_BOX(content),error);
            adw_message_dialog_set_extra_child(dialog,content);
            if(index>=0){
                adw_message_dialog_add_response(dialog,"delete",tr("删除","Delete"));
                adw_message_dialog_set_response_appearance(dialog,"delete",ADW_RESPONSE_DESTRUCTIVE);
            }
            adw_message_dialog_add_responses(dialog,"cancel",tr("取消","Cancel"),"save",tr("保存并应用","Save and apply"),nullptr);
            adw_message_dialog_set_default_response(dialog,"save");
            adw_message_dialog_set_close_response(dialog,"cancel");
            adw_message_dialog_set_response_appearance(dialog,"save",ADW_RESPONSE_SUGGESTED);
            for(auto input:{name,dst,device,scopeInput,ports})g_signal_connect_swapped(input,"changed",G_CALLBACK(+[](Editor* e){e->validate();}),this);
            for(auto row:{proto,when})g_signal_connect_swapped(row,"notify::selected",G_CALLBACK(+[](Editor* e){e->validate();}),this);
            g_signal_connect_swapped(enabled,"notify::active",G_CALLBACK(+[](Editor* e){e->validate();}),this);
            validate();
            g_signal_connect(dialog,"response",G_CALLBACK(+[](AdwMessageDialog*,const char* response,gpointer p){
                auto& e=*static_cast<Editor*>(p);auto& c=e.page.c;c.networkDialog=false;
                if(c.quitting||!strcmp(response,"cancel")){c.scheduleRefresh();return;}
                if(!e.page.available()||e.scope!=e.page.scope||e.config!=e.page.config){c.toast(tr("配置已变化，请重新打开","Configuration changed. Reopen the rule."),true);return;}
                if(!strcmp(response,"delete")){e.page.confirmRemove(e.index);return;}
                if(!strcmp(response,"save")){
                    try{c.changeNetworkPreference(NetworkSetting::BypassRoutes,e.candidate());}
                    catch(const Error& err){c.toast(err.what(),true);}
                    return;
                }
            }),this);
            c.networkDialog=true;gtk_window_present(GTK_WINDOW(dialog));
            gtk_widget_grab_focus(index<0?dst:name);
        }
    };
    void edit(int i){
        if(!available()||c.networkDialog||i>=int(rules.size()))return;
        auto e=new Editor(*this,i);
        if(i>=0)e->original=rules[i];
        e->show();
    }
    void confirmRemove(int i){
        auto dialog=ADW_MESSAGE_DIALOG(adw_message_dialog_new(c.window,tr("删除这条规则？","Delete this rule?"),rules[i].title().c_str()));
        gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog),TRUE);
        adw_message_dialog_add_responses(dialog,"cancel",tr("取消","Cancel"),"delete",tr("删除","Delete"),nullptr);
        adw_message_dialog_set_response_appearance(dialog,"delete",ADW_RESPONSE_DESTRUCTIVE);
        adw_message_dialog_set_close_response(dialog,"cancel");
        auto data=new Editor(*this,i);
        g_object_set_data_full(G_OBJECT(dialog),"tn-delete",data,+[](gpointer p){delete static_cast<Editor*>(p);});
        g_signal_connect(dialog,"response",G_CALLBACK(+[](AdwMessageDialog*,const char* response,gpointer p){
            auto& e=*static_cast<Editor*>(p);auto& page=e.page;page.c.networkDialog=false;
            if(!strcmp(response,"delete")&&page.available()&&e.scope==page.scope&&e.config==page.config){
                auto next=page.rules;next.erase(next.begin()+e.index);
                page.c.changeNetworkPreference(NetworkSetting::BypassRoutes,encodeBypass(next));
            }else page.c.scheduleRefresh();
        }),data);
        c.networkDialog=true;gtk_window_present(GTK_WINDOW(dialog));
    }
};
