// SPDX-License-Identifier: BSD-3-Clause
#include "progress-window.hpp"
#include <adwaita.h>
#if defined(TN_PROGRESS_X11) && defined(GDK_WINDOWING_X11)
#include <gdk/x11/gdkx.h>
#include <X11/Xatom.h>
#endif

namespace tn {
struct ProgressWindow::View {
    struct Dispatch {
        View* owner;
        std::atomic_bool pending=false,show=false,urgent=false,dirty=false,deferred=false,visible=false;
        explicit Dispatch(View* owner):owner(owner){}
    };
    struct Row {
        GtkWidget *card=nullptr,*name=nullptr,*status=nullptr,*bar=nullptr,*detail=nullptr,*speed=nullptr,*cancel=nullptr;
        std::optional<SendPhase> phase;
        string target;
    };
    ProgressBook& book;
    GtkApplication* app;
    std::shared_ptr<Dispatch> dispatch=std::make_shared<Dispatch>(this);
    GtkWindow* win=nullptr;
    GtkWidget *empty=nullptr,*summary=nullptr,*list=nullptr,*previousPage=nullptr,*nextPage=nullptr;
    size_t offset=0,pageSize=4;
    std::map<uint64_t,Row> rows;
    guint hide=0,speedTimer=0,updateTimer=0;
    int64_t lastRender=0;
    static constexpr int updateInterval=100;
    bool manual=false;
#if defined(TN_PROGRESS_X11) && defined(GDK_WINDOWING_X11)
    std::optional<std::pair<int,int>> position;
    void placeX11(GdkSurface* surface,int width,int height){
        if(!GDK_IS_X11_SURFACE(surface)||width<=1||height<=1)return;
        auto display=gdk_surface_get_display(surface);
        auto monitor=gdk_display_get_monitor_at_surface(display,surface);
        if(!monitor)return;
        GdkRectangle work{};gdk_x11_monitor_get_workarea(monitor,&work);
        int scale=gdk_surface_get_scale_factor(surface);
        int x=std::max(work.x,work.x+work.width-width-14)*scale;
        int y=std::max(work.y,work.y+work.height-height-14)*scale;
        auto next=std::pair{x,y};
        if(position==next)return;
        position=next;
        auto dpy=gdk_x11_display_get_xdisplay(display);
        XMoveWindow(dpy,gdk_x11_surface_get_xid(surface),x,y);
        XFlush(dpy);
    }
    void nativeNotification(){
        gtk_widget_realize(GTK_WIDGET(win));
        auto surface=gtk_native_get_surface(GTK_NATIVE(win));
        if(!surface||!GDK_IS_X11_SURFACE(surface))return;
        gdk_x11_surface_set_skip_taskbar_hint(surface,TRUE);
        gdk_x11_surface_set_skip_pager_hint(surface,TRUE);
        g_signal_connect(surface,"layout",G_CALLBACK(+[](GdkSurface* s,int w,int h,gpointer data){
            static_cast<View*>(data)->placeX11(s,w,h);
        }),this);
        g_signal_connect(win,"map",G_CALLBACK(+[](GtkWidget* widget,gpointer data){
            auto self=static_cast<View*>(data);
            auto s=gtk_native_get_surface(GTK_NATIVE(widget));
            auto dpy=gdk_x11_display_get_xdisplay(gdk_surface_get_display(s));
            XEvent event{};event.xclient.type=ClientMessage;
            event.xclient.window=gdk_x11_surface_get_xid(s);
            event.xclient.message_type=XInternAtom(dpy,"_NET_WM_STATE",False);
            event.xclient.format=32;event.xclient.data.l[0]=1; // add, not toggle
            event.xclient.data.l[1]=long(XInternAtom(dpy,"_NET_WM_STATE_ABOVE",False));
            event.xclient.data.l[3]=1; // normal application request
            XSendEvent(dpy,DefaultRootWindow(dpy),False,SubstructureRedirectMask|SubstructureNotifyMask,&event);
            self->position.reset();
            self->placeX11(s,gdk_surface_get_width(s),gdk_surface_get_height(s));
            XFlush(dpy);
        }),this);
    }
#endif
    explicit View(ProgressBook& b,GtkApplication* a):book(b),app(a){
        std::weak_ptr<Dispatch> weak=dispatch;
        book.onChange([weak](bool show,bool urgent){
            auto d=weak.lock();if(!d)return;
            d->dirty=true;
            if(show)d->show=true;
            if(urgent)d->urgent=true;
            if((urgent||(d->visible&&!d->deferred))&&!d->pending.exchange(true)){
                auto* keep=new std::shared_ptr<Dispatch>(std::move(d));
                g_idle_add_full(G_PRIORITY_DEFAULT,+[](gpointer ptr)->gboolean{
                    auto d=*static_cast<std::shared_ptr<Dispatch>*>(ptr);
                    d->pending=false;
                    if(d->owner)d->owner->drain();
                    return G_SOURCE_REMOVE;
                },keep,+[](gpointer ptr){delete static_cast<std::shared_ptr<Dispatch>*>(ptr);});
            }
        });
    }
    ~View(){
        book.onChange({});dispatch->owner=nullptr;
        stopTimers();
        if(win){
            if(auto surface=gtk_native_get_surface(GTK_NATIVE(win)))g_signal_handlers_disconnect_by_data(surface,this);
            g_signal_handlers_disconnect_by_data(win,this);
            gtk_window_destroy(win);
        }
    }
    void stopTimers(){
        if(hide){g_source_remove(hide);hide=0;}
        if(speedTimer){g_source_remove(speedTimer);speedTimer=0;}
        if(updateTimer){g_source_remove(updateTimer);updateTimer=0;}
        dispatch->deferred=false;
    }
    void dismiss(){manual=false;offset=0;stopTimers();dispatch->visible=false;gtk_widget_set_visible(GTK_WIDGET(win),FALSE);}
    void drain(){
        if(!dispatch->dirty.load()&&!dispatch->urgent.load()&&!dispatch->show.load())return;
        auto elapsed=g_get_monotonic_time()/1000-lastRender;
        if(!dispatch->urgent.load()&&!dispatch->show.load()&&elapsed<updateInterval){
            if(!dispatch->deferred.exchange(true)){
                updateTimer=g_timeout_add(guint(updateInterval-elapsed),+[](gpointer ptr)->gboolean{
                    auto self=static_cast<View*>(ptr);self->updateTimer=0;self->dispatch->deferred=false;self->drain();return G_SOURCE_REMOVE;
                },this);
                if(!updateTimer)dispatch->deferred=false;
            }
            if(dispatch->deferred)return;
        }
        if(updateTimer){g_source_remove(updateTimer);updateTimer=0;}
        dispatch->deferred=false;dispatch->dirty=false;dispatch->urgent=false;
        update(dispatch->show.exchange(false));
    }
    static GtkWidget* label(GtkWidget* box,const string& text,const char* style=nullptr,bool expand=true){
        auto w=gtk_label_new(text.c_str());gtk_label_set_xalign(GTK_LABEL(w),expand?0:1);
        gtk_label_set_ellipsize(GTK_LABEL(w),PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(w,expand);
        if(style)gtk_widget_add_css_class(w,style);
        gtk_box_append(GTK_BOX(box),w);return w;
    }
    static bool set(GtkWidget* w,const string& text){
        if(text==gtk_label_get_text(GTK_LABEL(w)))return false;
        gtk_label_set_text(GTK_LABEL(w),text.c_str());return true;
    }
    void create(){
        if(win)return;
        win=GTK_WINDOW(gtk_application_window_new(app));
        gtk_window_set_title(win,tr("发送进度","Send progress"));
        gtk_window_set_icon_name(win,"tailnova");
        // Independent notification; do not present or resize the settings window.
        // Wayland compositors decide placement/stacking for standalone toplevels.
        gtk_window_set_decorated(win,FALSE);gtk_window_set_resizable(win,FALSE);
        gtk_window_set_hide_on_close(win,TRUE);gtk_window_set_default_size(win,360,-1);
        gtk_widget_add_css_class(GTK_WIDGET(win),"tn-window");
        gtk_widget_add_css_class(GTK_WIDGET(win),"tn-progress");
        auto keys=gtk_event_controller_key_new();
        g_signal_connect(keys,"key-pressed",G_CALLBACK(+[](GtkEventControllerKey*,guint key,guint,GdkModifierType,gpointer data)->gboolean{
            if(key!=GDK_KEY_Escape)return FALSE;
            static_cast<View*>(data)->dismiss();return TRUE;
        }),this);
        gtk_widget_add_controller(GTK_WIDGET(win),keys);
        auto box=gtk_box_new(GTK_ORIENTATION_VERTICAL,0);
        gtk_widget_set_margin_start(box,14);gtk_widget_set_margin_end(box,14);
        gtk_widget_set_margin_top(box,5);gtk_widget_set_margin_bottom(box,12);
        gtk_window_set_child(win,box);
        auto header=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);gtk_box_append(GTK_BOX(box),header);
        summary=label(header,"","tn-meta");
        previousPage=gtk_button_new_from_icon_name("go-previous-symbolic");
        nextPage=gtk_button_new_from_icon_name("go-next-symbolic");
        gtk_accessible_update_property(GTK_ACCESSIBLE(previousPage),GTK_ACCESSIBLE_PROPERTY_LABEL,tr("上一页","Previous page"),-1);
        gtk_accessible_update_property(GTK_ACCESSIBLE(nextPage),GTK_ACCESSIBLE_PROPERTY_LABEL,tr("下一页","Next page"),-1);
        gtk_box_append(GTK_BOX(header),previousPage);gtk_box_append(GTK_BOX(header),nextPage);
        g_signal_connect_swapped(previousPage,"clicked",G_CALLBACK(+[](View* self){self->offset=self->offset>=self->pageSize?self->offset-self->pageSize:0;self->manual=true;self->update(false);}),this);
        g_signal_connect_swapped(nextPage,"clicked",G_CALLBACK(+[](View* self){self->offset+=self->pageSize;self->manual=true;self->update(false);}),this);
        auto close=gtk_button_new_from_icon_name("window-minimize-symbolic");
        gtk_accessible_update_property(GTK_ACCESSIBLE(close),GTK_ACCESSIBLE_PROPERTY_LABEL,tr("隐藏","Hide"),-1);
        gtk_box_append(GTK_BOX(header),close);
        g_signal_connect_swapped(close,"clicked",G_CALLBACK(+[](View* self){self->dismiss();}),this);
        g_signal_connect(win,"close-request",G_CALLBACK(+[](GtkWindow*,gpointer data)->gboolean{
            static_cast<View*>(data)->dismiss();return TRUE;
        }),this);
        empty=label(box,tr("暂无发送任务","No transfers yet"));
        gtk_widget_set_size_request(empty,-1,36);
        list=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);gtk_box_append(GTK_BOX(box),list);
#if defined(TN_PROGRESS_X11) && defined(GDK_WINDOWING_X11)
        nativeNotification();
#endif
    }
    Row createRow(uint64_t id){
        Row row;
        row.card=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);
        gtk_box_append(GTK_BOX(list),row.card);
        auto top=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);gtk_box_append(GTK_BOX(row.card),top);
        gtk_widget_set_size_request(top,-1,24);
        row.name=label(top,"","heading");
        row.cancel=gtk_button_new_with_label(tr("取消","Cancel"));gtk_widget_add_css_class(row.cancel,"flat");
        gtk_box_append(GTK_BOX(top),row.cancel);
        struct Action {View* view;uint64_t id;};
        g_signal_connect_data(row.cancel,"clicked",G_CALLBACK(+[](GtkButton*,gpointer data){
            auto action=static_cast<Action*>(data);action->view->book.cancel(action->id);
        }),new Action{this,id},+[](gpointer data,GClosure*){delete static_cast<Action*>(data);},G_CONNECT_DEFAULT);
        row.status=label(row.card,"","tn-meta");
        row.bar=gtk_progress_bar_new();gtk_box_append(GTK_BOX(row.card),row.bar);
        auto bottom=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);gtk_box_append(GTK_BOX(row.card),bottom);
        row.detail=label(bottom,"","tn-meta");
        row.speed=label(bottom,"","tn-meta",false);
        gtk_label_set_ellipsize(GTK_LABEL(row.speed),PANGO_ELLIPSIZE_NONE);
        return row;
    }
    static void status(GtkWidget* w,const string& text,SendPhase phase){
        set(w,text);
        for(auto [value,style]:{std::pair{SendPhase::Failed,"error"},std::pair{SendPhase::Complete,"success"}}){
            if(phase==value)gtk_widget_add_css_class(w,style);
            else gtk_widget_remove_css_class(w,style);
        }
    }
    void updateRow(Row& ui,const SendInfo& data,bool single){
        auto name=data.file.empty()?data.label:data.file;
        if(set(ui.name,name)||ui.target!=data.target){
            ui.target=data.target;
            auto action=string(tr("取消发送","Cancel transfer"))+" · "+name;
            if(!ui.target.empty())action+=" · "+ui.target;
            gtk_accessible_update_property(GTK_ACCESSIBLE(ui.cancel),GTK_ACCESSIBLE_PROPERTY_LABEL,action.c_str(),-1);
        }
        gtk_widget_set_visible(ui.status,!single);
        if(!single)status(ui.status,sendStatus(data),data.phase);
        if(ui.phase!=data.phase){
            auto phase=sendPhaseLabel(data);
            if(data.phase==SendPhase::Complete)gtk_widget_add_css_class(ui.bar,"tn-progress-success");
            else gtk_widget_remove_css_class(ui.bar,"tn-progress-success");
            gtk_accessible_update_property(GTK_ACCESSIBLE(ui.bar),GTK_ACCESSIBLE_PROPERTY_LABEL,phase.c_str(),-1);
            gtk_widget_set_visible(ui.cancel,data.cancellable());
            ui.phase=data.phase;
        }
        auto fraction=data.fraction().value_or(0);
        if(gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(ui.bar))!=fraction)
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(ui.bar),fraction);
        auto detail=sendDetail(data),speed=sendSpeed(data);
        set(ui.detail,detail);
        if(set(ui.speed,speed)||gtk_widget_get_visible(ui.speed)!=!speed.empty())
            gtk_widget_set_visible(ui.speed,!speed.empty());
    }
    void update(bool reveal,bool requested=false){
        lastRender=g_get_monotonic_time()/1000;
        if(requested){manual=true;offset=0;}
        else if(reveal&&!manual)offset=0;
        if((reveal||requested)&&!locked)create();
        if(!win||(!gtk_widget_get_visible(GTK_WIDGET(win))&&!(reveal||requested))){dispatch->visible=false;return;}
        size_t limit=4;
        if(auto surface=gtk_native_get_surface(GTK_NATIVE(win))){
            if(auto monitor=gdk_display_get_monitor_at_surface(gdk_surface_get_display(surface),surface)){
                GdkRectangle bounds{};gdk_monitor_get_geometry(monitor,&bounds);
                limit=size_t(std::clamp((bounds.height-68)/112,1,4));
            }
        }
        pageSize=limit;
        auto listing=book.listing(limit,manual,offset);offset=listing.offset;
        gtk_widget_set_visible(previousPage,listing.total>limit);gtk_widget_set_visible(nextPage,listing.total>limit);
        gtk_widget_set_sensitive(previousPage,offset>0);gtk_widget_set_sensitive(nextPage,offset+limit<listing.total);
        status(summary,listing.caption(),listing.single()?listing.rows.front().phase:SendPhase::Queued);
        gtk_widget_set_visible(empty,listing.rows.empty());
        for(auto it=rows.begin();it!=rows.end();){
            auto found=std::find_if(listing.rows.begin(),listing.rows.end(),[&](const SendInfo& row){return row.id==it->first;});
            if(found==listing.rows.end()){gtk_box_remove(GTK_BOX(list),it->second.card);it=rows.erase(it);}else ++it;
        }
        GtkWidget* previous=nullptr;
        for(const auto& data:listing.rows){
            auto it=rows.find(data.id);
            if(it==rows.end())it=rows.emplace(data.id,createRow(data.id)).first;
            auto& row=it->second;updateRow(row,data,listing.single());
            if(gtk_widget_get_prev_sibling(row.card)!=previous)
                gtk_box_reorder_child_after(GTK_BOX(list),row.card,previous);
            previous=row.card;
        }
        if((reveal||requested)&&!locked){
#if defined(TN_PROGRESS_X11) && defined(GDK_WINDOWING_X11)
            if(!requested&&!gtk_widget_get_visible(GTK_WIDGET(win)))if(auto surface=gtk_native_get_surface(GTK_NATIVE(win));surface&&GDK_IS_X11_SURFACE(surface))
                gdk_x11_surface_set_user_time(surface,0); // an automatic notification never asks for input focus
#endif
            gtk_widget_set_visible(GTK_WIDGET(win),TRUE);
        }
        if(requested&&!locked)gtk_window_present(win);
        dispatch->visible=gtk_widget_get_visible(GTK_WIDGET(win));
        bool autoHide=!manual&&!listing.active&&!listing.queued&&!listing.failed&&!listing.rows.empty();
        if(autoHide&&!hide){
            hide=g_timeout_add(ProgressListing::autoHideMs,+[](gpointer ptr)->gboolean{
                auto self=static_cast<View*>(ptr);self->hide=0;self->dismiss();return G_SOURCE_REMOVE;
            },this);
        }else if(!autoHide&&hide){g_source_remove(hide);hide=0;}
        bool speed=dispatch->visible&&std::any_of(listing.rows.begin(),listing.rows.end(),[](const SendInfo& row){return row.speed.has_value();});
        if(speed&&!speedTimer){
            speedTimer=g_timeout_add(1000,+[](gpointer ptr)->gboolean{
                auto self=static_cast<View*>(ptr);self->speedTimer=0;self->update(false);return G_SOURCE_REMOVE;
            },this);
        }else if(!speed&&speedTimer){g_source_remove(speedTimer);speedTimer=0;}
    }
};
ProgressWindow::ProgressWindow(GtkApplication* app):view(std::make_unique<View>(book,app)){}
ProgressWindow::~ProgressWindow()=default;
void ProgressWindow::toggle(){
    view->dispatch->show=false;
    if(view->win&&gtk_widget_get_visible(GTK_WIDGET(view->win)))view->dismiss();
    else view->update(true,true);
}
} // namespace tn
