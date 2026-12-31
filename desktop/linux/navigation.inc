// SPDX-License-Identifier: BSD-3-Clause
GtkStack* buildNavigation(Core& core,GtkWidget* window,GtkWidget* shell,GtkWidget* toolbar,GtkWidget* header){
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
    gtk_box_append(GTK_BOX(refreshContent),makeIcon(ui::Icon::Refresh));
    core.refreshLabel=gtk_label_new(ui::refreshShort.get());gtk_box_append(GTK_BOX(refreshContent),core.refreshLabel);
    gtk_button_set_child(GTK_BUTTON(core.refreshButton),refreshContent);
    g_signal_connect_swapped(core.refreshButton,"clicked",G_CALLBACK(+[](Core* c){c->refreshAll();}),&core);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header),core.refreshButton);
    core.homeProgress=gtk_button_new();
    gtk_widget_add_css_class(core.homeProgress,"tn-global-refresh");
    auto progress=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    gtk_box_append(GTK_BOX(progress),makeIcon(ui::Icon::Progress));
    core.progressLabel=gtk_label_new(ui::progressLabel.get());
    gtk_box_append(GTK_BOX(progress),core.progressLabel);
    gtk_button_set_child(GTK_BUTTON(core.homeProgress),progress);
    gtk_accessible_update_property(GTK_ACCESSIBLE(core.homeProgress),GTK_ACCESSIBLE_PROPERTY_LABEL,ui::progressLabel.get(),-1);
    g_signal_connect_swapped(core.homeProgress,"clicked",G_CALLBACK(+[](Core* c){c->progress.toggle();}),&core);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header),core.homeProgress);
    g_object_set_data(G_OBJECT(window),"tn-global-refresh",core.refreshButton);
    core.sidebarToggle=gtk_button_new();
    gtk_button_set_child(GTK_BUTTON(core.sidebarToggle),makeIcon(ui::Icon::Sidebar));
    gtk_widget_add_css_class(core.sidebarToggle,"tn-global-refresh");
    gtk_accessible_update_property(GTK_ACCESSIBLE(core.sidebarToggle),GTK_ACCESSIBLE_PROPERTY_LABEL,ui::sidebarToggle.get(),-1);
    g_signal_connect_swapped(core.sidebarToggle,"clicked",G_CALLBACK(+[](Core* c){
        c->sidebarCollapsed=!c->sidebarCollapsed;
        setNavigationCompact(*c,false,true);
    }),&core);
    adw_header_bar_pack_start(ADW_HEADER_BAR(header),core.sidebarToggle);
    core.pageTitle=gtk_label_new(ui::sections[0].get());gtk_widget_add_css_class(core.pageTitle,"tn-page-title");
    gtk_label_set_ellipsize(GTK_LABEL(core.pageTitle),PANGO_ELLIPSIZE_END);
    gtk_widget_set_margin_start(core.pageTitle,8);adw_header_bar_pack_start(ADW_HEADER_BAR(header),core.pageTitle);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(toolbar),header);
    gtk_widget_set_hexpand(toolbar,TRUE);
    gtk_box_append(GTK_BOX(shell),toolbar);
    auto* stack=GTK_STACK(gtk_stack_new());gtk_stack_set_hhomogeneous(stack,FALSE);gtk_stack_set_vhomogeneous(stack,FALSE);
    for(int i=0;i<ui::pageCount;++i){
        auto nav=core.navButtons[i]=gtk_button_new();gtk_widget_add_css_class(nav,"tn-nav-button");
        auto row=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);gtk_widget_set_halign(row,GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(row),makeIcon(ui::navigationIcons[i]));
        auto label=core.navLabels[i]=textLabel(ui::sections[i].get());gtk_widget_set_hexpand(label,TRUE);gtk_box_append(GTK_BOX(row),label);
        gtk_widget_set_size_request(nav,-1,42);gtk_button_set_child(GTK_BUTTON(nav),row);
        gtk_accessible_update_property(GTK_ACCESSIBLE(nav),GTK_ACCESSIBLE_PROPERTY_LABEL,ui::sections[i].get(),-1);
        g_object_set_data(G_OBJECT(nav),"tn-page",GINT_TO_POINTER(i));
        g_signal_connect(nav,"clicked",G_CALLBACK(+[](GtkButton* button,gpointer target){
            auto stack=GTK_STACK(target);int i=GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button),"tn-page"));
            gtk_stack_set_visible_child_name(stack,ui::pageKeys[i]);
        }),stack);
        gtk_box_append(GTK_BOX(side),nav);
    }
    gtk_widget_add_css_class(core.navButtons[0],"tn-nav-selected");
    gtk_accessible_update_state(GTK_ACCESSIBLE(core.navButtons[0]),GTK_ACCESSIBLE_STATE_PRESSED,GTK_ACCESSIBLE_TRISTATE_TRUE,-1);
    auto spacer=gtk_box_new(GTK_ORIENTATION_VERTICAL,0);gtk_widget_set_vexpand(spacer,TRUE);gtk_box_append(GTK_BOX(side),spacer);
    core.navVersion=textLabel(ui::appVersion(),"tn-nav-version");gtk_widget_set_margin_start(core.navVersion,8);
    gtk_box_append(GTK_BOX(side),core.navVersion);
    g_object_set_data(G_OBJECT(window),"tn-sidebar",side);
    g_signal_connect(stack,"notify::visible-child",G_CALLBACK(+[](GObject* stack,GParamSpec*,gpointer p){
        auto c=static_cast<Core*>(p);if(!c->window||c->updatingUi)return;
        const char* visible=gtk_stack_get_visible_child_name(GTK_STACK(stack));
        updateToolbarLabels(*c,GTK_STACK(stack));
        bool bypass=visible&&!strcmp(visible,"bypass");
        const char* section=bypass?"network":visible;
        for(int i=0;i<ui::pageCount;++i)if(section&&!strcmp(section,ui::pageKeys[i])){
            gtk_label_set_text(GTK_LABEL(c->pageTitle),bypass?tr("绕行规则","Bypass rules"):ui::sections[i].get());
            for(int j=0;j<ui::pageCount;++j){
                if(gtk_widget_has_css_class(c->navButtons[j],"tn-nav-selected")==(i==j))continue;
                gtk_accessible_update_state(GTK_ACCESSIBLE(c->navButtons[j]),GTK_ACCESSIBLE_STATE_PRESSED,i==j?GTK_ACCESSIBLE_TRISTATE_TRUE:GTK_ACCESSIBLE_TRISTATE_FALSE,-1);
                if(i==j)gtk_widget_add_css_class(c->navButtons[j],"tn-nav-selected");
                else gtk_widget_remove_css_class(c->navButtons[j],"tn-nav-selected");
            }
            break;
        }
        if(visible&&!strcmp(visible,"send-target"))gtk_label_set_text(GTK_LABEL(c->pageTitle),tr("发送到","Send to"));
        if(visible&&!strcmp(visible,"signout"))gtk_label_set_text(GTK_LABEL(c->pageTitle),tr("退出登录","Sign out"));
        c->networkPage=visible&&(!strcmp(visible,"network")||bypass);
        if(c->networkPage&&!bypass)c->refresh(true);
    }),&core);
    return stack;
}
