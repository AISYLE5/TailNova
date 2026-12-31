// SPDX-License-Identifier: BSD-3-Clause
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
    gtk_accessible_update_property(GTK_ACCESSIBLE(w),GTK_ACCESSIBLE_PROPERTY_LABEL,name.c_str(),-1);
}
void accountAction(Core& c){
    if(!c.accountButton)return;
    auto label=c.model.signedIn?tr("退出登录","Sign out"):tr("登录账号","Sign in");
    presentAction(c.accountButton,label,c.model.signedIn?"system-log-out-symbolic":"system-users-symbolic",
                  tr("账号","Account"),c.compactLayout);
    if(c.model.signedIn)gtk_widget_add_css_class(c.accountButton,"tn-danger");
    else gtk_widget_remove_css_class(c.accountButton,"tn-danger");
    if(!c.model.signedIn)gtk_widget_add_css_class(c.accountButton,"tn-primary");
    else gtk_widget_remove_css_class(c.accountButton,"tn-primary");
}
void sidebarWidth(Core& c,int width){
    auto* scroll=GTK_SCROLLED_WINDOW(c.sidebarScroll);
    const int previous=gtk_scrolled_window_get_min_content_width(scroll);
    if(previous==width)return;
    const bool small=width<ui::navWide;
    gtk_widget_set_size_request(c.sidebar,width-2,-1);
    if(width<previous)gtk_scrolled_window_set_min_content_width(scroll,width);
    gtk_scrolled_window_set_max_content_width(scroll,width);
    if(width>previous)gtk_scrolled_window_set_min_content_width(scroll,width);
    if(c.navVersion)gtk_widget_set_visible(c.navVersion,!small);
    if(c.brandLabel)gtk_widget_set_visible(c.brandLabel,!small);
    for(int i=0;i<ui::pageCount;++i)if(c.navLabels[i]){gtk_widget_set_visible(c.navLabels[i],!small);gtk_widget_set_halign(gtk_button_get_child(GTK_BUTTON(c.navButtons[i])),small?GTK_ALIGN_CENTER:GTK_ALIGN_FILL);}
}
void stopSidebarMotion(Core& c){
    if(c.sidebarTick)gtk_widget_remove_tick_callback(c.sidebar,c.sidebarTick);
    c.sidebarTick=0;
}
void updateToolbarLabels(Core& c,GtkStack* stack){
    const bool show=gtk_widget_get_visible(c.sidebarToggle)&&
                    g_strcmp0(gtk_stack_get_visible_child_name(stack),"home")!=0;
    gtk_widget_set_visible(c.progressLabel,show);
    gtk_widget_set_visible(c.refreshLabel,show);
}
void setNavigationCompact(Core& c,bool automatic,bool animate=false){
    if(!c.window||!c.sidebar)return;
    stopSidebarMotion(c);
    const bool small=automatic||c.sidebarCollapsed;
    if(automatic&&gtk_widget_has_focus(c.sidebarToggle)){
        for(auto nav:c.navButtons)if(gtk_widget_has_css_class(nav,"tn-nav-selected")){
            gtk_widget_grab_focus(nav);break;
        }
    }
    gtk_widget_set_visible(c.sidebarToggle,!automatic);
    gtk_accessible_update_state(GTK_ACCESSIBLE(c.sidebarToggle),GTK_ACCESSIBLE_STATE_EXPANDED,!small,-1);
    if(auto* stack=g_object_get_data(G_OBJECT(c.window),"tn-workspace-stack"))
        updateToolbarLabels(c,GTK_STACK(stack));
    int target=small?ui::navNarrow:ui::navWide;
    if(!animate||!gtk_widget_get_mapped(c.sidebar)||!adw_get_enable_animations(c.sidebar)||
       adw_style_manager_get_high_contrast(adw_style_manager_get_default())){
        sidebarWidth(c,target);return;
    }
    c.sidebarFrom=gtk_scrolled_window_get_min_content_width(GTK_SCROLLED_WINDOW(c.sidebarScroll));
    if(c.sidebarFrom==target)return;
    c.sidebarStart=gdk_frame_clock_get_frame_time(gtk_widget_get_frame_clock(c.sidebar));
    c.sidebarTick=gtk_widget_add_tick_callback(c.sidebar,+[](GtkWidget*,GdkFrameClock* clock,gpointer data)->gboolean{
        auto& c=*static_cast<Core*>(data);
        const double t=std::clamp((gdk_frame_clock_get_frame_time(clock)-c.sidebarStart)/180000.,0.,1.);
        const int end=c.sidebarCollapsed?ui::navNarrow:ui::navWide;
        sidebarWidth(c,c.sidebarFrom+int(std::round((end-c.sidebarFrom)*adw_easing_ease(ADW_EASE_OUT_CUBIC,t))));
        if(t<1)return G_SOURCE_CONTINUE;
        c.sidebarTick=0;return G_SOURCE_REMOVE;
    },&c,nullptr);
}
void setCompact(Core& c,bool small,bool tiny=false){
    c.compactLayout=small;
    if(small)gtk_widget_add_css_class(c.pageTitle,"compact");else gtk_widget_remove_css_class(c.pageTitle,"compact");
    for(auto pane:c.pageBodies){gtk_widget_set_margin_start(pane,small?ui::compactInset:ui::inset);gtk_widget_set_margin_end(pane,small?ui::compactInset:ui::inset);}
    for(auto icon:c.rowIcons)gtk_widget_set_visible(icon,!tiny);
    if(c.commandActions)gtk_orientable_set_orientation(GTK_ORIENTABLE(c.commandActions),small?GTK_ORIENTATION_VERTICAL:GTK_ORIENTATION_HORIZONTAL);
    if(auto drive=static_cast<DrivePane*>(g_object_get_data(G_OBJECT(c.window),"tn-sharing-pane")))drive->setCompact(small,tiny);
    for(const auto& a:c.adaptiveActions)presentAction(a.widget,a.label,a.icon,a.context,small);
    accountAction(c);
}
