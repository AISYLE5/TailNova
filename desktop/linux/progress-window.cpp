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
        std::atomic_bool pending=false,show=false;
        explicit Dispatch(View* owner):owner(owner){}
    };
    struct Row {
        GtkWidget *card=nullptr,*name=nullptr,*status=nullptr,*bar=nullptr,*detail=nullptr,*speed=nullptr,*cancel=nullptr;
    };
    ProgressBook& book;
    GtkApplication* app;
    std::shared_ptr<Dispatch> dispatch=std::make_shared<Dispatch>(this);
    GtkWindow* win=nullptr;
    GtkWidget *summary=nullptr,*list=nullptr;
    std::map<uint64_t,Row> rows;
    guint hide=0,speedTimer=0;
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
        book.onChange([weak](bool show){
            auto d=weak.lock();if(!d)return;
            if(show)d->show=true;
            if(!d->pending.exchange(true)){
                auto* keep=new std::shared_ptr<Dispatch>(std::move(d));
                g_idle_add_full(G_PRIORITY_DEFAULT,+[](gpointer ptr)->gboolean{
                    auto d=*static_cast<std::shared_ptr<Dispatch>*>(ptr);
                    d->pending=false;
                    if(d->owner)d->owner->update(d->show.exchange(false));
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
    }
    void dismiss(){stopTimers();gtk_widget_set_visible(GTK_WIDGET(win),FALSE);}
    static GtkWidget* label(GtkWidget* box,const string& text,const char* style=nullptr,bool expand=true){
        auto w=gtk_label_new(text.c_str());gtk_label_set_xalign(GTK_LABEL(w),expand?0:1);
        gtk_label_set_ellipsize(GTK_LABEL(w),PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(w,expand);
        if(style)gtk_widget_add_css_class(w,style);
        gtk_box_append(GTK_BOX(box),w);return w;
    }
    static void set(GtkWidget* w,const string& text){gtk_label_set_text(GTK_LABEL(w),text.c_str());}
    void create(){
        if(win)return;
        win=GTK_WINDOW(gtk_application_window_new(app));
        gtk_window_set_title(win,tr("发送进度","Send progress"));
        gtk_window_set_icon_name(win,"tailnova");
        // Independent notification; do not present or resize the settings window.
        // Wayland compositors decide placement/stacking for standalone toplevels.
        gtk_window_set_decorated(win,FALSE);gtk_window_set_resizable(win,FALSE);
        gtk_window_set_hide_on_close(win,TRUE);gtk_window_set_default_size(win,400,-1);
        gtk_widget_add_css_class(GTK_WIDGET(win),"tn-window");
        auto box=gtk_box_new(GTK_ORIENTATION_VERTICAL,6);
        for(auto margin:{gtk_widget_set_margin_start,gtk_widget_set_margin_end,gtk_widget_set_margin_top,gtk_widget_set_margin_bottom})margin(box,12);
        gtk_widget_set_size_request(box,376,-1);gtk_window_set_child(win,box);
        auto header=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);gtk_box_append(GTK_BOX(box),header);
        label(header,tr("发送进度","Send progress"),"heading");
        summary=label(header,"","dim-label",false);
        auto close=gtk_button_new_with_label(tr("隐藏","Hide"));gtk_widget_add_css_class(close,"flat");
        gtk_box_append(GTK_BOX(header),close);
        g_signal_connect_swapped(close,"clicked",G_CALLBACK(+[](View* self){self->dismiss();}),this);
        g_signal_connect(win,"close-request",G_CALLBACK(+[](GtkWindow*,gpointer data)->gboolean{
            static_cast<View*>(data)->dismiss();return TRUE;
        }),this);
        list=gtk_box_new(GTK_ORIENTATION_VERTICAL,6);gtk_box_append(GTK_BOX(box),list);
#if defined(TN_PROGRESS_X11) && defined(GDK_WINDOWING_X11)
        nativeNotification();
#endif
    }
    Row createRow(uint64_t id){
        Row row;
        row.card=gtk_box_new(GTK_ORIENTATION_VERTICAL,0);gtk_widget_add_css_class(row.card,"tn-progress-card");
        auto inner=gtk_box_new(GTK_ORIENTATION_VERTICAL,3);
        for(auto margin:{gtk_widget_set_margin_start,gtk_widget_set_margin_end,gtk_widget_set_margin_top,gtk_widget_set_margin_bottom})margin(inner,8);
        gtk_box_append(GTK_BOX(row.card),inner);gtk_box_append(GTK_BOX(list),row.card);
        auto top=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);gtk_box_append(GTK_BOX(inner),top);
        row.name=label(top,"","heading");
        row.cancel=gtk_button_new_with_label(tr("取消","Cancel"));gtk_widget_add_css_class(row.cancel,"flat");
        gtk_box_append(GTK_BOX(top),row.cancel);
        struct Action {View* view;uint64_t id;};
        g_signal_connect_data(row.cancel,"clicked",G_CALLBACK(+[](GtkButton*,gpointer data){
            auto action=static_cast<Action*>(data);action->view->book.cancel(action->id);
        }),new Action{this,id},+[](gpointer data,GClosure*){delete static_cast<Action*>(data);},G_CONNECT_DEFAULT);
        row.status=label(inner,"","dim-label");
        row.bar=gtk_progress_bar_new();gtk_box_append(GTK_BOX(inner),row.bar);
        auto bottom=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);gtk_box_append(GTK_BOX(inner),bottom);
        row.detail=label(bottom,"","dim-label");
        row.speed=label(bottom,"","heading",false);
        return row;
    }
    void updateRow(Row& ui,const SendInfo& data){
        set(ui.name,data.file.empty()?data.label:data.file);
        gtk_widget_set_tooltip_text(ui.name,(data.file.empty()?data.label:data.file).c_str());
        auto phase=sendPhaseLabel(data),status=data.target.empty()?phase:data.target+" · "+phase;
        set(ui.status,status);
        if(data.phase==SendPhase::Failed)gtk_widget_add_css_class(ui.status,"error");
        else gtk_widget_remove_css_class(ui.status,"error");
        gtk_widget_set_visible(ui.cancel,data.cancellable());
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(ui.bar),data.fraction().value_or(0));
        if(data.phase==SendPhase::Complete)gtk_widget_add_css_class(ui.bar,"tn-progress-success");
        else gtk_widget_remove_css_class(ui.bar,"tn-progress-success");
        gtk_accessible_update_property(GTK_ACCESSIBLE(ui.bar),GTK_ACCESSIBLE_PROPERTY_LABEL,phase.c_str(),-1);
        auto detail=sendDetail(data),speed=sendSpeed(data);
        set(ui.detail,detail);gtk_widget_set_tooltip_text(ui.detail,detail.c_str());
        set(ui.speed,speed);gtk_widget_set_visible(ui.speed,!speed.empty());
    }
    void update(bool reveal,bool requested=false){
        if(requested)manual=true;
        else if(reveal)manual=false;
        stopTimers();
        if((reveal||requested)&&!locked)create();
        if(!win||(!gtk_widget_get_visible(GTK_WIDGET(win))&&!(reveal||requested)))return;
        size_t limit=4;
        if(auto surface=gtk_native_get_surface(GTK_NATIVE(win))){
            if(auto monitor=gdk_display_get_monitor_at_surface(gdk_surface_get_display(surface),surface)){
                GdkRectangle bounds{};gdk_monitor_get_geometry(monitor,&bounds);
                limit=size_t(std::clamp((bounds.height-68)/112,1,4));
            }
        }
        auto listing=book.listing(limit,manual);
        string title;
        if(listing.active||listing.queued){
            title=std::to_string(listing.active)+tr(" 发送中"," sending")+" · "+std::to_string(listing.queued)+tr(" 等待"," queued");
            if(listing.hidden)title+=" · +"+std::to_string(listing.hidden);
        }else title=listing.rows.empty()?tr("暂无任务","No sends"):tr("最近发送","Recent sends");
        set(summary,title);
        for(auto it=rows.begin();it!=rows.end();){
            auto found=std::find_if(listing.rows.begin(),listing.rows.end(),[&](const SendInfo& row){return row.id==it->first;});
            if(found==listing.rows.end()){gtk_box_remove(GTK_BOX(list),it->second.card);it=rows.erase(it);}else ++it;
        }
        GtkWidget* previous=nullptr;
        for(const auto& data:listing.rows){
            auto it=rows.find(data.id);
            if(it==rows.end())it=rows.emplace(data.id,createRow(data.id)).first;
            auto& row=it->second;updateRow(row,data);
            gtk_box_reorder_child_after(GTK_BOX(list),row.card,previous);previous=row.card;
        }
        if((reveal||requested)&&!locked){
#if defined(TN_PROGRESS_X11) && defined(GDK_WINDOWING_X11)
            if(!requested&&!gtk_widget_get_visible(GTK_WIDGET(win)))if(auto surface=gtk_native_get_surface(GTK_NATIVE(win));surface&&GDK_IS_X11_SURFACE(surface))
                gdk_x11_surface_set_user_time(surface,0); // an automatic notification never asks for input focus
#endif
            gtk_widget_set_visible(GTK_WIDGET(win),TRUE);
        }
        if(requested&&!locked)gtk_window_present(win);
        if(!manual&&!listing.active&&!listing.queued&&!listing.failed&&!listing.rows.empty()){
            hide=g_timeout_add(2600,+[](gpointer ptr)->gboolean{
                auto self=static_cast<View*>(ptr);self->hide=0;self->dismiss();return G_SOURCE_REMOVE;
            },this);
        }
        if(std::any_of(listing.rows.begin(),listing.rows.end(),[](const SendInfo& row){return row.speed.has_value();})){
            speedTimer=g_timeout_add(1000,+[](gpointer ptr)->gboolean{
                auto self=static_cast<View*>(ptr);self->speedTimer=0;self->update(false);return G_SOURCE_REMOVE;
            },this);
        }
    }
};
ProgressWindow::ProgressWindow(GtkApplication* app):view(std::make_unique<View>(book,app)){}
ProgressWindow::~ProgressWindow()=default;
void ProgressWindow::show(){view->update(true,true);}
} // namespace tn
