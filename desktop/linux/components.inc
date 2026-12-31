// SPDX-License-Identifier: BSD-3-Clause
// Each shared group uses one native rounded card; row widgets stay intact.
GtkWidget* addCard(GtkWidget* page) {
    GtkWidget* list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(list, "boxed-list");
    gtk_widget_add_css_class(list, "tn-section-card");
    gtk_widget_set_hexpand(list, TRUE);
    gtk_box_append(GTK_BOX(page), list);
    return list;
}

GtkWidget* button(const char* label, GCallback callback, Core* core, const char* css = nullptr) {
    GtkWidget* result = gtk_button_new_with_label(label);
    if (css) gtk_widget_add_css_class(result, css);
    g_signal_connect(result, "clicked", callback, core);
    return result;
}

GtkWidget* textLabel(const char* value,const char* css=nullptr){
    auto* label=gtk_label_new(value);gtk_label_set_xalign(GTK_LABEL(label),0);
    gtk_label_set_ellipsize(GTK_LABEL(label),PANGO_ELLIPSIZE_END);
    if(css)gtk_widget_add_css_class(label,css);
    return label;
}
void addRowIcon(Core& core,GtkWidget* row,ui::Control control,GtkWidget* action){
    auto icon=makeIcon(ui::controlIcon(control));
    gtk_widget_add_css_class(icon,"tn-row-icon");
    if(action)g_object_bind_property(action,"sensitive",icon,"sensitive",G_BINDING_SYNC_CREATE);
    adw_action_row_add_prefix(ADW_ACTION_ROW(row),icon);
    core.rowIcons.push_back(icon);
}
