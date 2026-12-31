// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/icons.hpp"
#include <gtk/gtk.h>

namespace tn {
inline void setIcon(GtkWidget* widget,ui::Icon symbol){
    auto value=GINT_TO_POINTER(int(symbol)+1);
    if(g_object_get_data(G_OBJECT(widget),"tn-icon")==value)return;
    g_object_set_data(G_OBJECT(widget),"tn-icon",value);
    gtk_widget_queue_draw(widget);
}
inline GtkWidget* makeIcon(ui::Icon symbol){
    auto icon=gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(icon),18);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(icon),18);
    gtk_widget_set_valign(icon,GTK_ALIGN_CENTER);
    gtk_widget_set_can_target(icon,FALSE);
    setIcon(icon,symbol);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(icon),+[](GtkDrawingArea* area,cairo_t* cr,int w,int h,gpointer){
        GdkRGBA ink{};
        gtk_widget_get_color(GTK_WIDGET(area),&ink);
        gdk_cairo_set_source_rgba(cr,&ink);
        cairo_translate(cr,(w-18)/2.,(h-18)/2.);
        cairo_set_line_width(cr,1.5);
        cairo_set_line_cap(cr,CAIRO_LINE_CAP_ROUND);
        auto symbol=ui::Icon(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(area),"tn-icon"))-1);
        ui::drawIcon(symbol,[&](double a,double b,double c,double d){
            cairo_move_to(cr,a,b);cairo_line_to(cr,c,d);
        },[&](double a,double b,double c,double d,double r){
            cairo_new_sub_path(cr);
            cairo_arc(cr,c-r,b+r,r,-G_PI_2,0);
            cairo_arc(cr,c-r,d-r,r,0,G_PI_2);
            cairo_arc(cr,a+r,d-r,r,G_PI_2,G_PI);
            cairo_arc(cr,a+r,b+r,r,G_PI,3*G_PI_2);
            cairo_close_path(cr);
        });
        cairo_stroke(cr);
    },nullptr,nullptr);
    return icon;
}
inline void buttonIcon(GtkWidget* button,ui::Icon icon){
    auto* content=gtk_box_new(GTK_ORIENTATION_HORIZONTAL,6);
    auto* caption=gtk_label_new(gtk_button_get_label(GTK_BUTTON(button)));
    gtk_box_append(GTK_BOX(content),makeIcon(icon));
    gtk_box_append(GTK_BOX(content),caption);
    gtk_widget_set_halign(content,GTK_ALIGN_CENTER);
    gtk_button_set_child(GTK_BUTTON(button),content);
}
} // namespace tn
