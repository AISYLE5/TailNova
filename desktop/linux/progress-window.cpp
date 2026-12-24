// SPDX-License-Identifier: BSD-3-Clause
#include "progress-window.hpp"
#include <adwaita.h>

namespace tn {
struct ProgressWindow::View {
    struct Dispatch {
        View* owner;
        std::atomic_bool pending=false,show=false;
        explicit Dispatch(View* owner):owner(owner){}
    };
    ProgressBook& book;
    GtkApplication* app;
    std::shared_ptr<Dispatch> dispatch=std::make_shared<Dispatch>(this);
    GtkWindow* win=nullptr;
    GtkWidget *summary=nullptr,*list=nullptr;
    guint hide=0;
    bool manual=false;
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
        if(hide)g_source_remove(hide);
        if(win)gtk_window_destroy(win);
    }
    static GtkWidget* label(GtkWidget* box,const string& text,const char* style=nullptr){
        auto w=gtk_label_new(text.c_str());gtk_label_set_xalign(GTK_LABEL(w),0);
        gtk_label_set_ellipsize(GTK_LABEL(w),PANGO_ELLIPSIZE_END);
        gtk_widget_set_hexpand(w,TRUE);
        if(style)gtk_widget_add_css_class(w,style);
        gtk_box_append(GTK_BOX(box),w);return w;
    }
    void create(){
        if(win)return;
        win=GTK_WINDOW(gtk_application_window_new(app));
        gtk_window_set_title(win,tr("发送进度","Send progress"));
        gtk_window_set_icon_name(win,"tailnova");
        gtk_window_set_hide_on_close(win,TRUE);gtk_window_set_default_size(win,420,180);
        gtk_window_set_resizable(win,TRUE);
        gtk_widget_add_css_class(GTK_WIDGET(win),"tn-window");
        auto box=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);
        for(auto margin:{gtk_widget_set_margin_start,gtk_widget_set_margin_end,gtk_widget_set_margin_top,gtk_widget_set_margin_bottom})margin(box,16);
        gtk_window_set_child(win,box);
        label(box,tr("发送进度","Send progress"),"title-1");
        summary=label(box,"","dim-label");
        list=gtk_box_new(GTK_ORIENTATION_VERTICAL,8);
        auto scroll=gtk_scrolled_window_new();
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll),TRUE);
        gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll),420);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),list);
        gtk_widget_set_vexpand(scroll,TRUE);gtk_box_append(GTK_BOX(box),scroll);
    }
    void update(bool reveal,bool requested=false){
        if(requested)manual=true;
        else if(reveal)manual=false;
        if(hide){g_source_remove(hide);hide=0;}
        if((reveal||requested)&&!locked){create();gtk_widget_set_visible(GTK_WIDGET(win),TRUE);}
        if(!win||!gtk_widget_get_visible(GTK_WIDGET(win)))return;
        auto listing=book.listing();
        string title;
        if(listing.active||listing.queued){
            title=std::to_string(listing.active)+tr(" 个发送中"," sending")+" · "+std::to_string(listing.queued)+tr(" 个等待"," queued");
            if(listing.hidden)title+=" · "+std::to_string(listing.hidden)+tr(" 个未展开"," more");
        }else title=listing.rows.empty()?tr("暂无发送任务","No sends yet"):tr("最近发送","Recent sends");
        gtk_label_set_text(GTK_LABEL(summary),title.c_str());
        while(auto child=gtk_widget_get_first_child(list))gtk_box_remove(GTK_BOX(list),child);
        for(const auto& row:listing.rows){
            auto card=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);gtk_widget_add_css_class(card,"tn-progress-card");
            auto inner=gtk_box_new(GTK_ORIENTATION_VERTICAL,4);
            for(auto margin:{gtk_widget_set_margin_start,gtk_widget_set_margin_end,gtk_widget_set_margin_top,gtk_widget_set_margin_bottom})margin(inner,10);
            gtk_box_append(GTK_BOX(card),inner);gtk_box_append(GTK_BOX(list),card);
            auto line=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8);gtk_box_append(GTK_BOX(inner),line);
            label(line,row.file.empty()?row.label:row.file,"heading");
            auto status=gtk_label_new(sendPhaseLabel(row).c_str());
            gtk_label_set_xalign(GTK_LABEL(status),1);
            if(row.phase==SendPhase::Failed)gtk_widget_add_css_class(status,"error");
            else gtk_widget_add_css_class(status,"dim-label");
            gtk_box_append(GTK_BOX(line),status);
            label(inner,row.target.empty()?row.label:row.target,"dim-label");
            auto bar=gtk_progress_bar_new();auto fraction=row.fraction();
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar),fraction.value_or(0));
            if(row.phase==SendPhase::Complete)gtk_widget_add_css_class(bar,"tn-progress-success");
            gtk_accessible_update_property(GTK_ACCESSIBLE(bar),GTK_ACCESSIBLE_PROPERTY_LABEL,sendPhaseLabel(row).c_str(),-1);
            gtk_box_append(GTK_BOX(inner),bar);
            gtk_widget_set_visible(bar,fraction.has_value());
            auto detail=label(inner,sendDetail(row),"dim-label");
            gtk_widget_set_tooltip_text(detail,sendDetail(row).c_str());
        }
        if(requested)gtk_window_present(win);
        if(!manual&&!listing.active&&!listing.queued&&!listing.failed&&!listing.rows.empty()){
            hide=g_timeout_add(2600,+[](gpointer ptr)->gboolean{
                auto self=static_cast<View*>(ptr);self->hide=0;gtk_widget_set_visible(GTK_WIDGET(self->win),FALSE);return G_SOURCE_REMOVE;
            },this);
        }
    }
};
ProgressWindow::ProgressWindow(GtkApplication* app):view(std::make_unique<View>(book,app)){}
ProgressWindow::~ProgressWindow()=default;
void ProgressWindow::show(){view->update(true,true);}
} // namespace tn
