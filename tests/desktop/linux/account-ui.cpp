// Run under a disposable GTK display; never exercise a real account action.
#include "../../../desktop/linux/core.hpp"
#include "../../../desktop/common/workspace.hpp"
#include "../../../desktop/common/theme.hpp"
#include "../../../desktop/linux/tray.hpp"
#include "gtk-fixture.hpp"
#include <adwaita.h>
#include <cassert>
#include <algorithm>
#include <mutex>
#include <glib/gstdio.h>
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
    const auto& theme=dark?tn::ui::dark:tn::ui::light;
    auto matches=[](const guchar* p,unsigned c){
        unsigned r=(c>>16)&255,g=(c>>8)&255,b=c&255;
        return p[1]==g&&((p[0]==r&&p[2]==b)||(p[0]==b&&p[2]==r));
    };
    unsigned bg=0,sidebar=0,panel=0,selected=0,success=0;
    for(int y=0;y<th;++y)for(int x=0;x<tw;++x){
        const auto* p=&buf[(size_t(y)*tw+x)*4];
        bg+=matches(p,theme.bg);sidebar+=matches(p,theme.sidebar);
        panel+=matches(p,theme.panel);selected+=matches(p,theme.tint)||matches(p,theme.button);
        success+=matches(p,theme.good);
    }
    assert(panel>10);
    if(!popup){assert(sidebar>100&&bg>100&&selected>100);
        auto brand=GTK_WIDGET(g_object_get_data(G_OBJECT(c.window),"tn-app-logo"));
        assert(GTK_IS_IMAGE(brand)&&gtk_widget_get_mapped(brand));
        assert(std::string(gtk_image_get_icon_name(GTK_IMAGE(brand)))=="tailnova");
        if(gtk_widget_get_mapped(c.heroDot))assert(success>0);
    }
    g_object_unref(texture);gsk_render_node_unref(node);g_object_unref(paintable);
}
static std::string readClipboard(GtkWidget* widget){
    std::string copied;bool done=false;std::pair<std::string*,bool*> result{&copied,&done};
    gdk_clipboard_read_text_async(gtk_widget_get_clipboard(widget),nullptr,+[](GObject* source,GAsyncResult* result,gpointer data){
        auto* value=static_cast<std::pair<std::string*,bool*>*>(data);
        GError* error=nullptr;auto* text=gdk_clipboard_read_text_finish(GDK_CLIPBOARD(source),result,&error);
        assert(!error&&text);*value->first=text;*value->second=true;g_free(text);
    },&result);
    assert(tn::gtkFixture::wait([&]{return done;}));return copied;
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
    g_variant_unref(icon);g_variant_unref(reply);reply=nullptr;
    g_dbus_connection_call(bus,g_dbus_connection_get_unique_name(bus),"/MenuBar",
        "com.canonical.dbusmenu","GetLayout",g_variant_new("(ii@as)",0,-1,g_variant_new_strv(nullptr,0)),
        G_VARIANT_TYPE("(u(ia{sv}av))"),G_DBUS_CALL_FLAGS_NONE,3000,nullptr,
        +[](GObject* src,GAsyncResult* r,gpointer data){
            auto* value=g_dbus_connection_call_finish(G_DBUS_CONNECTION(src),r,nullptr);assert(value);
            *static_cast<GVariant**>(data)=value;
        },&reply);
    assert(tn::gtkFixture::wait([&]{return reply!=nullptr;},5000));
    auto* layout=g_variant_get_child_value(reply,1);
    auto* children=g_variant_get_child_value(layout,2);
    assert(g_variant_n_children(children)==std::size(tn::ui::tray));
    for(size_t i=0;i<std::size(tn::ui::tray);++i){
        auto* child=g_variant_get_child_value(children,i);auto* entry=g_variant_get_variant(child);
        gint id;GVariant *attrs,*nested;g_variant_get(entry,"(i@a{sv}@av)",&id,&attrs,&nested);
        assert(id==tn::ui::tray[i].action);const gchar* label=nullptr;
        assert(g_variant_lookup(attrs,"label","&s",&label)&&!strcmp(label,tn::ui::tray[i].label.get()));
        if(id!=tn::ui::Separator){const gchar* iconName=nullptr;assert(g_variant_lookup(attrs,"icon-name","&s",&iconName)&&*iconName);}
        g_variant_unref(attrs);g_variant_unref(nested);g_variant_unref(entry);g_variant_unref(child);
    }
    g_variant_unref(children);g_variant_unref(layout);g_variant_unref(reply);tray.stop();g_object_unref(bus);
}
// The GTK launcher provides a private D-Bus for both system/session
// connections. A fake systemd unit is enabled in every case; only the exact
// actual state may report a conflict and no policy query/mutation is allowed.
static void checkOfficialConflict(){
    struct Fake {std::string active;int activeReads=0,policyReads=0;};
    Fake fake;
    auto* bus=g_bus_get_sync(G_BUS_TYPE_SESSION,nullptr,nullptr);assert(bus);
    auto nameCall=[&](const char* method,GVariant* args){
        auto* result=g_dbus_connection_call_sync(bus,"org.freedesktop.DBus","/org/freedesktop/DBus",
            "org.freedesktop.DBus",method,args,G_VARIANT_TYPE("(u)"),G_DBUS_CALL_FLAGS_NONE,3000,nullptr,nullptr);
        assert(result);guint code=0;g_variant_get(result,"(u)",&code);g_variant_unref(result);assert(code==1);
    };
    nameCall("RequestName",g_variant_new("(su)","org.freedesktop.systemd1",4u));
    auto* unit=g_dbus_node_info_new_for_xml(
        "<node><interface name='org.freedesktop.systemd1.Unit'>"
        "<property name='ActiveState' type='s' access='read'/>"
        "<property name='UnitFileState' type='s' access='read'/>"
        "</interface></node>",nullptr);assert(unit);
    auto* manager=g_dbus_node_info_new_for_xml(
        "<node><interface name='org.freedesktop.systemd1.Manager'>"
        "<method name='GetUnitFileState'><arg type='s' direction='in'/><arg type='s' direction='out'/></method>"
        "</interface></node>",nullptr);assert(manager);
    static const GDBusInterfaceVTable unitVtable{
        nullptr,+[](GDBusConnection*,const gchar*,const gchar*,const gchar*,const gchar* property,GError**,gpointer data)->GVariant*{
            auto& f=*static_cast<Fake*>(data);
            if(!strcmp(property,"ActiveState")){++f.activeReads;return g_variant_new_string(f.active.c_str());}
            if(!strcmp(property,"UnitFileState")){++f.policyReads;return g_variant_new_string("enabled");}
            assert(false);return nullptr;
        },nullptr,{}
    };
    static const GDBusInterfaceVTable managerVtable{
        +[](GDBusConnection*,const gchar*,const gchar*,const gchar*,const gchar* method,GVariant*,GDBusMethodInvocation* invocation,gpointer data){
            auto& f=*static_cast<Fake*>(data);assert(!strcmp(method,"GetUnitFileState"));
            ++f.policyReads;g_dbus_method_invocation_return_value(invocation,g_variant_new("(s)","enabled"));
        },nullptr,nullptr,{}
    };
    auto unitId=g_dbus_connection_register_object(bus,tn::officialUnitPath,unit->interfaces[0],&unitVtable,&fake,nullptr,nullptr);
    auto managerId=g_dbus_connection_register_object(bus,"/org/freedesktop/systemd1",manager->interfaces[0],&managerVtable,&fake,nullptr,nullptr);
    assert(unitId&&managerId);
    auto lookup=[&](bool expected){
        auto result=std::async(std::launch::async,[]{return tn::officialServiceConflict();});
        assert(tn::gtkFixture::wait([&]{return result.wait_for(std::chrono::milliseconds(0))==std::future_status::ready;}));
        assert(result.get()==expected);
    };
    for(auto state:{"inactive","failed","","active-extra","ActiveState=active"}){
        fake.active=state;lookup(false);
    }
    for(auto state:{"active","activating","deactivating","reloading","refreshing","maintenance"}){
        fake.active=state;lookup(true);
    }
    assert(fake.activeReads==11&&fake.policyReads==0);
    assert(g_dbus_connection_unregister_object(bus,unitId));lookup(false); // missing unit
    assert(fake.policyReads==0);
    assert(g_dbus_connection_unregister_object(bus,managerId));
    nameCall("ReleaseName",g_variant_new("(s)","org.freedesktop.systemd1"));
    g_dbus_node_info_unref(unit);g_dbus_node_info_unref(manager);g_object_unref(bus);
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
               abs(gtk_widget_get_width(win)-size.first)<26 && abs(gtk_widget_get_height(win)-size.second)<26)break;
            g_usleep(8000);
        }
        if(c.compactLayout!=small)fprintf(stderr,"resize target %dx%d: actual %dx%d, compact=%d, wanted=%d\n",size.first,size.second,gtk_widget_get_width(win),gtk_widget_get_height(win),int(c.compactLayout),int(small));
        assert(c.compactLayout==small);
        assert(abs(gtk_widget_get_width(win)-size.first)<26&&abs(gtk_widget_get_height(win)-size.second)<26);
        // Compare with the actual top-level viewport, not its oversized child.
        for(int i=0;i<50 && gtk_widget_get_width(c.toastOverlay)>gtk_widget_get_width(win)+2;++i){
            while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);
        }
        if(gtk_widget_get_width(c.toastOverlay)>gtk_widget_get_width(win)+2)
            fprintf(stderr,"clip %dx%d: toplevel=%d, overlay=%d, compact=%d\n",size.first,size.second,
              gtk_widget_get_width(win),gtk_widget_get_width(c.toastOverlay),int(c.compactLayout));
        assert(gtk_widget_get_width(c.toastOverlay)<=gtk_widget_get_width(win)+2);
        bool narrowNav=gtk_widget_get_width(win)<tn::ui::navCompactBelow;
        for(int i=0;i<tn::ui::pageCount;++i){
            assert(gtk_widget_get_visible(c.navButtons[i]));
            assert(gtk_widget_get_visible(c.navLabels[i])==!narrowNav);
        }
        assert(gtk_widget_get_width(c.sidebarScroll)<=tn::ui::navWide+8);
        graphene_rect_t refresh{};
        const bool refreshReady=tn::gtkFixture::wait([&]{
            return gtk_widget_get_mapped(c.refreshButton)&&gtk_widget_compute_bounds(c.refreshButton,win,&refresh);
        },1500);
        if(!refreshReady)fprintf(stderr,"refresh not mapped at %dx%d: window visible=%d mapped=%d refresh visible=%d mapped=%d actual=%dx%d\n",
            size.first,size.second,int(gtk_widget_get_visible(win)),int(gtk_widget_get_mapped(win)),
            int(gtk_widget_get_visible(c.refreshButton)),int(gtk_widget_get_mapped(c.refreshButton)),gtk_widget_get_width(win),gtk_widget_get_height(win));
        assert(refreshReady);
        assert(refresh.origin.x>=0&&refresh.origin.x+refresh.size.width<=gtk_widget_get_width(win)+1);
        assert(gtk_widget_get_visible(c.refreshLabel)==!narrowNav);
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
        for(int i=0;i<12;++i){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);}
    }
}
int main(int argc,char** argv){
    if(!tn::gtkFixture::isolated()||!g_getenv("TN_TEST_DRIVE_HELPER"))return 2;
    // This fixture registers the application without g_application_run; name it before GTK initializes its recent manager.
    g_set_prgname("tailnova-account-fixture");g_set_application_name("TailNova GTK Fixture");
    adw_init();checkTrayIcon();checkOfficialConflict();
    auto* app=gtk_application_new("org.aisyle.TailNova.AccountFixture",G_APPLICATION_NON_UNIQUE);
    assert(g_application_register(G_APPLICATION(app),nullptr,nullptr));
    if(argc==2&&std::string(argv[1])=="--conflict-preview"){
        assert(g_getenv("TN_TEST_WORKSPACE_PREVIEW"));tn::chinese=true;
        tn::Core preview(app);preview.serviceConflict=true;
        preview.model.state=tn::ui::State::Failed;preview.model.subtitle=tn::tr("核心不可用","Core unavailable");
        tn::buildWindow(preview,g_getenv("TN_TEST_DRIVE_HELPER"));gtk_window_present(preview.window);
        auto* warning=GTK_LABEL(preview.heroWarnings.front());
        assert(std::string(gtk_label_get_text(warning))==tn::ui::conflictMessage()&&gtk_label_get_selectable(warning));
        savePage(preview.window,"conflict-unavailable");
        gtk_window_set_default_size(preview.window,340,680);
        assert(tn::gtkFixture::wait([&]{return gtk_widget_get_width(GTK_WIDGET(preview.window))<380&&preview.compactLayout;}));
        savePage(preview.window,"conflict-unavailable-compact");
        auto* stack=GTK_STACK(g_object_get_data(G_OBJECT(preview.window),"tn-workspace-stack"));
        auto* visible=gtk_stack_get_visible_child(stack);graphene_rect_t bounds{};
        assert(gtk_widget_compute_bounds(GTK_WIDGET(warning),visible,&bounds));
        assert(bounds.origin.x>=0&&bounds.origin.x+bounds.size.width<=gtk_widget_get_width(visible)+1);
        assert(pango_layout_get_line_count(gtk_label_get_layout(warning))>=3);
        preview.shutdown();g_object_unref(app);return 0;
    }
    if(argc==2&&std::string(argv[1])=="--sharing-native-picker"){
        assert(g_getenv("TN_TEST_NATIVE_PICKER"));
        tn::Core preview(app);tn::buildWindow(preview,g_getenv("TN_TEST_DRIVE_HELPER"));gtk_window_present(preview.window);
        auto* stack=GTK_STACK(g_object_get_data(G_OBJECT(preview.window),"tn-workspace-stack"));
        gtk_stack_set_visible_child_name(stack,"shares");auto* page=gtk_stack_get_visible_child(stack);
        auto find=[&](auto&& self,GtkWidget* w,const char* caption)->GtkWidget*{
            if(GTK_IS_LABEL(w)&&!strcmp(gtk_label_get_text(GTK_LABEL(w)),caption))return w;
            for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto hit=self(self,c,caption))return hit;
            return nullptr;
        };
        assert(tn::gtkFixture::wait([&]{return find(find,page,"Add folder");}));
        auto* add=gtk_widget_get_ancestor(find(find,page,"Add folder"),GTK_TYPE_BUTTON);
        GtkWindow* picker=nullptr;
        auto openPicker=[&]{
            assert(gtk_widget_is_sensitive(add));g_signal_emit_by_name(add,"clicked");
            assert(tn::gtkFixture::wait([&]{
                auto* windows=gtk_window_get_toplevels();
                for(guint i=0;i<g_list_model_get_n_items(windows);++i){
                    auto* w=GTK_WINDOW(g_list_model_get_item(windows,i));
                    if(GTK_IS_FILE_CHOOSER(w)&&gtk_widget_get_mapped(GTK_WIDGET(w))){picker=w;return true;}
                    g_object_unref(w);
                }
                return false;
            }));
            assert(!gtk_widget_is_sensitive(add)&&gtk_window_get_transient_for(picker)==preview.window);
        };
        openPicker();
        gtk_window_close(picker);g_object_unref(picker);picker=nullptr;
        assert(tn::gtkFixture::wait([&]{return gtk_widget_is_sensitive(add);}));
        assert(!find(find,page,"Start sharing")&&find(find,page,"fixture"));
        openPicker();
        auto folder=g_file_new_for_path((std::string(g_get_home_dir())+"/selected share").c_str());
        GError* error=nullptr;assert(gtk_file_chooser_set_file(GTK_FILE_CHOOSER(picker),folder,&error)&&!error);
        assert(tn::gtkFixture::wait([&]{auto selected=gtk_file_chooser_get_file(GTK_FILE_CHOOSER(picker));bool same=selected&&g_file_equal(selected,folder);g_clear_object(&selected);return same;}));
        assert(GTK_IS_DIALOG(picker));gtk_dialog_response(GTK_DIALOG(picker),GTK_RESPONSE_ACCEPT);g_object_unref(picker);g_object_unref(folder);
        assert(tn::gtkFixture::wait([&]{return find(find,page,"Start sharing");}));
        assert(find(find,page,"fixture")&&find(find,page,tn::ui::share::webdavAddress));
        auto* cancel=gtk_widget_get_ancestor(find(find,page,"Cancel"),GTK_TYPE_BUTTON);g_signal_emit_by_name(cancel,"clicked");
        assert(tn::gtkFixture::wait([&]{return gtk_widget_is_sensitive(add)&&!find(find,page,"Start sharing");}));
        preview.shutdown();g_object_unref(app);puts("PASS native GTK folder picker cancel and select");return 0;
    }
    if(argc==2&&std::string(argv[1])=="--layout-preview"){
        assert(g_getenv("TN_TEST_WORKSPACE_PREVIEW"));
        tn::chinese=bool(g_getenv("TN_TEST_CHINESE"));
        if(tn::chinese)g_setenv("LC_ALL","zh_CN.UTF-8",TRUE);
        tn::Core preview(app);tn::buildWindow(preview,g_getenv("TN_TEST_DRIVE_HELPER"));gtk_window_present(preview.window);
        auto* stack=GTK_STACK(g_object_get_data(G_OBJECT(preview.window),"tn-workspace-stack"));
        tn::Network n;n.online=true;n.hasAccount=true;n.identity="42:fixture";n.backend="Running";n.pc="100.64.0.1";
        n.ipv6="fd7a:115c:a1e0::1";n.accountEmail="demo@example.test";n.prefs=tn::NetworkPrefs{};
        n.peers={{"42:one","100.64.0.2","Pixel 9 Pro",true},{"42:two","100.64.0.3","Ubuntu desktop"}};
        n.offlinePeers={{"42:three","100.64.0.4","Windows Studio"}};
        preview.model=tn::ui::Devices::from(std::move(n));preview.settings.selectedPeers={"42:one","42:three"};
        preview.settings.sendMode=tn::SendMode::Checked;preview.applyNetworkUi();
        auto* style=adw_style_manager_get_for_display(gtk_widget_get_display(GTK_WIDGET(preview.window)));
        const std::string suffix=tn::chinese?"-zh":"-en";
        auto findText=[&](auto&& self,GtkWidget* w,const char* wanted)->bool{
            if(GTK_IS_LABEL(w)&&!strcmp(gtk_label_get_text(GTK_LABEL(w)),wanted))return true;
            for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(self(self,c,wanted))return true;
            return false;
        };
        auto capture=[&](const char* page,const char* variant){
            savePage(preview.window,(std::string(page)+suffix+variant).c_str());
        };
        for(auto page:{"home","network","shares","settings"}){
            // Layout fixture: suppress real backend refresh when switching
            // pages, holding the injected connected model for every capture.
            preview.refreshing=true;gtk_stack_set_visible_child_name(stack,page);
            preview.refreshing=false;preview.applyNetworkUi();
            auto* visible=gtk_stack_get_visible_child(stack);
            if(!strcmp(page,"shares"))assert(tn::gtkFixture::wait([&]{return findText(findText,visible,tn::ui::share::webdavAddress);}));
            for(auto text:{tn::tr("出口节点、路由、DNS 与安全","Exit nodes, routes, DNS and security"),tn::tr("管理共享目录与远程访问","Folders and network access"),tn::tr("账号、应用与更新","Account, application and updates")})
                assert(!findText(findText,visible,text));
            gtk_window_set_default_size(preview.window,920,820);
            assert(tn::gtkFixture::wait([&]{return !preview.compactLayout;}));
            adw_style_manager_set_color_scheme(style,ADW_COLOR_SCHEME_FORCE_LIGHT);capture(page,"");
            adw_style_manager_set_color_scheme(style,ADW_COLOR_SCHEME_FORCE_DARK);capture(page,"-dark");
            adw_style_manager_set_color_scheme(style,ADW_COLOR_SCHEME_FORCE_LIGHT);
            gtk_window_set_default_size(preview.window,360,620);
            assert(tn::gtkFixture::wait([&]{return preview.compactLayout;}));capture(page,"-compact");
            if(!strcmp(page,"home")){
                auto* adjust=gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(visible));
                gtk_adjustment_set_value(adjust,gtk_adjustment_get_upper(adjust)-gtk_adjustment_get_page_size(adjust));
                capture(page,"-compact-devices");
                auto* header=gtk_widget_get_first_child(preview.homeDevices);
                assert(gtk_widget_get_ancestor(preview.homeMode,GTK_TYPE_LIST_BOX_ROW)==header);
                for(auto* b:{preview.chooseMode,preview.checkedMode}){
                    auto* label=GTK_LABEL(gtk_button_get_child(GTK_BUTTON(b)));
                    assert(!pango_layout_is_ellipsized(gtk_label_get_layout(label)));
                }
                assert(gtk_widget_grab_focus(preview.chooseMode));
                g_signal_emit_by_name(preview.chooseMode,"clicked");
                assert(preview.settings.sendMode==tn::SendMode::ChooseEachTime&&preview.settings.selectedPeers.size()==2);
                capture(page,"-compact-choose");
                gtk_adjustment_set_value(adjust,0);
            }
        }
        preview.shutdown();g_object_unref(app);return 0;
    }
    if(argc==2&&std::string(argv[1])=="--sharing-preview"){
        assert(g_getenv("TN_TEST_WORKSPACE_PREVIEW"));
        tn::chinese=bool(g_getenv("TN_TEST_CHINESE"));
        if(tn::chinese)g_setenv("LC_ALL","zh_CN.UTF-8",TRUE);
        tn::Core preview(app);tn::buildWindow(preview,g_getenv("TN_TEST_DRIVE_HELPER"));gtk_window_present(preview.window);
        auto* stack=GTK_STACK(g_object_get_data(G_OBJECT(preview.window),"tn-workspace-stack"));
        gtk_stack_set_visible_child_name(stack,"shares");
        auto* page=gtk_stack_get_visible_child(stack);
        auto find=[&](auto&& self,GtkWidget* w,const char* label)->GtkWidget*{
            if(GTK_IS_LABEL(w)&&!strcmp(gtk_label_get_text(GTK_LABEL(w)),label))return w;
            for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto hit=self(self,c,label))return hit;
            return nullptr;
        };
        auto* cap=g_getenv("TN_TEST_CAPABILITY");
        bool share=!cap||!strcmp(cap,"share"),access=!cap||!strcmp(cap,"access");
        auto* expected=share?tn::ui::share::folders.get():tn::ui::share::webdavAddress;
        assert(tn::gtkFixture::wait([&]{return find(find,page,expected);}));
        auto* style=adw_style_manager_get_for_display(gtk_widget_get_display(GTK_WIDGET(preview.window)));
        std::string stem=tn::chinese?"shares-zh":"shares-en";
        if(cap)stem+="-"+std::string(cap);
        if(g_getenv("TN_TEST_EMPTY_SHARES"))stem+="-empty";
        gtk_window_set_default_size(preview.window,920,680);
        adw_style_manager_set_color_scheme(style,ADW_COLOR_SCHEME_FORCE_LIGHT);savePage(preview.window,stem.c_str());
        adw_style_manager_set_color_scheme(style,ADW_COLOR_SCHEME_FORCE_DARK);savePage(preview.window,(stem+"-dark").c_str());
        adw_style_manager_set_color_scheme(style,ADW_COLOR_SCHEME_FORCE_LIGHT);
        gtk_window_set_default_size(preview.window,360,680);
        assert(tn::gtkFixture::wait([&]{return preview.compactLayout;}));
        savePage(preview.window,(stem+"-compact").c_str());
        if(share&&g_getenv("TN_TEST_ADD_FORM_PREVIEW")){
            auto* add=gtk_widget_get_ancestor(find(find,page,tn::ui::share::add.get()),GTK_TYPE_BUTTON);assert(add);
            g_signal_emit_by_name(add,"clicked");
            auto* startLabel=tn::tr("开始共享","Start sharing");
            assert(tn::gtkFixture::wait([&]{return find(find,page,startLabel);}));
            auto findEntry=[&](auto&& self,GtkWidget* w)->GtkWidget*{
                if(GTK_IS_ENTRY(w))return w;
                for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto hit=self(self,c))return hit;
                return nullptr;
            };
            auto* field=findEntry(findEntry,page);assert(field);gtk_editable_set_text(GTK_EDITABLE(field),"demo share");
            auto* start=gtk_widget_get_ancestor(find(find,page,startLabel),GTK_TYPE_BUTTON);assert(start&&gtk_widget_is_sensitive(start));
            assert(gtk_widget_get_ancestor(field,GTK_TYPE_LIST_BOX)==gtk_widget_get_ancestor(find(find,page,tn::ui::share::folders.get()),GTK_TYPE_LIST_BOX));
            savePage(preview.window,(stem+"-add-compact").c_str());
            gtk_window_set_default_size(preview.window,920,680);assert(tn::gtkFixture::wait([&]{return !preview.compactLayout;}));
            savePage(preview.window,(stem+"-add").c_str());
            adw_style_manager_set_color_scheme(style,ADW_COLOR_SCHEME_FORCE_DARK);savePage(preview.window,(stem+"-add-dark").c_str());
            auto* cancelBtn=gtk_widget_get_ancestor(find(find,page,tn::tr("取消","Cancel")),GTK_TYPE_BUTTON);assert(cancelBtn);g_signal_emit_by_name(cancelBtn,"clicked");
            assert(tn::gtkFixture::wait([&]{return !findEntry(findEntry,page);}));
        }
        if(access){auto* address=find(find,page,tn::ui::share::webdavAddress);assert(address&&gtk_label_get_selectable(GTK_LABEL(address)));}
        for(auto title:{tn::ui::share::add.get(),tn::ui::share::copyWebdav.get(),tn::ui::share::rename.get(),tn::ui::share::stop.get()}){
            auto* hit=find(find,page,title);if(!hit)continue;
            auto* b=gtk_widget_get_ancestor(hit,GTK_TYPE_BUTTON);graphene_rect_t bounds{};
            assert(b&&gtk_widget_compute_bounds(b,page,&bounds)&&bounds.origin.x>=0&&bounds.origin.x+bounds.size.width<=gtk_widget_get_width(page)+1);
        }
        preview.shutdown();g_object_unref(app);return 0;
    }
    if(argc==2&&std::string(argv[1])=="--sharing-permissions"){
        auto expected=g_getenv("TN_TEST_CAPABILITY");assert(expected);
        tn::Core preview(app);tn::buildWindow(preview,g_getenv("TN_TEST_DRIVE_HELPER"));
        gtk_window_present(preview.window);
        auto stack=GTK_STACK(g_object_get_data(G_OBJECT(preview.window),"tn-workspace-stack"));
        gtk_stack_set_visible_child_name(stack,"shares");
        auto find=[&](auto&& self,GtkWidget* w,const char* label)->bool{
            if(GTK_IS_LABEL(w)&&!strcmp(gtk_label_get_text(GTK_LABEL(w)),label))return true;
            for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(self(self,c,label))return true;
            return false;
        };
        auto* page=gtk_stack_get_visible_child(stack);
        bool share=!strcmp(expected,"share");
        assert(tn::gtkFixture::wait([&]{return find(find,page,share?"fixture":tn::ui::share::webdavAddress);}));
        assert(find(find,page,"Add folder")==share);
        assert(find(find,page,"Rename")==share&&find(find,page,"Stop sharing")==share);
        assert(find(find,page,tn::ui::share::webdavAddress)==!share);
        assert(!find(find,page,"My shares")&&!find(find,page,"Shared with me"));
        preview.shutdown();g_object_unref(app);return 0;
    }
    if(argc==2 && std::string(argv[1])=="--preview-zh"){
        assert(g_getenv("TN_TEST_DRIVE_HELPER")&&g_getenv("TN_TEST_WORKSPACE_PREVIEW"));
        tn::chinese=true;g_setenv("LC_ALL","zh_CN.UTF-8",TRUE);
        tn::Core preview(app);tn::buildWindow(preview,g_getenv("TN_TEST_DRIVE_HELPER"));
        gtk_window_present(preview.window);auto stack=GTK_STACK(g_object_get_data(G_OBJECT(preview.window),"tn-workspace-stack"));
        if(!g_getenv("TN_TEST_UNAVAILABLE")&&!g_getenv("TN_TEST_SETUP_ONLY")){
            tn::Network n;n.online=true;n.hasAccount=true;n.identity="42:fixture";n.backend="Running";n.pc="100.64.0.1";
            n.ipv6="fd7a:115c:a1e0::1";n.accountEmail="demo@example.test";n.prefs=tn::NetworkPrefs{};
            n.peers={{"42:one","100.64.0.2","Pixel 9 Pro",true},{"42:two","100.64.0.3","Ubuntu desktop"}};
            n.offlinePeers={{"42:three","100.64.0.4","Windows Studio"}};
            preview.model=tn::ui::Devices::from(std::move(n));preview.settings.selectedPeers={"42:one","42:three"};
            preview.settings.sendMode=tn::SendMode::Checked;preview.applyNetworkUi();
            gtk_window_set_default_size(preview.window,920,760);
            savePage(preview.window,"home-zh");
            preview.settings.sendMode=tn::SendMode::ChooseEachTime;preview.applyNetworkUi();savePage(preview.window,"home-choose-zh");
            gtk_stack_set_visible_child_name(stack,"settings");savePage(preview.window,"settings-zh");
        }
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
        gtk_adjustment_set_value(scroll,0);
        savePage(preview.window,"combined-shares-zh");
        preview.shutdown();assert(!preview.window);g_object_unref(app);return 0;
    }
    // The fixture's private config verifies the current schema only. Existing
    // multi-device switches are retained while missing/invalid mode defaults.
    {
        auto* dir=g_build_filename(g_get_user_config_dir(),"tailnova",nullptr);
        assert(g_mkdir_with_parents(dir,0700)==0);
        auto* path=g_build_filename(dir,"config.ini",nullptr);
        GKeyFile* file=g_key_file_new();
        g_key_file_set_string(file,"general","selected_peers","42:one\n42:two");
        assert(g_key_file_save_to_file(file,path,nullptr));
        auto loaded=tn::loadSettings();
        assert((loaded.selectedPeers==tn::PeerKeys{"42:one","42:two"})&&loaded.sendMode==tn::SendMode::ChooseEachTime);
        g_key_file_set_string(file,"general","send_mode","checked");
        assert(g_key_file_save_to_file(file,path,nullptr));
        loaded=tn::loadSettings();assert((loaded.selectedPeers==tn::PeerKeys{"42:one","42:two"})&&loaded.sendMode==tn::SendMode::Checked);
        g_key_file_set_string(file,"general","selected_peers","");
        g_key_file_set_string(file,"general","send_mode","checked-other");
        assert(g_key_file_save_to_file(file,path,nullptr));
        loaded=tn::loadSettings();assert(loaded.selectedPeers.empty()&&loaded.sendMode==tn::SendMode::ChooseEachTime);
        g_key_file_free(file);g_free(path);g_free(dir);
    }
    struct Batch {tn::Payload payload;tn::PeerKeys recipients;};
    std::mutex deliveryLock;std::vector<Batch> delivered;
    tn::Core core(app,[&](const tn::Job& job){
        // Real queue dispatch, with an injected transport that never reaches a
        // tailnet. Record exactly one captured payload and every recipient.
        Batch batch{job.item,{}};
        for(auto& recipient:job.recipients){
            batch.recipients.push_back(recipient.key);recipient.progress->preparing();recipient.progress->complete();
        }
        std::lock_guard guard(deliveryLock);delivered.push_back(std::move(batch));
    });
    tn::buildWindow(core,g_getenv("TN_TEST_DRIVE_HELPER"));assert(updateButton(GTK_WIDGET(core.window)));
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
    assert(!strcmp(gtk_stack_get_visible_child_name(GTK_STACK(g_object_get_data(G_OBJECT(core.window),"tn-workspace-stack"))),"home"));
    assert(core.homeSend&&core.homeProgress&&core.homeFolder&&core.homeDevices&&core.homeClear);
    assert(core.homeMode&&core.chooseMode&&core.checkedMode&&gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(core.chooseMode)));
    auto* modeHeader=gtk_widget_get_ancestor(core.homeMode,GTK_TYPE_LIST_BOX_ROW);
    assert(modeHeader==gtk_widget_get_first_child(core.homeDevices));
    assert(gtk_widget_get_ancestor(core.chooseMode,GTK_TYPE_LIST_BOX)==core.homeDevices);
    assert(gtk_widget_get_ancestor(core.checkedMode,GTK_TYPE_LIST_BOX)==core.homeDevices);
    assert(gtk_widget_get_ancestor(core.homeClear,GTK_TYPE_LIST_BOX_ROW)==modeHeader);
    assert(!gtk_widget_is_ancestor(core.homeMode,core.homeActions));
    assert(gtk_widget_get_first_child(core.homeActions)==core.homeSend&&gtk_widget_get_next_sibling(core.homeSend)==core.homeProgress&&!gtk_widget_get_next_sibling(core.homeProgress));

    assert(core.settings.sendMode==tn::SendMode::ChooseEachTime);
    auto* settings=core.pageBodies[(int)tn::ui::Page::Settings];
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
    assert((groups==std::vector<std::string>{"Account","Application & updates"}));
    assert((titles==std::vector<std::string>{"Account","Start at boot","TailNova version","Tailscale core"}));
    assert(core.rowIcons.size()==titles.size()+tn::ui::networkCount);
    for(auto icon:core.rowIcons)assert(GTK_IS_IMAGE(icon)&&strcmp(gtk_image_get_icon_name(GTK_IMAGE(icon)),"tailnova"));
    auto* home=core.pageBodies[(int)tn::ui::Page::Home];
    assert(gtk_widget_is_ancestor(core.receiveDirRow,home)&&gtk_widget_is_ancestor(core.shortcutRow,home));
    assert(!gtk_widget_is_ancestor(core.receiveDirRow,settings)&&!gtk_widget_is_ancestor(core.shortcutRow,settings));
    assert(GTK_IS_LIST_BOX(gtk_widget_get_last_child(settings))); // no bottom send card or button
    assert(core.refreshButton&&GTK_IS_BUTTON(core.refreshButton));
    auto net=tn::parseStatus(R"({"BackendState":"NeedsLogin","Version":"1.106.6-test-build"})");
    core.model=tn::ui::Devices::from(net);core.applyNetworkUi();
    assert(std::string(adw_action_row_get_subtitle(ADW_ACTION_ROW(core.coreVersionRow)))=="1.106.6");
    assert(gtk_widget_get_sensitive(core.coreUpdateButton));
    // Startup is the only settings switch. Keep the clipboard hotkey editor.
    assert(core.heroDots.size()==1 && core.heroSubtitles.size()==1 && core.pageBodies.size()==4);
    auto overview=[&](auto&& self,GtkWidget* w)->bool{
        if(gtk_widget_has_css_class(w,"tn-page-intro"))return true;
        if(GTK_IS_LABEL(w)){
            const auto* caption=gtk_label_get_text(GTK_LABEL(w));
            for(auto text:{"Exit nodes, routes, DNS and security","Folders and network access","Account, application and updates"})
                if(!strcmp(caption,text))return true;
        }
        for(auto* child=gtk_widget_get_first_child(w);child;child=gtk_widget_get_next_sibling(child))
            if(self(self,child))return true;
        return false;
    };
    for(auto which:{tn::ui::Page::Network,tn::ui::Page::Shares,tn::ui::Page::Settings})
        assert(!overview(overview,core.pageBodies[(int)which]));

    core.serviceConflict=true;core.applyNetworkUi();
    auto* warning=GTK_LABEL(core.heroWarnings.front());
    assert(gtk_widget_get_visible(GTK_WIDGET(warning))&&std::string(gtk_label_get_text(warning))==tn::ui::conflictMessage());
    assert(strstr(gtk_label_get_text(warning),"sudo systemctl stop tailscaled.service"));
    assert(strstr(gtk_label_get_text(warning),"sudo systemctl start tailnova-core.service"));
    assert(gtk_label_get_selectable(warning)&&gtk_label_get_wrap(warning));
    assert(gtk_widget_get_visible(core.copyStop)&&gtk_widget_get_visible(core.copyStart));
    g_signal_emit_by_name(core.copyStop,"clicked");assert(readClipboard(core.copyStop)==tn::ui::stopOfficialCommand);
    g_signal_emit_by_name(core.copyStart,"clicked");assert(readClipboard(core.copyStart)==tn::ui::startCoreCommand);
    // Healthy TailNova needs only a concise warning; do not encourage stopping
    // the official service when the user can already use TailNova.
    auto state=core.model.state;core.model.state=tn::ui::State::Connected;core.applyNetworkUi();
    assert(std::string(gtk_label_get_text(warning))==tn::ui::conflictWarning.get());
    assert(!gtk_widget_get_visible(core.commandActions));
    core.model.state=tn::ui::State::Loading;core.applyNetworkUi();
    assert(std::string(gtk_label_get_text(warning))==tn::ui::conflictWarning.get());
    core.model.state=state;core.applyNetworkUi();
    assert(std::string(gtk_label_get_text(warning))==tn::ui::conflictMessage());
    assert(std::string(gtk_label_get_text(GTK_LABEL(core.heroSubtitle)))==core.model.subtitle);
    assert(gtk_widget_get_sensitive(core.coreUpdateButton));
    core.serviceConflict=false;core.applyNetworkUi();assert(!gtk_widget_get_visible(GTK_WIDGET(warning)));
    // Once the official service has stopped, a stopped/unavailable bundled
    // core shows the explicit manual recovery without repeating conflict advice.
    {
        auto saved=core.model;
        core.model.state=tn::ui::State::Failed;core.model.serviceReady=false;core.applyNetworkUi();
        assert(gtk_widget_get_visible(GTK_WIDGET(warning))&&std::string(gtk_label_get_text(warning))==tn::ui::coreStartAdvice.get());
        assert(strstr(gtk_label_get_text(warning),"sudo systemctl start tailnova-core.service")&&!strstr(gtk_label_get_text(warning),"sudo systemctl stop tailscaled.service"));
        assert(!gtk_widget_get_visible(core.copyStop)&&gtk_widget_get_visible(core.copyStart));
        g_signal_emit_by_name(core.copyStart,"clicked");assert(readClipboard(core.copyStart)==tn::ui::startCoreCommand);
        core.model.state=tn::ui::State::Connected;core.applyNetworkUi();assert(!gtk_widget_get_visible(GTK_WIDGET(warning))&&!gtk_widget_get_visible(core.commandActions));
        core.model=std::move(saved);core.applyNetworkUi();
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
        core.serviceConflict=true;core.applyNetworkUi();assert(gtk_widget_get_sensitive(bypass));
        core.serviceConflict=false;core.model.prefs->bypassRoutes="";core.applyNetworkUi();
        assert(gtk_widget_get_sensitive(bypass)); // empty list is supported and clearable
        core.model=std::move(saved);core.applyNetworkUi();
    }
    assert(ADW_IS_ACTION_ROW(core.shortcutRow) && gtk_widget_get_visible(core.shortcutRow));
    // Check two online peers and one offline peer using their real switch
    // widgets, then verify persisted keys survive a fresh configuration load.
    core.model.state=tn::ui::State::Connected;core.model.subtitle="Connected · 100.64.0.1";
    core.model.devices={{"42:one","Fixture device · 100.64.0.2","Fixture device","100.64.0.2",false,true},
                        {"42:two","Second device · 100.64.0.3","Second device","100.64.0.3",false,true}};
    core.model.offlineDevices={{"42:three","Offline device · 100.64.0.4","Offline device","100.64.0.4",false,false}};
    core.applyNetworkUi();
    assert(gtk_widget_get_first_child(core.homeDevices)==modeHeader&&gtk_widget_get_next_sibling(modeHeader));
    assert(gtk_widget_get_ancestor(core.homeMode,GTK_TYPE_LIST_BOX_ROW)==modeHeader);
    auto checkFor=[&](const char* key){
        for(auto* row=gtk_widget_get_first_child(core.homeDevices);row;row=gtk_widget_get_next_sibling(row)){
            auto* check=GTK_SWITCH(g_object_get_data(G_OBJECT(row),"tn-peer-switch"));
            if(!check)continue;
            if(!strcmp(key,static_cast<const char*>(g_object_get_data(G_OBJECT(check),"tn-peer-key"))))return check;
        }
        return static_cast<GtkSwitch*>(nullptr);
    };
    for(const char* key:{"42:one","42:two","42:three"}){
        auto* check=checkFor(key);assert(check&&gtk_widget_get_sensitive(GTK_WIDGET(check))&&gtk_widget_get_focusable(GTK_WIDGET(check)));
        assert(gtk_widget_has_css_class(GTK_WIDGET(check),"tn-peer-switch"));
        gtk_switch_set_active(check,TRUE);assert(gtk_switch_get_active(check));
    }
    assert((core.settings.selectedPeers==tn::PeerKeys{"42:one","42:two","42:three"}));
    assert(tn::loadSettings().selectedPeers==core.settings.selectedPeers);
    gtk_switch_set_active(checkFor("42:three"),FALSE);
    auto remembered=core.settings;core.settings=tn::loadSettings();core.applyNetworkUi();
    assert(remembered.selectedPeers==core.settings.selectedPeers);
    assert(gtk_switch_get_active(checkFor("42:one"))&&gtk_switch_get_active(checkFor("42:two"))&&!gtk_switch_get_active(checkFor("42:three")));
    gtk_window_present(core.window);
    while(g_main_context_iteration(nullptr,FALSE)){}
    auto stack=GTK_STACK(g_object_get_data(G_OBJECT(core.window),"tn-workspace-stack"));assert(stack);
    assert(gtk_widget_get_sensitive(core.homeSend));
    assert(gtk_widget_get_sensitive(core.homeProgress)&&gtk_widget_get_first_child(core.homeDevices));
    auto mode=[&](tn::SendMode expected){
        auto* option=expected==tn::SendMode::Checked?core.checkedMode:core.chooseMode;
        g_signal_emit_by_name(option,"clicked");
        assert(core.settings.sendMode==expected&&tn::loadSettings().sendMode==expected);
        assert(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(option)));
        g_signal_emit_by_name(option,"clicked"); // clicking active mode cannot deselect both
        assert(core.settings.sendMode==expected&&gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(option)));
        assert(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(core.chooseMode))!=(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(core.checkedMode))));
    };
    auto deliveredCount=[&]{std::lock_guard guard(deliveryLock);return delivered.size();};
    auto settlePicker=[&](tn::ui::Devices saved){
        core.picker.close();
        assert(tn::gtkFixture::wait([&]{return !core.refreshing&&!gtk_stack_get_child_by_name(stack,"send-target");}));
        core.model=std::move(saved);core.applyNetworkUi();
        assert(!strcmp(gtk_stack_get_visible_child_name(stack),"home"));
    };
    // Default choose-each-time always opens the picker despite two remembered
    // switches. Cancelling must not read/queue/send the clipboard.
    {
        auto saved=core.model;auto peers=core.settings.selectedPeers;
        g_signal_emit_by_name(core.homeSend,"clicked");
        assert(core.picker.window()==core.window&&!strcmp(gtk_stack_get_visible_child_name(stack),"send-target"));
        settlePicker(std::move(saved));
        assert(deliveredCount()==0&&core.settings.selectedPeers==peers);
    }
    auto checked=core.settings.selectedPeers;mode(tn::SendMode::Checked);
    assert(core.settings.selectedPeers==checked&&tn::loadSettings().selectedPeers==checked);
    // Actual Home click reads the isolated clipboard once and dispatches one
    // queued payload to the two switches, without an explicit picker.
    const std::string text="one immutable clipboard snapshot · 双目标";
    gdk_clipboard_set_text(gtk_widget_get_clipboard(core.homeSend),text.c_str());
    g_signal_emit_by_name(core.homeSend,"clicked");
    assert(!core.picker.window());
    assert(tn::gtkFixture::wait([&]{return deliveredCount()==1;}));
    {
        std::lock_guard guard(deliveryLock);
        assert(delivered[0].payload.text==text&&delivered[0].payload.paths.empty()&&delivered[0].payload.png.empty());
        assert((delivered[0].recipients==tn::PeerKeys{"42:one","42:two"}));
    }
    // CLI and tray file sends share the same routing; the mocked transport
    // deliberately does not open/send these synthetic paths.
    const tn::PathList paths{"/fixture/a.txt","/fixture/b.txt"};
    core.requestSend(paths);assert(!core.picker.window());
    assert(tn::gtkFixture::wait([&]{return deliveredCount()==2;}));
    {
        std::lock_guard guard(deliveryLock);
        assert(delivered[1].payload.paths==paths&&(delivered[1].recipients==tn::PeerKeys{"42:one","42:two"}));
    }
    // Selected offline targets never turn into an unselected online delivery.
    g_signal_emit_by_name(core.homeClear,"clicked");
    gtk_switch_set_active(checkFor("42:three"),TRUE);
    g_signal_emit_by_name(core.homeSend,"clicked");
    assert(tn::gtkFixture::wait([&]{return deliveredCount()==3;}));
    {
        std::lock_guard guard(deliveryLock);
        assert((delivered[2].recipients==tn::PeerKeys{"42:three"}));
    }
    g_signal_emit_by_name(core.homeClear,"clicked");assert(core.settings.selectedPeers.empty()&&tn::loadSettings().selectedPeers.empty());
    // No checked recipients: clipboard and files must never open a device
    // chooser or queue a payload; tray file chooser preflight is also blocked.
    g_signal_emit_by_name(core.homeSend,"clicked");core.requestSend(paths);core.selectSendFiles();
    tn::gtkFixture::pump(100);
    assert(!core.picker.window()&&!core.fileDialogPending&&deliveredCount()==3&&core.noCheckedToast);
    // Selecting a different mode preserves the switch list. A file send in
    // choose-each-time mode can choose an online peer not checked, and never
    // includes remembered offline recipients.
    gtk_switch_set_active(checkFor("42:three"),TRUE);
    assert(!core.noCheckedToast); // resolved warning must not remain visible
    checked=core.settings.selectedPeers;mode(tn::SendMode::ChooseEachTime);
    assert(core.settings.selectedPeers==checked&&gtk_switch_get_active(checkFor("42:three")));
    {
        auto saved=core.model;
        core.requestSend(paths);
        assert(core.picker.window()==core.window&&!strcmp(gtk_stack_get_visible_child_name(stack),"send-target"));
        auto findKey=[&](auto&& self,GtkWidget* w,const char* key)->GtkWidget*{
            const auto* value=static_cast<const char*>(g_object_get_data(G_OBJECT(w),"tn-peer-key"));
            if(value&&!strcmp(value,key))return w;
            for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto found=self(self,c,key))return found;
            return nullptr;
        };
        auto* page=gtk_stack_get_visible_child(stack);
        assert(!findKey(findKey,page,"42:three")); // offline never offered in temporary picker
        auto* row=findKey(findKey,page,"42:two");assert(GTK_IS_LIST_BOX_ROW(row));
        auto* list=gtk_widget_get_parent(row);assert(GTK_IS_LIST_BOX(list));
        g_signal_emit_by_name(list,"row-activated",row);
        assert(tn::gtkFixture::wait([&]{return deliveredCount()==4;}));
        {
            std::lock_guard guard(deliveryLock);
            assert(delivered[3].payload.paths==paths&&(delivered[3].recipients==tn::PeerKeys{"42:two"}));
        }
        settlePicker(std::move(saved));assert(core.settings.selectedPeers==checked);
    }
    // An actual clipboard chooser likewise appears in choose-each-time, even
    // when an offline switch is remembered; cancellation remains non-sending.
    {
        auto saved=core.model;
        g_signal_emit_by_name(core.homeSend,"clicked");
        assert(core.picker.window()==core.window);
        settlePicker(std::move(saved));assert(deliveredCount()==4);
    }
    core.clearPeerSelection();
    // Hide automatic progress before further window-focus assertions.
    for(auto w=gtk_application_get_windows(app);w;w=w->next){
        auto* window=GTK_WINDOW(w->data);auto* caption=gtk_window_get_title(window);
        if(caption&&!strcmp(caption,"Send progress"))gtk_widget_set_visible(GTK_WIDGET(window),FALSE);
    }

    g_signal_emit_by_name(core.navButtons[(int)tn::ui::Page::Settings],"clicked");
    assert(!strcmp(gtk_stack_get_visible_child_name(stack),"settings"));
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
        assert(!adw_message_dialog_get_response_enabled(dialog,"save"));
        savePage(GTK_WINDOW(dialog),"route-dialog-invalid");
        adw_message_dialog_response(dialog,"cancel");
        assert(!core.networkDialog&&!core.networkPending&&*core.model.prefs->bypassRoutes=="192.0.2.1/32");
        g_object_unref(dialog);tn::gtkFixture::drain();
        core.model=std::move(saved);core.applyNetworkUi();
    }

    auto visibleTab=gtk_widget_get_ancestor(gtk_stack_get_visible_child(stack),GTK_TYPE_WINDOW);assert(visibleTab==GTK_WIDGET(core.window));
    assert(core.sidebar && gtk_widget_get_mapped(core.sidebar));
    for(auto* nav:core.navButtons)assert(nav && gtk_widget_get_mapped(nav));
    auto windowCount=g_list_model_get_n_items(gtk_window_get_toplevels());
    assert(!gtk_stack_get_child_by_name(stack,"transfer") && !strcmp(gtk_stack_get_visible_child_name(stack),"settings"));
    assert(!gtk_widget_is_ancestor(core.receiveDirRow,gtk_stack_get_visible_child(stack)) && !gtk_widget_is_ancestor(core.shortcutRow,gtk_stack_get_visible_child(stack)));
    // The toolbar is outside the pages. Verify actual button dispatch and the
    // busy/disabled state while the asynchronous read-only refresh runs.
    auto globalRefresh=[&]{
        auto saved=core.model;auto peer=core.settings.selectedPeers;
        auto settle=[&]{for(int i=0;i<1500&&core.refreshing;++i){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);}assert(!core.refreshing);};
        settle();
        assert(gtk_widget_get_mapped(core.refreshButton)&&gtk_widget_get_sensitive(core.refreshButton));
        g_signal_emit_by_name(core.refreshButton,"clicked");
        assert(core.refreshing&&!gtk_widget_get_sensitive(core.refreshButton)&&core.model.busy());
        settle();assert(core.settings.selectedPeers==peer&&gtk_widget_get_sensitive(core.refreshButton));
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
        lookup("Shared folders");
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
        assert(!frame(frame,sharingPage,"My shares")&&!frame(frame,sharingPage,"Shared with me"));lookup("http://100.100.100.100:8080/");auto stable=lookup("fixture");g_object_ref(stable);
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
        for(auto title:{"Add folder",tn::ui::share::copyWebdav.get(),"Rename","Stop sharing"}){
            auto w=gtk_widget_get_ancestor(lookup(title),GTK_TYPE_BUTTON);graphene_rect_t r{};
            assert(gtk_widget_compute_bounds(w,contents,&r)&&r.origin.x>=0&&r.origin.x+r.size.width<=gtk_widget_get_width(contents)+1);
        }
        gtk_window_set_default_size(core.window,600,640);
        for(int i=0;i<55;++i){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(6000);}
        auto* entry=gtk_widget_get_ancestor(lookup("fixture"),GTK_TYPE_LIST_BOX_ROW);
        assert(gtk_widget_is_ancestor(actionable("Rename",GTK_TYPE_BUTTON),entry));
        assert(gtk_widget_is_ancestor(actionable("Stop sharing",GTK_TYPE_BUTTON),entry));
        assert(!gtk_widget_get_ancestor(actionable("Stop sharing",GTK_TYPE_BUTTON),GTK_TYPE_POPOVER));
        click("Rename");lookup("Share name: lowercase letters, digits, spaces, underscores or parentheses");
        auto edit=[&](auto&& self,GtkWidget* w)->GtkWidget*{
            if(GTK_IS_ENTRY(w))return w;
            for(auto c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto field=self(self,c))return field;
            return nullptr;};
        auto originalEntry=edit(edit,sharingPage);assert(originalEntry);
        auto* list=gtk_widget_get_ancestor(originalEntry,GTK_TYPE_LIST_BOX);
        assert(list&&gtk_widget_is_ancestor(lookup("fixture"),list)&&gtk_widget_is_ancestor(lookup(tn::ui::share::webdavAddress),list));
        assert(!strcmp(gtk_editable_get_text(GTK_EDITABLE(originalEntry)),"fixture"));
        gtk_editable_set_text(GTK_EDITABLE(originalEntry),"unsaved fixture rename");
        globalRefresh();lookup("Share name: lowercase letters, digits, spaces, underscores or parentheses"); // unsaved form survives
        gtk_stack_set_visible_child_name(stack,"settings");
        for(int i=0;i<40;++i){while(g_main_context_iteration(nullptr,FALSE)){}g_usleep(8000);}
        gtk_stack_set_visible_child_name(stack,"shares");
        lookup("Share name: lowercase letters, digits, spaces, underscores or parentheses");
        assert(edit(edit,sharingPage)==originalEntry&&!strcmp(gtk_editable_get_text(GTK_EDITABLE(originalEntry)),"unsaved fixture rename"));
        click("Cancel");lookup("fixture");savePage(core.window,"shares");
        assert(tn::gtkFixture::wait([&]{return !edit(edit,sharingPage);}));
        click("Add folder");lookup("Start sharing");
        auto* addEntry=edit(edit,sharingPage);assert(addEntry);
        auto* addForm=gtk_widget_get_ancestor(addEntry,GTK_TYPE_LIST_BOX_ROW);
        assert(addForm&&gtk_widget_get_ancestor(addEntry,GTK_TYPE_LIST_BOX)==list);
        assert(gtk_widget_is_ancestor(lookup("fixture"),list)&&gtk_widget_is_ancestor(lookup(tn::ui::share::webdavAddress),list));
        auto* hiddenAdd=gtk_widget_get_ancestor(lookup("Add folder"),GTK_TYPE_BUTTON);
        assert(gtk_widget_get_opacity(hiddenAdd)==0&&!gtk_widget_get_focusable(hiddenAdd)&&!gtk_widget_get_can_target(hiddenAdd));
        assert(gtk_widget_is_sensitive(actionable(tn::ui::share::copyWebdav.get(),GTK_TYPE_BUTTON)));
        click(tn::ui::share::copyWebdav.get());assert(readClipboard(sharingPage)==tn::ui::share::webdavAddress);
        auto* submit=gtk_widget_get_ancestor(lookup("Start sharing"),GTK_TYPE_BUTTON);
        assert(submit&&!gtk_widget_is_sensitive(submit));
        gtk_editable_set_text(GTK_EDITABLE(addEntry),"INVALID/NAME");
        assert(!gtk_widget_is_sensitive(submit));
        gtk_editable_set_text(GTK_EDITABLE(addEntry),"new fixture");
        assert(gtk_widget_is_sensitive(submit));
        assert(gtk_widget_grab_focus(addEntry));
        savePage(core.window,"shares-add-english");
        g_signal_emit_by_name(addEntry,"activate"); // explicit keyboard confirmation of inline form
        assert(!gtk_widget_is_sensitive(submit));
        assert(tn::gtkFixture::wait([&]{return !edit(edit,sharingPage)&&frame(frame,sharingPage,"new fixture");}));
        auto* newRow=gtk_widget_get_ancestor(lookup("new fixture"),GTK_TYPE_LIST_BOX_ROW);
        auto* stopNew=gtk_widget_get_ancestor(frame(frame,newRow,"Stop sharing"),GTK_TYPE_BUTTON);
        assert(stopNew&&gtk_widget_is_sensitive(stopNew));g_signal_emit_by_name(stopNew,"clicked");
        assert(tn::gtkFixture::wait([&]{return !frame(frame,sharingPage,"new fixture");}));
        assert(g_file_test((std::string(g_get_home_dir())+"/selected share/keep.txt").c_str(),G_FILE_TEST_EXISTS));
        lookup("fixture");
        lookup("http://100.100.100.100:8080/");
        click(tn::ui::share::copyWebdav.get());
        assert(readClipboard(sharingPage)==tn::ui::share::webdavAddress);
        assert(gtk_label_get_selectable(GTK_LABEL(lookup(tn::ui::share::webdavAddress))));
        assert(!frame(frame,sharingPage,"Browse shares")&&!frame(frame,sharingPage,"Mount options"));
        lookup("fixture");
        auto* stop=actionable("Stop sharing",GTK_TYPE_BUTTON);
        g_signal_emit_by_name(stop,"clicked");
        assert(!gtk_widget_is_sensitive(stop)); // no duplicate operations while pending
        assert(tn::gtkFixture::wait([&]{assert(!frame(frame,sharingPage,"Confirm"));return frame(frame,sharingPage,tn::ui::share::noFolders.get());}));
        assert(!frame(frame,sharingPage,"fixture")&&!frame(frame,sharingPage,"Stop sharing"));
    }
    assert(g_list_model_get_n_items(gtk_window_get_toplevels())==windowCount);
    gtk_stack_set_visible_child_name(stack,"settings");
    savePage(core.window,"settings");
    if(g_getenv("TN_TEST_WORKSPACE_PREVIEW")){
        auto sm=adw_style_manager_get_for_display(gtk_widget_get_display(GTK_WIDGET(core.window)));
        auto saved=core.model;
        tn::Network n;n.online=true;n.hasAccount=true;n.identity="42:fixture";n.backend="Running";n.pc="100.64.0.1";n.ipv6="fd7a:115c:a1e0::1";n.accountEmail="demo@example.test";
        n.peers={{"42:one","100.64.0.2","Pixel 9 Pro",true},{"42:two","100.64.0.3","Ubuntu desktop"}};n.offlinePeers={{"42:three","100.64.0.4","Windows Studio"}};n.prefs=tn::NetworkPrefs{};
        core.model=tn::ui::Devices::from(std::move(n));core.settings.selectedPeers={"42:one","42:three"};core.settings.sendMode=tn::SendMode::Checked;core.applyNetworkUi();
        gtk_stack_set_visible_child_name(stack,"home");
        gtk_window_set_default_size(core.window,920,760);adw_style_manager_set_color_scheme(sm,ADW_COLOR_SCHEME_FORCE_LIGHT);
        savePage(core.window,"home");core.settings.sendMode=tn::SendMode::ChooseEachTime;core.applyNetworkUi();
        savePage(core.window,"home-choose");core.settings.sendMode=tn::SendMode::Checked;core.applyNetworkUi();
        adw_style_manager_set_color_scheme(sm,ADW_COLOR_SCHEME_FORCE_DARK);savePage(core.window,"home-dark");
        adw_style_manager_set_color_scheme(sm,ADW_COLOR_SCHEME_FORCE_LIGHT);gtk_window_set_default_size(core.window,360,620);
        savePage(core.window,"home-compact");
        auto* homeScroll=GTK_SCROLLED_WINDOW(gtk_stack_get_visible_child(stack));
        auto* homeAdjust=gtk_scrolled_window_get_vadjustment(homeScroll);
        gtk_adjustment_set_value(homeAdjust,gtk_adjustment_get_upper(homeAdjust)-gtk_adjustment_get_page_size(homeAdjust));
        savePage(core.window,"home-compact-devices");gtk_adjustment_set_value(homeAdjust,0);
        gtk_window_set_default_size(core.window,920,690);
        gtk_stack_set_visible_child_name(stack,"settings");core.model=std::move(saved);core.settings.selectedPeers.clear();core.settings.sendMode=tn::SendMode::ChooseEachTime;core.applyNetworkUi();
    }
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
        gtk_stack_set_visible_child_name(stack,"home");checkPalette(core,dark);gtk_stack_set_visible_child_name(stack,"settings");
    }
    assert(core.picker.open({},{}));core.picker.devicesUpdated(core.model);
    savePage(core.window,"device-picker");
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
    assert(core.settings.selectedPeers.empty());
    gtk_window_present(core.window);
    gtk_stack_set_visible_child_name(stack,"settings");
    core.model.serviceReady=true;core.serviceConflict=true;core.applyNetworkUi();
    assert(gtk_widget_get_sensitive(core.accountButton) && gtk_widget_get_sensitive(core.coreUpdateButton));
    core.serviceConflict=false;core.model.state=tn::ui::State::Offline;core.model.signedIn=false;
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
    assert(!core.window&&!core.toastOverlay&&!core.homeDevices&&core.pageBodies.empty());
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
    assert(core.window&&core.homeDevices&&core.pageBodies.size()==4);
    core.applySettingsUi();core.applyNetworkUi();gtk_window_present(core.window);
    auto lastStack=GTK_STACK(g_object_get_data(G_OBJECT(core.window),"tn-workspace-stack"));
    assert(core.picker.open({},{}));gtk_stack_set_visible_child_name(lastStack,"settings");
    assert(!core.picker.window()&&gtk_stack_get_child_by_name(lastStack,"send-target"));
    core.shutdown();assert(!core.window);tn::gtkFixture::drain();g_object_unref(app);
}
