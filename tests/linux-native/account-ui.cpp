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
int main(){
    adw_init();checkTrayIcon();
    auto* app=gtk_application_new("org.aisyle.TailNova.AccountFixture",G_APPLICATION_NON_UNIQUE);
    assert(g_application_register(G_APPLICATION(app),nullptr,nullptr));
    tn::Core core(app);tn::buildWindow(core);assert(updateButton(GTK_WIDGET(core.window)));
    auto* settings=gtk_widget_get_parent(core.accountRow);
    std::vector<std::string> titles;
    for(auto* row=gtk_widget_get_first_child(settings);row;row=gtk_widget_get_next_sibling(row)){
        if(!ADW_IS_PREFERENCES_ROW(row))continue;
        titles.emplace_back(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(row)));
        if(titles.back()=="TailNova version"){
            assert(updateButton(row));
            assert(std::string(adw_action_row_get_subtitle(ADW_ACTION_ROW(row)))==tn::ui::appVersion());
        }
        if(titles.back()=="Tailscale core")assert(row==core.coreVersionRow && updateButton(row));
    }
    assert((titles==std::vector<std::string>{"Account","Default sending device","Receive folder","Start at boot","TailNova version","Tailscale core","Set shortcut"}));
    assert(GTK_IS_MENU_BUTTON(core.deviceButton) && std::string(gtk_menu_button_get_label(GTK_MENU_BUTTON(core.deviceButton)))=="Select");
    assert(gtk_widget_get_next_sibling(settings)==nullptr); // no bottom send card or button
    auto net=tn::parseStatus(R"({"BackendState":"NeedsLogin","Version":"1.106.6-test-build"})");
    core.model=tn::ui::Devices::from(net);core.applyNetworkUi();
    assert(std::string(adw_action_row_get_subtitle(ADW_ACTION_ROW(core.coreVersionRow)))=="1.106.6");
    // Startup is the only settings switch. Keep the clipboard hotkey editor.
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
    for(bool dark:{false,true}){
        core.updatingUi=true;adw_switch_row_set_active(ADW_SWITCH_ROW(core.autostartRow),dark);core.updatingUi=false;
        gtk_widget_grab_focus(core.accountButton);checkPalette(core,dark);
        gtk_menu_button_popup(GTK_MENU_BUTTON(core.deviceButton));
        auto* menu=gtk_menu_button_get_popover(GTK_MENU_BUTTON(core.deviceButton));
        assert(menu&&gtk_widget_get_visible(GTK_WIDGET(menu)));
        checkPalette(core,dark,GTK_WIDGET(menu));gtk_menu_button_popdown(GTK_MENU_BUTTON(core.deviceButton));
    }
    // Asking for a recipient must not map Settings, create duplicate windows,
    // or change the default. Cancelling cannot send the clipboard or files.
    gtk_widget_set_visible(GTK_WIDGET(core.window),FALSE);
    assert(core.picker.open({}, {}));
    core.picker.devicesUpdated(core.model);
    auto* chooser=core.picker.window();
    assert(chooser && chooser!=core.window && gtk_widget_get_visible(GTK_WIDGET(chooser)));
    assert(!gtk_widget_get_visible(GTK_WIDGET(core.window)));
    assert(!gtk_window_get_transient_for(chooser));
    assert(!core.picker.open({}, {}) && core.picker.window()==chooser);
    gtk_window_close(chooser);
    assert(!core.picker.window() && !gtk_widget_get_visible(GTK_WIDGET(core.window)));
    assert(core.settings.defaultPeer.empty());
    gtk_window_present(core.window);
    core.model.serviceReady=true;core.model.state=tn::ui::State::Offline;core.model.signedIn=false;
    core.applyNetworkUi();
    assert(gtk_widget_get_sensitive(core.accountButton));
    assert(std::string(gtk_button_get_label(GTK_BUTTON(core.accountButton)))=="Sign in");
    core.model.signedIn=true;core.model.accountEmail="me@example.test";core.applyNetworkUi();
    assert(std::string(adw_action_row_get_subtitle(ADW_ACTION_ROW(core.accountRow)))=="me@example.test");
    assert(std::string(gtk_button_get_label(GTK_BUTTON(core.accountButton)))=="Sign out");
    g_signal_emit_by_name(core.accountButton,"clicked");
    auto* windows=gtk_window_get_toplevels();bool found=false;
    for(guint i=0;i<g_list_model_get_n_items(windows);i++){
        auto* w=g_list_model_get_item(windows,i);
        if(ADW_IS_MESSAGE_DIALOG(w)){
            auto*d=ADW_MESSAGE_DIALOG(w);
            assert(std::string(adw_message_dialog_get_default_response(d))=="cancel");
            assert(adw_message_dialog_has_response(d,"logout"));
            assert(adw_message_dialog_get_response_appearance(d,"logout")==ADW_RESPONSE_DESTRUCTIVE);
            adw_message_dialog_response(d,"cancel");found=true;
        }
        g_object_unref(w);
    }
    assert(found&&!core.accountPending);
    core.shutdown();gtk_window_destroy(core.window);g_object_unref(app);
}
