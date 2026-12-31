// SPDX-License-Identifier: BSD-3-Clause
void buildWindow(Core& core,const char* driveHelper) {
    if(core.window)return;
    installStyle();
    GtkWidget* window = adw_application_window_new(core.app);
    core.window = GTK_WINDOW(window);
    gtk_widget_add_css_class(window,"tn-window");
    gtk_window_set_title(core.window, title);
    gtk_window_set_icon_name(core.window,"tailnova");
    gtk_window_set_default_size(core.window,ui::defaultWidth,ui::defaultHeight);
    gtk_widget_set_size_request(window,ui::minWidth,ui::minHeight);
    g_signal_connect(window, "close-request", G_CALLBACK(onCloseRequest), &core);
    g_signal_connect(window,"notify::is-active",G_CALLBACK(+[](GObject* w,GParamSpec*,gpointer data){
        static_cast<Core*>(data)->windowActivity();
        if(auto drive=static_cast<DrivePane*>(g_object_get_data(w,"tn-sharing-pane"))){
            if(gtk_window_is_active(GTK_WINDOW(w)))drive->refresh();
            else drive->cancelRetry();
        }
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
    auto* stack=buildNavigation(core,window,shell,toolbar,header);
    GtkWidget *page=nullptr;
    auto mounted=[&](GtkWidget* content,const char* id,int index){
        auto scroll=gtk_scrolled_window_new();gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
        gtk_widget_set_hexpand(content,TRUE);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),content);
        gtk_stack_add_titled(stack,scroll,id,ui::sections[index].get());
    };
    core.pageBodies.clear();core.heroDots.clear();core.heroSubtitles.clear();core.heroWarnings.clear();core.rowIcons.clear();
    auto group=[&](ui::Page which){
        auto box=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);gtk_widget_add_css_class(box,"tn-page");
        gtk_widget_set_margin_start(box,ui::inset);gtk_widget_set_margin_end(box,ui::inset);
        gtk_widget_set_margin_top(box,ui::sectionTop);gtk_widget_set_margin_bottom(box,ui::inset);
        GtkView view{core,box};
        core.pageBodies.push_back(box);
        if(which==ui::Page::Settings)page=box;
        if(which==ui::Page::Home){makeHome(core,box);return box;}
        if(which==ui::Page::Shares){auto shares=DrivePane::create(core,driveHelper);gtk_box_append(GTK_BOX(box),shares);
            auto ref=static_cast<std::shared_ptr<DrivePane>*>(g_object_get_data(G_OBJECT(shares),"tn-drive"));
            g_object_set_data(G_OBJECT(window),"tn-sharing-pane",ref->get());return box;}
        ui::section(view,ui::groups(which));
        return box;
    };
    for(auto which:{ui::Page::Home,ui::Page::Network,ui::Page::Shares,ui::Page::Settings}){
        const int i=static_cast<int>(which);mounted(group(which),ui::pageKeys[i],i);
    }
    g_object_set_data(G_OBJECT(window),"tn-workspace-stack",stack);
    g_object_set_data(G_OBJECT(window),"tn-account-core",&core);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(toolbar),GTK_WIDGET(stack));
    adw_toast_overlay_set_child(ADW_TOAST_OVERLAY(overlay), shell);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(window), overlay);
    g_object_set_data(G_OBJECT(page),"tn-core",&core);
    auto narrow=[&](int maximum){
        auto* compact=adw_breakpoint_new(adw_breakpoint_condition_new_length(ADW_BREAKPOINT_CONDITION_MAX_WIDTH,
            maximum,ADW_LENGTH_UNIT_PX));
        if(maximum<ui::compactBelow-1){
            g_object_set_data(G_OBJECT(compact),"tn-tiny",GINT_TO_POINTER(1));
            adw_breakpoint_add_setters(compact,G_OBJECT(core.pageTitle),"visible",FALSE,nullptr);
        }
        g_signal_connect_object(compact,"apply",G_CALLBACK(+[](AdwBreakpoint* point,gpointer p){
            auto* w=GTK_WIDGET(p);auto& c=*static_cast<Core*>(g_object_get_data(G_OBJECT(w),"tn-core"));
            setCompact(c,true,g_object_get_data(G_OBJECT(point),"tn-tiny")!=nullptr);setNavigationCompact(c,true);
        }),G_OBJECT(page),G_CONNECT_DEFAULT);
        g_signal_connect_object(compact,"unapply",G_CALLBACK(+[](AdwBreakpoint*,gpointer p){
            auto* w=GTK_WIDGET(p);auto& c=*static_cast<Core*>(g_object_get_data(G_OBJECT(w),"tn-core"));
            setCompact(c,false);setNavigationCompact(c,false);
        }),G_OBJECT(page),G_CONNECT_DEFAULT);
        adw_application_window_add_breakpoint(ADW_APPLICATION_WINDOW(window),compact);
    };
    narrow(ui::compactBelow-1);
    narrow(ui::rowIconMinWidth-1);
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
    setCompact(core,false);setNavigationCompact(core,false);

    core.applyNetworkUi();
    core.applySettingsUi();
}
