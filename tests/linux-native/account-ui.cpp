// Run under a disposable GTK display; never exercise a real account action.
#include "../../desktop/linux/core.hpp"
#include "../../desktop/linux/tray.hpp"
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
    graphene_rect_t dot{};if(!popup)assert(gtk_widget_compute_bounds(c.heroDot,w,&dot));
    unsigned coloredDot=0,other=0;int left=tw,top=th,right=0,bottom=0;
    // Window snapshots include a narrow client-side decoration outside the content box.
    constexpr int decoration=8;
    for(int y=0;y<th;++y)for(int x=0;x<tw;++x){
        const auto* p=&buf[(size_t(y)*tw+x)*4];
        if(std::max({p[0],p[1],p[2]})-std::min({p[0],p[1],p[2]})<=4)continue;
        if(!popup&&x>=dot.origin.x-decoration&&x<=dot.origin.x+dot.size.width+decoration&&
           y>=dot.origin.y-decoration&&y<=dot.origin.y+dot.size.height+decoration&&p[1]>p[0]&&p[1]>p[2]){++coloredDot;continue;}
        ++other;left=std::min(left,x);top=std::min(top,y);right=std::max(right,x);bottom=std::max(bottom,y);
    }
    if(other)g_printerr("Status label %.1f,%.1f + %.1fx%.1f; colored=%u\n",dot.origin.x,dot.origin.y,dot.size.width,dot.size.height,coloredDot);
    if(other)g_printerr("Unexpected color (%s): %u pixels, bounds %d,%d..%d,%d\n",dark?"dark":"light",other,left,top,right,bottom);
    assert(!other&&(popup||coloredDot));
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
    while(!reply)g_main_context_iteration(nullptr,TRUE);
    GVariant* icon=nullptr;g_variant_get(reply,"(v)",&icon);
    assert(std::string(g_variant_get_string(icon,nullptr))=="tailnova");
    g_variant_unref(icon);g_variant_unref(reply);tray.stop();g_object_unref(bus);
}
// Exercise the live GTK allocation, not just the declared minimum size.
static void resizeWindow(tn::Core& c){
    auto* win=GTK_WIDGET(c.window);
    auto* scroll=gtk_widget_get_ancestor(c.accountRow,GTK_TYPE_SCROLLED_WINDOW);
    assert(scroll);
    for(auto size:{std::pair{320,245},std::pair{900,600},std::pair{300,450},std::pair{560,620}}){
        gtk_window_set_default_size(c.window,size.first,size.second);
        bool small=size.first<tn::ui::compactBelow;
        for(int i=0;i<150;++i){
            while(g_main_context_iteration(nullptr,FALSE)){}
            if((gtk_widget_get_width(win)<tn::ui::compactBelow)==small && c.compactLayout==small &&
               abs(gtk_widget_get_height(win)-size.second)<55)break;
            g_usleep(8000);
        }
        assert(c.compactLayout==small);
        assert((gtk_menu_button_get_icon_name(GTK_MENU_BUTTON(c.deviceButton))!=nullptr)==small);
        assert((gtk_button_get_icon_name(GTK_BUTTON(c.accountButton))!=nullptr)==small);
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
    adw_init();checkTrayIcon();
    auto* app=gtk_application_new("org.aisyle.TailNova.AccountFixture",G_APPLICATION_NON_UNIQUE);
    assert(g_application_register(G_APPLICATION(app),nullptr,nullptr));
    if(argc==2 && std::string(argv[1])=="--preview-zh"){
        assert(g_getenv("TN_TEST_DRIVE_HELPER")&&g_getenv("TN_TEST_WORKSPACE_PREVIEW"));
        tn::chinese=true;g_setenv("LC_ALL","zh_CN.UTF-8",TRUE);
        tn::Core preview(app);tn::buildWindow(preview,g_getenv("TN_TEST_DRIVE_HELPER"));
        gtk_window_present(preview.window);auto stack=GTK_STACK(g_object_get_data(G_OBJECT(preview.window),"tn-workspace-stack"));
        gtk_stack_set_visible_child_name(stack,"shares");savePage(preview.window,"sharing-zh");
        preview.shutdown();gtk_window_destroy(preview.window);g_object_unref(app);return 0;
    }
    tn::Core core(app);tn::buildWindow(core,g_getenv("TN_TEST_DRIVE_HELPER")?g_getenv("TN_TEST_DRIVE_HELPER"):"/usr/lib/tailnova/taildrive.py");assert(updateButton(GTK_WIDGET(core.window)));
    auto* settings=gtk_widget_get_parent(core.accountRow);
    std::vector<std::string> titles;
    for(auto* row=gtk_widget_get_first_child(settings);row;row=gtk_widget_get_next_sibling(row)){
        if(!ADW_IS_PREFERENCES_ROW(row))continue;
        titles.emplace_back(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(row)));
        if(titles.back()=="TailNova version"){
            assert(updateButton(row));
            assert(std::string(adw_action_row_get_subtitle(ADW_ACTION_ROW(row)))==tn::ui::appVersion());
        }
        if(titles.back()=="Tailscale core")assert(row==core.coreVersionRow && !gtk_widget_get_sensitive(core.coreUpdateButton));
    }
    assert((titles==std::vector<std::string>{"Account","Connection backend","Start at boot","TailNova version","Tailscale core","Set shortcut"}));
    assert(GTK_IS_MENU_BUTTON(core.deviceButton) && std::string(gtk_menu_button_get_label(GTK_MENU_BUTTON(core.deviceButton)))=="Select");
    assert(gtk_widget_get_next_sibling(settings)==nullptr); // no bottom send card or button
    auto net=tn::parseStatus(R"({"BackendState":"NeedsLogin","Version":"1.106.6-test-build"})");
    core.model=tn::ui::Devices::from(net);core.applyNetworkUi();
    assert(std::string(adw_action_row_get_subtitle(ADW_ACTION_ROW(core.coreVersionRow)))=="1.106.6");
    assert(gtk_widget_get_sensitive(core.coreUpdateButton));
    // Startup is the only settings switch. Keep the clipboard hotkey editor.
    assert(core.heroDots.size()==3 && core.heroSubtitles.size()==3 && core.pageBodies.size()==3);
    assert(core.backendRow && core.backendButton && core.backendCancel);
    g_signal_emit_by_name(core.backendButton,"clicked");assert(core.confirmBackend==tn::Backend::Official && !core.switchPending);
    g_signal_emit_by_name(core.backendCancel,"clicked");assert(core.confirmBackend==tn::Backend::Unavailable);
    assert(ADW_IS_SWITCH_ROW(core.autostartRow) && switchRows(GTK_WIDGET(core.window))==1);
    assert(ADW_IS_ACTION_ROW(core.shortcutRow) && gtk_widget_get_visible(core.shortcutRow));
    // Verify selecting a synthetic destination by its stable key, and that
    // tray/hotkey sending can still open a chooser without a main send button.
    core.model.state=tn::ui::State::Connected;core.model.devices={{"42:one","Fixture device"}};
    core.applyNetworkUi();
    assert(gtk_widget_activate_action(core.deviceButton,"device.choose","s","42:one"));
    assert(core.settings.defaultPeer=="42:one" && core.model.selected==1);
    assert(gtk_widget_activate_action(core.deviceButton,"device.choose","s",""));
    assert(core.settings.defaultPeer.empty() && core.model.selected==0);
    gtk_window_present(core.window);
    while(g_main_context_iteration(nullptr,FALSE)){}
    auto stack=GTK_STACK(g_object_get_data(G_OBJECT(core.window),"tn-workspace-stack"));assert(stack);
    auto visibleTab=gtk_widget_get_ancestor(gtk_stack_get_visible_child(stack),GTK_TYPE_WINDOW);assert(visibleTab==GTK_WIDGET(core.window));
    auto switcher=[&](auto&& self,GtkWidget* w)->GtkWidget*{
        if(GTK_IS_STACK_SWITCHER(w))return w;
        for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto child=self(self,c))return child;
        return nullptr;};
    auto nav=switcher(switcher,GTK_WIDGET(core.window));assert(nav && gtk_widget_get_mapped(nav));
    auto windowCount=g_list_model_get_n_items(gtk_window_get_toplevels());
    savePage(core.window,"transfer");
    gtk_stack_set_visible_child_name(stack,"shares");
    auto frame=[&](auto&& self,GtkWidget* w,const char* needle)->GtkWidget*{
        if(GTK_IS_LABEL(w)&&!strcmp(gtk_label_get_text(GTK_LABEL(w)),needle))return w;
        for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto found=self(self,c,needle))return found;
        return nullptr;
    };
    if(g_getenv("TN_TEST_DRIVE_HELPER")){
        auto lookup=[&](const char* label){GtkWidget* hit=nullptr;for(int j=0;j<250&&!hit;++j){
            while(g_main_context_iteration(nullptr,FALSE)){}hit=frame(frame,gtk_stack_get_visible_child(stack),label);g_usleep(8000);}assert(hit);return hit;};
        for(const char* text:{"Copy new field","Copy entry only","Copy rule"}){
            auto widget=gtk_widget_get_ancestor(lookup(text),GTK_TYPE_BUTTON);
            assert(widget && gtk_widget_get_visible(widget));
            auto value=static_cast<const char*>(g_object_get_data(G_OBJECT(widget),"tn-snippet"));
            assert(value && strstr(value,"you@example.com") && value[strlen(value)-1]==',');
            if(!strcmp(text,"Copy rule"))assert(strstr(value,"your_share") && strstr(value,"autogroup:self"));
        }
        assert(g_list_model_get_n_items(gtk_window_get_toplevels())==windowCount);
        auto click=[&](const char* label){auto b=gtk_widget_get_ancestor(lookup(label),GTK_TYPE_BUTTON);assert(b);g_signal_emit_by_name(b,"clicked");};
        lookup("My shares");lookup("fixture");lookup("Choose folder…");
        auto contents=gtk_stack_get_visible_child(stack);
        gtk_window_set_default_size(core.window,320,430);
        for(int i=0;i<55;++i){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(6000);}
        for(auto title:{"My shares","Shared with me","Choose folder…","Admin console"}){
            auto w=gtk_widget_get_ancestor(lookup(title),GTK_TYPE_BUTTON);graphene_rect_t r{};
            assert(gtk_widget_compute_bounds(w,contents,&r)&&r.origin.x>=0&&r.origin.x+r.size.width<=gtk_widget_get_width(contents)+1);
        }
        gtk_window_set_default_size(core.window,600,640);
        auto entry=gtk_widget_get_ancestor(lookup("fixture"),GTK_TYPE_LIST_BOX_ROW);
        gtk_list_box_select_row(GTK_LIST_BOX(gtk_widget_get_parent(entry)),GTK_LIST_BOX_ROW(entry));
        click("Rename");lookup("Share name: lowercase letters, digits, spaces, underscores or parentheses");
        click("Cancel and go back");lookup("fixture");savePage(core.window,"shares");
        click("Shared with me");lookup("Browse shares");click("Mount options");
        lookup("Mount at an empty directory");click("Cancel and go back");
        lookup("Browse shares");click("My shares");lookup("fixture");
    }
    assert(g_list_model_get_n_items(gtk_window_get_toplevels())==windowCount);
    gtk_stack_set_visible_child_name(stack,"settings");
    savePage(core.window,"settings");
    resizeWindow(core);
    if(argc==2 && std::string(argv[1])=="--resize-only"){
        core.shutdown();gtk_window_destroy(core.window);g_object_unref(app);
        puts("PASS GTK resize fixture");return 0;
    }
    gtk_stack_set_visible_child_name(stack,"transfer");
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
    gtk_stack_set_visible_child_name(stack,"settings");
    assert(!core.picker.window()&&g_list_model_get_n_items(gtk_window_get_toplevels())==windowCount);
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
    core.shutdown();gtk_window_destroy(core.window);g_object_unref(app);
}
