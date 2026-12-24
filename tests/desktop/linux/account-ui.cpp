// Run under a disposable GTK display; never exercise a real account action.
#include "../../../desktop/linux/core.hpp"
#include "../../../desktop/common/workspace.hpp"
#include "../../../desktop/linux/tray.hpp"
#include "gtk-fixture.hpp"
#include <adwaita.h>
#include <cassert>
#include <algorithm>
static bool updateButton(GtkWidget* w){
    if(GTK_IS_BUTTON(w)){auto s=gtk_button_get_label(GTK_BUTTON(w));
        if(s&&std::string(s)=="Check updates")return gtk_widget_get_sensitive(w)&&gtk_widget_get_visible(w);}
    for(auto child=gtk_widget_get_first_child(w);child;child=gtk_widget_get_next_sibling(child))
        if(updateButton(child))return true;
    return false;
}
static unsigned switchRows(GtkWidget* w){
    unsigned count=ADW_IS_SWITCH_ROW(w);
    for(auto child=gtk_widget_get_first_child(w);child;child=gtk_widget_get_next_sibling(child))
        count+=switchRows(child);
    return count;
}
// Render the real widget tree (including popover/button/switch styling) rather
// than reading declared CSS colors. Fixture contains only synthetic UI data.
static void checkPalette(tn::Core& c, bool dark, GtkWidget* popup=nullptr){
    auto* w=popup?popup:GTK_WIDGET(c.window);
    auto* sm=adw_style_manager_get_for_display(gtk_widget_get_display(w));
    adw_style_manager_set_color_scheme(sm,dark?ADW_COLOR_SCHEME_FORCE_DARK:ADW_COLOR_SCHEME_FORCE_LIGHT);
    for(int i=0;i<25;++i){while(g_main_context_iteration(nullptr,FALSE)){} g_usleep(10000);}
    auto* paintable=gtk_widget_paintable_new(w);
    int width=gtk_widget_get_width(w),height=gtk_widget_get_height(w);assert(width>0&&height>0);
    auto* snap=gtk_snapshot_new();
    gdk_paintable_snapshot(paintable,snap,width,height);
    auto* node=gtk_snapshot_free_to_node(snap);assert(node);
    auto* renderer=gtk_native_get_renderer(GTK_NATIVE(w));
    graphene_rect_t area=GRAPHENE_RECT_INIT(0,0,float(width),float(height));
    auto* texture=gsk_renderer_render_texture(renderer,node,&area);
    int tw=gdk_texture_get_width(texture),th=gdk_texture_get_height(texture);
    assert(tw==width&&th==height);
    std::vector<guchar> buf(size_t(tw)*th*4);
    gdk_texture_download(texture,buf.data(),size_t(tw)*4);
    graphene_rect_t dot{},logo{};
    if(!popup){
        assert(gtk_widget_compute_bounds(c.heroDot,w,&dot));
        auto brand=GTK_WIDGET(g_object_get_data(G_OBJECT(c.window),"tn-app-logo"));
        assert(GTK_IS_IMAGE(brand)&&gtk_widget_get_mapped(brand));
        assert(std::string(gtk_image_get_icon_name(GTK_IMAGE(brand)))=="tailnova");
        assert(gtk_widget_compute_bounds(brand,w,&logo));
    }
    unsigned coloredDot=0,coloredLogo=0,other=0;int left=tw,top=th,right=0,bottom=0;
    // Window snapshots include a narrow client-side decoration outside the content box.
    constexpr int decoration=8;
    for(int y=0;y<th;++y)for(int x=0;x<tw;++x){
        const auto* p=&buf[(size_t(y)*tw+x)*4];
        if(std::max({p[0],p[1],p[2]})-std::min({p[0],p[1],p[2]})<=4)continue;
        if(!popup&&x>=dot.origin.x-decoration&&x<=dot.origin.x+dot.size.width+decoration&&
           y>=dot.origin.y-decoration&&y<=dot.origin.y+dot.size.height+decoration&&p[1]>p[0]&&p[1]>p[2]){++coloredDot;continue;}
        if(!popup&&x>=logo.origin.x-decoration&&x<=logo.origin.x+logo.size.width+decoration&&
           y>=logo.origin.y-decoration&&y<=logo.origin.y+logo.size.height+decoration){++coloredLogo;continue;}
        ++other;left=std::min(left,x);top=std::min(top,y);right=std::max(right,x);bottom=std::max(bottom,y);
    }
    if(other)g_printerr("Status label %.1f,%.1f + %.1fx%.1f; colored=%u\n",dot.origin.x,dot.origin.y,dot.size.width,dot.size.height,coloredDot);
    if(other)g_printerr("Unexpected color (%s): %u pixels, bounds %d,%d..%d,%d\n",dark?"dark":"light",other,left,top,right,bottom);
    assert(!other&&(popup||(coloredDot&&coloredLogo>16)));
    g_object_unref(texture);gsk_render_node_unref(node);g_object_unref(paintable);
}
static void savePage(GtkWindow* window,const char* page){
    if(!g_getenv("TN_TEST_WORKSPACE_PREVIEW"))return;
    for(int i=0;i<35;++i){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);}
    auto w=GTK_WIDGET(window);auto paint=gtk_widget_paintable_new(w);auto snap=gtk_snapshot_new();
    gdk_paintable_snapshot(paint,snap,gtk_widget_get_width(w),gtk_widget_get_height(w));
    auto node=gtk_snapshot_free_to_node(snap);assert(node);
    auto tx=gsk_renderer_render_texture(gtk_native_get_renderer(GTK_NATIVE(w)),node,nullptr);
    auto name=std::string(g_getenv("TN_TEST_WORKSPACE_PREVIEW"))+"/Linux-"+page+".png";
    assert(gdk_texture_save_to_png(tx,name.c_str()));g_object_unref(tx);gsk_render_node_unref(node);g_object_unref(paint);
}
// Ask the actual StatusNotifierItem just as a desktop tray host would.
static void checkTrayIcon(){
    auto* bus=g_bus_get_sync(G_BUS_TYPE_SESSION,nullptr,nullptr);assert(bus);
    tn::Tray tray(g_dbus_connection_get_unique_name(bus));tray.start();
    GVariant* reply=nullptr;
    g_dbus_connection_call(bus,g_dbus_connection_get_unique_name(bus),"/StatusNotifierItem",
        "org.freedesktop.DBus.Properties","Get",g_variant_new("(ss)","org.kde.StatusNotifierItem","IconName"),
        G_VARIANT_TYPE("(v)"),G_DBUS_CALL_FLAGS_NONE,3000,nullptr,
        +[](GObject* src,GAsyncResult* r,gpointer data){
            auto* value=g_dbus_connection_call_finish(G_DBUS_CONNECTION(src),r,nullptr);assert(value);
            *static_cast<GVariant**>(data)=value;
        },&reply);
    assert(tn::gtkFixture::wait([&]{return reply!=nullptr;},5000));
    GVariant* icon=nullptr;g_variant_get(reply,"(v)",&icon);
    assert(std::string(g_variant_get_string(icon,nullptr))=="tailnova");
    g_variant_unref(icon);g_variant_unref(reply);tray.stop();g_object_unref(bus);
}
// Exercise the live GTK allocation, not just the declared minimum size.
static void resizeWindow(tn::Core& c){
    auto* win=GTK_WIDGET(c.window);
    auto* scroll=gtk_widget_get_ancestor(c.accountRow,GTK_TYPE_SCROLLED_WINDOW);
    assert(scroll);
    for(auto size:{std::pair{320,245},std::pair{900,600},std::pair{480,450},std::pair{300,450},std::pair{560,620}}){
        gtk_window_set_default_size(c.window,size.first,size.second);
        bool small=size.first<tn::ui::compactBelow;
        for(int i=0;i<150;++i){
            while(g_main_context_iteration(nullptr,FALSE)){}
            if((gtk_widget_get_width(win)<tn::ui::compactBelow)==small && c.compactLayout==small &&
               abs(gtk_widget_get_height(win)-size.second)<55)break;
            g_usleep(8000);
        }
        assert(c.compactLayout==small);
        // Compare with the actual top-level viewport, not its oversized child.
        for(int i=0;i<50 && gtk_widget_get_width(c.toastOverlay)>gtk_widget_get_width(win)+2;++i){
            while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);
        }
        if(gtk_widget_get_width(c.toastOverlay)>gtk_widget_get_width(win)+2)
            fprintf(stderr,"clip %dx%d: toplevel=%d, overlay=%d, compact=%d\n",size.first,size.second,
              gtk_widget_get_width(win),gtk_widget_get_width(c.toastOverlay),int(c.compactLayout));
        assert(gtk_widget_get_width(c.toastOverlay)<=gtk_widget_get_width(win)+2);
        auto compactTabs=GTK_WIDGET(g_object_get_data(G_OBJECT(win),"tn-narrow-tabs"));
        auto wideTabs=GTK_WIDGET(g_object_get_data(G_OBJECT(win),"tn-wide-tabs"));
        bool narrowNav=gtk_widget_get_width(win)<tn::ui::navCompactBelow;
        auto barsReady=[&]{return gtk_widget_get_mapped(narrowNav?compactTabs:wideTabs)&&!gtk_widget_get_mapped(narrowNav?wideTabs:compactTabs);};
        // Adwaita can finish mapping the toolbar during a later animation frame.
        for(int i=0;i<100&&!barsReady();++i){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);}
        if(!barsReady())fprintf(stderr,"tabs %dx%d actual=%dx%d compact=%d narrow=%d/%d wide=%d/%d win=%d\n",size.first,size.second,
                gtk_widget_get_width(win),gtk_widget_get_height(win),int(c.compactLayout),gtk_widget_get_visible(compactTabs),gtk_widget_get_mapped(compactTabs),
                gtk_widget_get_visible(wideTabs),gtk_widget_get_mapped(wideTabs),gtk_widget_get_mapped(win));
        assert(barsReady());
        graphene_rect_t refresh{};assert(gtk_widget_get_mapped(c.refreshButton)&&gtk_widget_compute_bounds(c.refreshButton,win,&refresh));
        assert(refresh.origin.x>=0&&refresh.origin.x+refresh.size.width<=gtk_widget_get_width(win)+1);
        assert(gtk_widget_get_visible(c.refreshLabel)==!narrowNav);
        assert((gtk_menu_button_get_icon_name(GTK_MENU_BUTTON(c.deviceButton))!=nullptr)==small);
        assert((gtk_button_get_icon_name(GTK_BUTTON(c.accountButton))!=nullptr)==small);
        for(auto icon:c.rowIcons)assert(gtk_widget_get_visible(icon)==!small);
        for(auto* action:{c.accountButton,c.coreUpdateButton}){
            graphene_rect_t r{};assert(gtk_widget_compute_bounds(action,scroll,&r));
            assert(r.size.width>12 && r.origin.x>=0 && r.origin.x+r.size.width<=gtk_widget_get_width(scroll)+1);
        }
        auto* adj=gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll));
        if(size.second==245){
            double bottom=gtk_adjustment_get_upper(adj)-gtk_adjustment_get_page_size(adj);assert(bottom>0);
            gtk_adjustment_set_value(adj,bottom);assert(gtk_adjustment_get_value(adj)>=bottom-1);
            gtk_adjustment_set_value(adj,0);
        }
    }
}
int main(int argc,char** argv){
    if(!tn::gtkFixture::isolated()||!g_getenv("TN_TEST_DRIVE_HELPER"))return 2;
    adw_init();checkTrayIcon();
    auto* app=gtk_application_new("org.aisyle.TailNova.AccountFixture",G_APPLICATION_NON_UNIQUE);
    assert(g_application_register(G_APPLICATION(app),nullptr,nullptr));
    if(argc==2 && std::string(argv[1])=="--preview-zh"){
        assert(g_getenv("TN_TEST_DRIVE_HELPER")&&g_getenv("TN_TEST_WORKSPACE_PREVIEW"));
        tn::chinese=true;g_setenv("LC_ALL","zh_CN.UTF-8",TRUE);
        tn::Core preview(app);tn::buildWindow(preview,g_getenv("TN_TEST_DRIVE_HELPER"));
        gtk_window_present(preview.window);auto stack=GTK_STACK(g_object_get_data(G_OBJECT(preview.window),"tn-workspace-stack"));
        gtk_stack_set_visible_child_name(stack,"shares");
        if(g_getenv("TN_TEST_UNAVAILABLE")){
            auto page=gtk_stack_get_visible_child(stack);
            auto findLabel=[&](auto&& self,GtkWidget* w,const char* label)->GtkWidget*{
                if(GTK_IS_LABEL(w)&&!strcmp(gtk_label_get_text(GTK_LABEL(w)),label))return w;
                for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto f=self(self,c,label))return f;
                return nullptr;
            };
            for(int n=0;n<100&&!findLabel(findLabel,page,tn::ui::share::permissionsUnknown.get());++n){
                while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);
                assert(!findLabel(findLabel,page,tn::ui::share::policyUrl));
            }
            assert(findLabel(findLabel,page,tn::ui::share::permissionsUnknown.get()));
            gtk_stack_set_visible_child_name(stack,"settings");gtk_stack_set_visible_child_name(stack,"shares");
            for(int n=0;n<45;++n){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);
                assert(findLabel(findLabel,page,tn::ui::share::permissionsUnknown.get())&&!findLabel(findLabel,page,tn::ui::share::policyUrl));}
            preview.shutdown();assert(!preview.window);g_object_unref(app);return 0;
        }
        if(g_getenv("TN_TEST_SETUP_ONLY")){
            gtk_window_set_default_size(preview.window,820,650);
            for(int n=0;n<45;++n){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);}
            savePage(preview.window,"setup-only-zh");
            auto page=gtk_stack_get_visible_child(stack);int json=0,explanation=0,actions=0;
            auto inspect=[&](auto&& self,GtkWidget* w)->void{
                if(!gtk_widget_get_visible(w))return;
                if(GTK_IS_BUTTON(w))++actions;
                if(GTK_IS_LABEL(w)){auto label=GTK_LABEL(w);auto t=gtk_label_get_text(label);
                    if(g_str_has_prefix(t,"{\n")&&gtk_label_get_selectable(label)){
                        assert(strstr(t,"\"rw\"")&&strstr(t,"\"shares\": [\"*\"]")&&!strstr(t,"example.com"));
                        gtk_label_select_region(label,0,12);int lo,hi;assert(gtk_label_get_selection_bounds(label,&lo,&hi)&&lo==0&&hi==12);
                        gtk_label_select_region(label,0,0);++json;}
                    if(!strcmp(t,"https://console.tailscale.com/admin/acls/file")){
                        assert(strstr(gtk_label_get_label(label),"<a href="));++explanation;}}
                for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))self(self,c);};
            inspect(inspect,page);assert(json==1&&explanation==1&&actions==0);
            preview.shutdown();assert(!preview.window);g_object_unref(app);return 0;
        }
        savePage(preview.window,"sharing-zh");
        auto findOpen=[&](auto&& self,GtkWidget* w)->GtkWidget*{
            if(GTK_IS_LABEL(w)&&gtk_label_get_selectable(GTK_LABEL(w))&&g_str_has_prefix(gtk_label_get_text(GTK_LABEL(w)),"{\n"))return w;
            for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto f=self(self,c))return f;
            return nullptr;
        };
        auto page=gtk_stack_get_visible_child(stack);assert(!findOpen(findOpen,page));auto scroll=gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(page));
        if(g_getenv("TN_TEST_REFLOW")){
            auto settle=[](){for(int i=0;i<32;++i){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(7000);}};
            for(auto key:{"settings","shares"}){
                gtk_stack_set_visible_child_name(stack,key);
                for(auto dims:{std::pair{300,520},std::pair{900,350},std::pair{1100,740},std::pair{320,570}}){
                    gtk_window_set_default_size(preview.window,dims.first,dims.second);settle();
                    auto viewport=gtk_stack_get_visible_child(stack);
                    auto adj=gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(viewport));gtk_adjustment_set_value(adj,0);
                    assert(gtk_widget_get_width(preview.toastOverlay)<=gtk_widget_get_width(GTK_WIDGET(preview.window))+2);
                    if(dims.first==320||dims.first==1100)savePage(preview.window,(std::string(key)+"-"+std::to_string(dims.first)).c_str());
                }
            }
        }
        gtk_window_set_default_size(preview.window,820,650);gtk_stack_set_visible_child_name(stack,"shares");
        auto remote=[&](auto&& self,GtkWidget* w)->GtkWidget*{
            if(GTK_IS_BUTTON(w)){auto name=gtk_button_get_label(GTK_BUTTON(w));if(name && !strcmp(name,"共享给我的"))return w;}
            for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto b=self(self,c))return b;return nullptr;};
        auto tab=remote(remote,page);assert(tab);g_signal_emit_by_name(tab,"clicked");gtk_adjustment_set_value(scroll,0);
        savePage(preview.window,"compact-webdav-zh");
        preview.shutdown();assert(!preview.window);g_object_unref(app);return 0;
    }
    tn::Core core(app);tn::buildWindow(core,g_getenv("TN_TEST_DRIVE_HELPER"));assert(updateButton(GTK_WIDGET(core.window)));
    { // Real progress UI with synthetic transfer bytes, no Tailnet access.
        tn::ProgressWindow progress(app);tn::Payload item;item.paths={"安装包.apk","照片.zip"};
        auto task=progress.add(item);task->preparing();task->target("Pixel 9 Pro");
        task->file(1,"安装包.apk",128*1024*1024);
        auto now=tn::SendProgress::Clock::now();
        task->bytes(1,40*1024*1024,128*1024*1024,false,now-std::chrono::seconds(1));
        task->bytes(1,48*1024*1024,128*1024*1024,false,now);
        progress.show();GtkWindow* window=nullptr;
        auto getWindow=[&]{
            for(auto w=gtk_application_get_windows(app);w;w=w->next){
                auto candidate=GTK_WINDOW(w->data);const char* caption=gtk_window_get_title(candidate);
                if(caption&&std::string(caption)=="Send progress")return candidate;
            }
            return static_cast<GtkWindow*>(nullptr);
        };
        window=getWindow();assert(window&&gtk_widget_get_visible(GTK_WIDGET(window))&&!gtk_window_get_decorated(window));
        assert(task->snapshot().speed==8*1024*1024);
        auto findBar=[&](auto&& self,GtkWidget* w)->GtkProgressBar*{
            if(GTK_IS_PROGRESS_BAR(w))return GTK_PROGRESS_BAR(w);
            for(auto child=gtk_widget_get_first_child(w);child;child=gtk_widget_get_next_sibling(child))
                if(auto bar=self(self,child))return bar;
            return nullptr;
        };
        assert(findBar(findBar,GTK_WIDGET(window))&&gtk_progress_bar_get_fraction(findBar(findBar,GTK_WIDGET(window)))==0.375);
        savePage(window,"send-progress");
        gtk_window_close(window);assert(!gtk_widget_get_visible(GTK_WIDGET(window))&&task->snapshot().phase==tn::SendPhase::Sending);
        progress.show();assert(gtk_widget_get_visible(GTK_WIDGET(window)));
        auto findCancel=[&](auto&& self,GtkWidget* w)->GtkWidget*{
            if(GTK_IS_BUTTON(w)&&g_strcmp0(gtk_button_get_label(GTK_BUTTON(w)),"Cancel")==0)return w;
            for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))
                if(auto button=self(self,c))return button;
            return nullptr;
        };
        auto cancel=findCancel(findCancel,GTK_WIDGET(window));assert(cancel&&gtk_widget_get_visible(cancel));
        g_signal_emit_by_name(cancel,"clicked");assert(task->snapshot().phase==tn::SendPhase::Cancelling);
        task->fail({});assert(task->snapshot().phase==tn::SendPhase::Cancelled);
    }
    auto* settings=core.pageBodies.front();
    std::vector<std::string> titles,groups;
    for(auto* child=gtk_widget_get_first_child(settings);child;child=gtk_widget_get_next_sibling(child)){
        if(GTK_IS_LABEL(child)&&gtk_widget_has_css_class(child,"tn-group-title"))groups.emplace_back(gtk_label_get_text(GTK_LABEL(child)));
        if(!GTK_IS_LIST_BOX(child))continue;
        assert(gtk_widget_has_css_class(child,"tn-section-card"));
        for(auto* row=gtk_widget_get_first_child(child);row;row=gtk_widget_get_next_sibling(row)){
            if(!ADW_IS_PREFERENCES_ROW(row))continue;
            titles.emplace_back(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(row)));
            if(titles.back()=="TailNova version"){
                assert(updateButton(row));assert(std::string(adw_action_row_get_subtitle(ADW_ACTION_ROW(row)))==tn::ui::appVersion());
            }
            if(titles.back()=="Tailscale core")assert(row==core.coreVersionRow && !gtk_widget_get_sensitive(core.coreUpdateButton));
        }
    }
    assert((groups==std::vector<std::string>{"Account & connection","Clipboard & files","Application & updates"}));
    assert((titles==std::vector<std::string>{"Account","Connection backend","Default sending device","Receive folder","Set shortcut","Start at boot","TailNova version","Tailscale core"}));
    assert(core.rowIcons.size()==titles.size()+tn::ui::networkCount);
    for(auto icon:core.rowIcons)assert(GTK_IS_IMAGE(icon)&&strcmp(gtk_image_get_icon_name(GTK_IMAGE(icon)),"tailnova"));
    assert(GTK_IS_MENU_BUTTON(core.deviceButton) && std::string(gtk_menu_button_get_label(GTK_MENU_BUTTON(core.deviceButton)))=="Select");
    assert(GTK_IS_LIST_BOX(gtk_widget_get_last_child(settings))); // no bottom send card or button
    assert(core.refreshButton&&GTK_IS_BUTTON(core.refreshButton));
    auto net=tn::parseStatus(R"({"BackendState":"NeedsLogin","Version":"1.106.6-test-build"})");
    core.model=tn::ui::Devices::from(net);core.applyNetworkUi();
    assert(std::string(adw_action_row_get_subtitle(ADW_ACTION_ROW(core.coreVersionRow)))=="1.106.6");
    assert(gtk_widget_get_sensitive(core.coreUpdateButton));
    // Startup is the only settings switch. Keep the clipboard hotkey editor.
    assert(core.heroDots.size()==3 && core.heroSubtitles.size()==3 && core.pageBodies.size()==3);
    assert(core.backendRow && core.backendButton && core.backendCancel);
    g_signal_emit_by_name(core.backendButton,"clicked");assert(core.confirmBackend==tn::Backend::Official && !core.switchPending);
    g_signal_emit_by_name(core.backendCancel,"clicked");assert(core.confirmBackend==tn::Backend::Unavailable);
    { // No old account, device, network setting or switch action may escape the pending state.
        auto saved=core.model;
        core.beginBackendSwitch(tn::Backend::Official);
        assert(core.switchPending&&core.model.busy()&&!core.model.signedIn&&core.model.devices.empty()&&core.model.ipv4.empty()&&!core.model.prefs);
        assert(!core.networkAvailable()&&!gtk_widget_get_sensitive(core.backendButton)&&!gtk_widget_get_sensitive(core.accountButton)&&!gtk_widget_get_sensitive(core.deviceButton)&&!gtk_widget_get_sensitive(core.coreUpdateButton));
        core.refresh();assert(!core.refreshing&&!gtk_widget_get_sensitive(core.refreshButton));
        core.refreshAll();assert(!core.refreshing);
        // Keep fixture entirely offline: don't invoke the real switching helper.
        core.switchPending=false;core.switchTarget=tn::Backend::Unavailable;core.model=std::move(saved);core.applyNetworkUi();
    }
    assert(ADW_IS_SWITCH_ROW(core.autostartRow) && switchRows(settings)==1);
    assert(switchRows(GTK_WIDGET(core.window))==6);
    assert(core.networkRows[int(tn::ui::Control::ExitNode)-tn::ui::networkFirst]!=nullptr);
    for(auto spec:tn::ui::networkRows)assert(core.networkRows[int(spec.control)-tn::ui::networkFirst]);
    {
        auto saved=core.model;
        tn::Network n;n.online=true;n.hasAccount=true;n.identity="42:fixture";n.backend="Running";
        n.pc="100.64.0.1";n.ipv6="fd7a:115c:a1e0::1";
        n.exitNodes.push_back({"exit","100.64.0.2","","Fixture exit",true});
        n.prefs=tn::NetworkPrefs{};n.prefs->acceptDNS=true;n.prefs->advertiseExit=true;
        core.model=tn::ui::Devices::from(std::move(n));core.applyNetworkUi();
        auto row=[&](tn::ui::Control k){return core.networkRows[int(k)-tn::ui::networkFirst];};
        assert(adw_switch_row_get_active(ADW_SWITCH_ROW(row(tn::ui::Control::AcceptDNS))));
        assert(adw_switch_row_get_active(ADW_SWITCH_ROW(row(tn::ui::Control::AdvertiseExit))));
        assert(!adw_switch_row_get_active(ADW_SWITCH_ROW(row(tn::ui::Control::ShieldsUp))));
        assert(g_menu_model_get_n_items(gtk_menu_button_get_menu_model(GTK_MENU_BUTTON(core.exitButton)))==2);
        for(auto control:{tn::ui::Control::IPv4,tn::ui::Control::IPv6,tn::ui::Control::AdminConsole,tn::ui::Control::DNSConsole})
            assert(gtk_widget_get_sensitive(core.networkActions[int(control)-tn::ui::networkFirst]));
        auto bypass=core.networkActions[int(tn::ui::Control::BypassRoutes)-tn::ui::networkFirst];
        assert(!gtk_widget_get_sensitive(bypass)); // older core: field absent
        core.model.prefs->bypassRoutes="192.0.2.1/32";core.applyNetworkUi();
        assert(gtk_widget_get_sensitive(bypass)); // preconfigure without an exit; no claim of activation
        assert(core.model.bypassLabel().find(tn::ui::noExit.get())!=std::string::npos||core.model.bypassLabel().find("No exit")!=std::string::npos||core.model.bypassLabel().find("no exit")!=std::string::npos);
        core.model.prefs->exitID="exit";core.applyNetworkUi();
        assert(gtk_widget_get_sensitive(bypass));
        assert(std::string(adw_action_row_get_subtitle(ADW_ACTION_ROW(row(tn::ui::Control::BypassRoutes))))==core.model.bypassLabel());
        core.model.official=true;core.applyNetworkUi();assert(!gtk_widget_get_sensitive(bypass));
        core.model.official=false;core.model.prefs->bypassRoutes="";core.applyNetworkUi();
        assert(gtk_widget_get_sensitive(bypass)); // empty list is supported and clearable
        core.model=std::move(saved);core.applyNetworkUi();
    }
    assert(ADW_IS_ACTION_ROW(core.shortcutRow) && gtk_widget_get_visible(core.shortcutRow));
    // Verify selecting a synthetic destination by its stable key, and that
    // tray/hotkey sending can still open a chooser without a main send button.
    core.model.state=tn::ui::State::Connected;core.model.subtitle="Connected · 100.64.0.1";core.model.devices={{"42:one","Fixture device"}};
    core.applyNetworkUi();
    assert(gtk_widget_activate_action(core.deviceButton,"device.choose","s","42:one"));
    assert(core.settings.defaultPeer=="42:one" && core.model.selected==1);
    assert(gtk_widget_activate_action(core.deviceButton,"device.choose","s",""));
    assert(core.settings.defaultPeer.empty() && core.model.selected==0);
    gtk_window_present(core.window);
    while(g_main_context_iteration(nullptr,FALSE)){}
    auto stack=GTK_STACK(g_object_get_data(G_OBJECT(core.window),"tn-workspace-stack"));assert(stack);
    // Exercise the actual editor without dispatching any privileged network set.
    {
        auto saved=core.model;
        tn::Network fixture;fixture.online=true;fixture.hasAccount=true;fixture.identity="42:fixture";fixture.backend="Running";
        fixture.prefs=tn::NetworkPrefs{};fixture.prefs->bypassRoutes="192.0.2.1/32";
        core.model=tn::ui::Devices::from(std::move(fixture));core.applyNetworkUi();
        auto edit=core.networkActions[int(tn::ui::Control::BypassRoutes)-tn::ui::networkFirst];
        assert(gtk_widget_get_sensitive(edit));g_signal_emit_by_name(edit,"clicked");assert(core.networkDialog);
        auto windows=gtk_window_get_toplevels();AdwMessageDialog* dialog=nullptr;
        for(guint i=0;i<g_list_model_get_n_items(windows);++i){
            auto* w=GTK_WINDOW(g_list_model_get_item(windows,i));
            if(ADW_IS_MESSAGE_DIALOG(w)&&gtk_window_get_transient_for(w)==core.window)dialog=ADW_MESSAGE_DIALOG(w);
            else g_object_unref(w);
            if(dialog)break;
        }
        assert(dialog);auto entry=adw_message_dialog_get_extra_child(dialog);assert(GTK_IS_ENTRY(entry));
        assert(!strcmp(gtk_editable_get_text(GTK_EDITABLE(entry)),"192.0.2.1/32"));
        gtk_editable_set_text(GTK_EDITABLE(entry),"192.0.2.1:443");
        adw_message_dialog_response(dialog,"save");
        assert(!core.networkDialog&&!core.networkPending&&*core.model.prefs->bypassRoutes=="192.0.2.1/32");
        g_object_unref(dialog);tn::gtkFixture::drain();
        core.model=std::move(saved);core.applyNetworkUi();
    }

    auto visibleTab=gtk_widget_get_ancestor(gtk_stack_get_visible_child(stack),GTK_TYPE_WINDOW);assert(visibleTab==GTK_WIDGET(core.window));
    auto switcher=[&](auto&& self,GtkWidget* w)->GtkWidget*{
        if(GTK_IS_STACK_SWITCHER(w))return w;
        for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto child=self(self,c))return child;
        return nullptr;};
    auto nav=switcher(switcher,GTK_WIDGET(core.window));assert(nav && gtk_widget_get_mapped(nav));
    auto windowCount=g_list_model_get_n_items(gtk_window_get_toplevels());
    assert(!gtk_stack_get_child_by_name(stack,"transfer") && !strcmp(gtk_stack_get_visible_child_name(stack),"settings"));
    assert(gtk_widget_is_ancestor(core.deviceButton,gtk_stack_get_visible_child(stack)) && gtk_widget_is_ancestor(core.receiveDirRow,gtk_stack_get_visible_child(stack)));
    // The toolbar is outside the pages. Verify actual button dispatch and the
    // busy/disabled state while the asynchronous read-only refresh runs.
    auto globalRefresh=[&]{
        auto saved=core.model;auto peer=core.settings.defaultPeer;
        auto settle=[&]{for(int i=0;i<1500&&core.refreshing;++i){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);}assert(!core.refreshing);};
        settle();
        assert(gtk_widget_get_mapped(core.refreshButton)&&gtk_widget_get_sensitive(core.refreshButton));
        g_signal_emit_by_name(core.refreshButton,"clicked");
        assert(core.refreshing&&!gtk_widget_get_sensitive(core.refreshButton)&&core.model.busy());
        settle();assert(core.settings.defaultPeer==peer&&gtk_widget_get_sensitive(core.refreshButton));
        core.model=std::move(saved);core.applyNetworkUi();
    };
    globalRefresh();
    gtk_stack_set_visible_child_name(stack,"shares");
    auto frame=[&](auto&& self,GtkWidget* w,const char* needle)->GtkWidget*{
        if(GTK_IS_LABEL(w)&&!strcmp(gtk_label_get_text(GTK_LABEL(w)),needle))return w;
        for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto found=self(self,c,needle))return found;
        return nullptr;
    };
    if(g_getenv("TN_TEST_DRIVE_HELPER")){
        auto sharingPage=gtk_stack_get_visible_child(stack);
        assert(frame(frame,sharingPage,tn::ui::share::checking.get())&&!frame(frame,sharingPage,tn::ui::share::policyUrl));
        auto lookup=[&](const char* label){GtkWidget* hit=nullptr;for(int j=0;j<625&&!hit;++j){
            while(g_main_context_iteration(nullptr,FALSE)){}hit=frame(frame,gtk_stack_get_visible_child(stack),label);g_usleep(8000);}if(!hit)fprintf(stderr,"missing GTK action: %s\n",label);assert(hit);return hit;};
        lookup("My shares");
        GtkLabel* code=nullptr;unsigned editors=0;
        auto verify=[&](auto&& self,GtkWidget* w)->void{
            if(GTK_IS_LABEL(w)&&gtk_label_get_selectable(GTK_LABEL(w))){
                const char* value=gtk_label_get_text(GTK_LABEL(w));
                if(g_str_has_prefix(value,"{\n")){code=GTK_LABEL(w);++editors;}
            }
            for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))self(self,c);
        };
        auto page=gtk_stack_get_visible_child(stack);verify(verify,page);
        assert(editors==0 && !code && !frame(frame,page,"First-time setup") &&
               !frame(frame,page,"https://console.tailscale.com/admin/acls/file"));
        assert(g_list_model_get_n_items(gtk_window_get_toplevels())==windowCount);
        auto actionable=[&](const char* label,GType type){GtkWidget* result=nullptr;for(int j=0;j<625;++j){
            while(g_main_context_iteration(nullptr,FALSE)){}
            auto hit=frame(frame,gtk_stack_get_visible_child(stack),label);
            result=hit?gtk_widget_get_ancestor(hit,type):nullptr;
            if(result&&gtk_widget_is_sensitive(result))return result;
            g_usleep(8000);
        }fprintf(stderr,"GTK action not ready: %s\n",label);assert(false);return result;};
        auto click=[&](const char* label){g_signal_emit_by_name(actionable(label,GTK_TYPE_BUTTON),"clicked");};
        lookup("My shares");auto stable=lookup("fixture");g_object_ref(stable);
        for(int pass=0;pass<3;++pass){
            gtk_stack_set_visible_child_name(stack,"settings");gtk_stack_set_visible_child_name(stack,"shares");
            for(int n=0;n<45;++n){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);
                assert(frame(frame,sharingPage,"fixture")==stable&&!frame(frame,sharingPage,tn::ui::share::policyUrl));}
        }
        globalRefresh();for(int n=0;n<45;++n){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);
            assert(frame(frame,sharingPage,"fixture")==stable&&!frame(frame,sharingPage,tn::ui::share::policyUrl));}
        g_object_unref(stable);auto addButton=gtk_widget_get_ancestor(lookup("Add folder"),GTK_TYPE_BUTTON);
        assert(addButton && gtk_widget_get_width(addButton)>0 && gtk_widget_get_width(addButton)<180 && gtk_widget_get_height(addButton)<48);
        auto contents=gtk_stack_get_visible_child(stack);
        gtk_window_set_default_size(core.window,320,430);
        for(int i=0;i<55;++i){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(6000);}
        for(auto title:{"My shares","Shared with me","Add folder"}){
            auto w=gtk_widget_get_ancestor(lookup(title),GTK_TYPE_BUTTON);graphene_rect_t r{};
            assert(gtk_widget_compute_bounds(w,contents,&r)&&r.origin.x>=0&&r.origin.x+r.size.width<=gtk_widget_get_width(contents)+1);
        }
        gtk_window_set_default_size(core.window,600,640);
        for(int i=0;i<55;++i){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(6000);}
        auto entry=gtk_widget_get_ancestor(lookup("fixture"),GTK_TYPE_LIST_BOX_ROW);
        auto more=[&](auto&& self,GtkWidget* w)->GtkMenuButton*{
            if(GTK_IS_MENU_BUTTON(w))return GTK_MENU_BUTTON(w);
            for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto m=self(self,c))return m;
            return nullptr;};
        auto menu=more(more,entry);assert(menu);
        for(int j=0;j<625&&!gtk_widget_is_sensitive(GTK_WIDGET(menu));++j){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);}
        assert(gtk_widget_is_sensitive(GTK_WIDGET(menu)));gtk_menu_button_popup(menu);
        click("Rename");lookup("Share name: lowercase letters, digits, spaces, underscores or parentheses");
        auto edit=[&](auto&& self,GtkWidget* w)->GtkWidget*{
            if(GTK_IS_ENTRY(w))return w;
            for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto field=self(self,c))return field;
            return nullptr;};
        auto originalEntry=edit(edit,sharingPage);assert(originalEntry);
        gtk_editable_set_text(GTK_EDITABLE(originalEntry),"unsaved fixture rename");
        globalRefresh();lookup("Share name: lowercase letters, digits, spaces, underscores or parentheses"); // unsaved form survives
        gtk_stack_set_visible_child_name(stack,"settings");
        for(int i=0;i<40;++i){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);}
        gtk_stack_set_visible_child_name(stack,"shares");
        lookup("Share name: lowercase letters, digits, spaces, underscores or parentheses");
        assert(edit(edit,sharingPage)==originalEntry&&!strcmp(gtk_editable_get_text(GTK_EDITABLE(originalEntry)),"unsaved fixture rename"));
        click("Cancel and go back");lookup("fixture");savePage(core.window,"shares");
        click("Shared with me");lookup("http://100.100.100.100:8080/");
        click(tn::ui::share::copyWebdav.get());
        std::string copied;bool copiedDone=false;
        std::pair<std::string*,bool*> copyResult{&copied,&copiedDone};
        gdk_clipboard_read_text_async(gtk_widget_get_clipboard(sharingPage),nullptr,+[](GObject* source,GAsyncResult* result,gpointer data){
            auto* value=static_cast<std::pair<std::string*,bool*>*>(data);
            GError* err=nullptr;auto* text=gdk_clipboard_read_text_finish(GDK_CLIPBOARD(source),result,&err);
            assert(!err&&text);*value->first=text;*value->second=true;g_free(text);
        },&copyResult);
        assert(tn::gtkFixture::wait([&]{return copiedDone;})&&copied=="http://100.100.100.100:8080/");
        assert(!frame(frame,sharingPage,"Browse shares")&&!frame(frame,sharingPage,"Mount options"));
        click("My shares");lookup("fixture");
    }
    assert(g_list_model_get_n_items(gtk_window_get_toplevels())==windowCount);
    gtk_stack_set_visible_child_name(stack,"settings");
    savePage(core.window,"settings");
    if(g_getenv("TN_TEST_WORKSPACE_PREVIEW")){
        auto saved=core.model;core.refreshing=true;gtk_stack_set_visible_child_name(stack,"network");
        tn::Network n;n.online=true;n.hasAccount=true;n.identity="42:fixture";n.backend="Running";n.pc="100.64.0.1";n.ipv6="fd7a:115c:a1e0::1";
        n.peers.push_back({"42:one","100.64.0.2","Fixture device"});n.prefs=tn::NetworkPrefs{};
        core.refreshing=false;core.model=tn::ui::Devices::from(std::move(n));core.applyNetworkUi();savePage(core.window,"network");
        core.refreshing=true;gtk_stack_set_visible_child_name(stack,"settings");core.refreshing=false;core.model=std::move(saved);core.applyNetworkUi();
    }
    resizeWindow(core);
    if(argc==2 && std::string(argv[1])=="--resize-only"){
        core.shutdown();assert(!core.window);g_object_unref(app);
        puts("PASS GTK resize fixture");return 0;
    }
    gtk_stack_set_visible_child_name(stack,"settings");
    for(bool dark:{false,true}){
        core.updatingUi=true;adw_switch_row_set_active(ADW_SWITCH_ROW(core.autostartRow),dark);core.updatingUi=false;
        gtk_widget_grab_focus(core.deviceButton);checkPalette(core,dark);
        gtk_menu_button_popup(GTK_MENU_BUTTON(core.deviceButton));
        auto* menu=gtk_menu_button_get_popover(GTK_MENU_BUTTON(core.deviceButton));
        assert(menu&&gtk_widget_get_visible(GTK_WIDGET(menu)));
        checkPalette(core,dark,GTK_WIDGET(menu));gtk_menu_button_popdown(GTK_MENU_BUTTON(core.deviceButton));
    }
    assert(core.picker.open({},{}));core.picker.devicesUpdated(core.model);
    assert(core.picker.window()==core.window && !strcmp(gtk_stack_get_visible_child_name(stack),"send-target"));
    auto oldPane=GTK_WIDGET(g_object_ref(gtk_stack_get_visible_child(stack)));
    auto oldCancel=frame(frame,oldPane,"Cancel send");assert(oldCancel);
    auto oldCancelButton=gtk_widget_get_ancestor(oldCancel,GTK_TYPE_BUTTON);assert(oldCancelButton);
    gtk_stack_set_visible_child_name(stack,"settings");
    assert(!core.picker.window()&&g_list_model_get_n_items(gtk_window_get_toplevels())==windowCount);
    // Closing the picker from notify::visible-child retires the session now,
    // but must not remove the page until GTK completes its selection update.
    assert(gtk_widget_get_parent(oldPane)==GTK_WIDGET(stack));
    assert(core.picker.open({},{})); // immediate reopen before the idle runs
    assert(core.picker.window()==core.window&&gtk_widget_get_parent(oldPane)==nullptr);
    assert(gtk_stack_get_child_by_name(stack,"send-target")!=oldPane);
    g_signal_emit_by_name(oldCancelButton,"clicked"); // stale control is inert
    assert(core.picker.window()==core.window);
    g_object_unref(oldPane);
    gtk_stack_set_visible_child_name(stack,"settings");
    assert(!core.picker.window());
    assert(tn::gtkFixture::wait([&]{return !gtk_stack_get_child_by_name(stack,"send-target");}));
    // Asking for a recipient must not map Settings, create duplicate windows,
    // or change the default. Cancelling cannot send the clipboard or files.
    gtk_widget_set_visible(GTK_WIDGET(core.window),FALSE);
    assert(core.picker.open({}, {}));
    core.picker.devicesUpdated(core.model);
    auto* chooser=core.picker.window();
    assert(chooser && chooser!=core.window && gtk_widget_get_visible(GTK_WIDGET(chooser)));
    assert(gtk_window_get_resizable(chooser));
    assert(!gtk_widget_get_visible(GTK_WIDGET(core.window)));
    assert(!gtk_window_get_transient_for(chooser));
    assert(!core.picker.open({}, {}) && core.picker.window()==chooser);
    gtk_window_close(chooser);
    assert(!core.picker.window() && !gtk_widget_get_visible(GTK_WIDGET(core.window)));
    assert(core.settings.defaultPeer.empty());
    gtk_window_present(core.window);
    gtk_stack_set_visible_child_name(stack,"settings");
    core.model.serviceReady=true;core.model.official=true;core.applyNetworkUi();
    assert(!gtk_widget_get_sensitive(core.accountButton) && !gtk_widget_get_sensitive(core.coreUpdateButton));
    core.model.official=false;core.model.state=tn::ui::State::Offline;core.model.signedIn=false;
    core.applyNetworkUi();
    assert(gtk_widget_get_sensitive(core.accountButton));
    assert(std::string(gtk_button_get_label(GTK_BUTTON(core.accountButton)))=="Sign in");
    core.model.signedIn=true;core.model.accountEmail="me@example.test";core.applyNetworkUi();
    assert(std::string(adw_action_row_get_subtitle(ADW_ACTION_ROW(core.accountRow)))=="me@example.test");
    assert(std::string(gtk_button_get_label(GTK_BUTTON(core.accountButton)))=="Sign out");
    g_signal_emit_by_name(core.accountButton,"clicked");
    assert(!strcmp(gtk_stack_get_visible_child_name(stack),"signout"));
    assert(g_list_model_get_n_items(gtk_window_get_toplevels())==windowCount);
    auto cancel=frame(frame,gtk_stack_get_visible_child(stack),"Cancel");assert(cancel);
    g_signal_emit_by_name(gtk_widget_get_ancestor(cancel,GTK_TYPE_BUTTON),"clicked");
    assert(!core.accountPending&&!strcmp(gtk_stack_get_visible_child_name(stack),"settings"));
    // Closing settings really releases the workspace. The next recipient
    // picker must work without a settings window, and reopening must not use
    // stale widget pointers or duplicate menus/CSS providers.
    assert(core.picker.open({},{}));
    gtk_stack_set_visible_child_name(stack,"settings");
    assert(!core.picker.window()&&gtk_stack_get_child_by_name(stack,"send-target"));
    GWeakRef vanished;g_weak_ref_init(&vanished,G_OBJECT(core.window));
    gtk_window_close(core.window); // destroy while retired-pane idle is pending
    assert(!core.window&&!core.toastOverlay&&!core.deviceButton&&core.pageBodies.empty());
    GObject* old=nullptr;
    for(int i=0;i<60;++i){
        while(g_main_context_iteration(nullptr,FALSE)){}
        old=static_cast<GObject*>(g_weak_ref_get(&vanished));
        if(!old)break;
        g_object_unref(old);g_usleep(8000);
    }
    assert(!old);g_weak_ref_clear(&vanished);
    assert(core.picker.open({},{}));core.picker.devicesUpdated(core.model);
    assert(core.picker.window()&&!core.window&&!gtk_window_get_transient_for(core.picker.window()));
    core.picker.close();
    tn::buildWindow(core,g_getenv("TN_TEST_DRIVE_HELPER"));
    assert(core.window&&core.deviceButton&&core.pageBodies.size()==3);
    core.applySettingsUi();core.applyNetworkUi();gtk_window_present(core.window);
    auto lastStack=GTK_STACK(g_object_get_data(G_OBJECT(core.window),"tn-workspace-stack"));
    assert(core.picker.open({},{}));gtk_stack_set_visible_child_name(lastStack,"settings");
    assert(!core.picker.window()&&gtk_stack_get_child_by_name(lastStack,"send-target"));
    core.shutdown();assert(!core.window);tn::gtkFixture::drain();g_object_unref(app);
}
