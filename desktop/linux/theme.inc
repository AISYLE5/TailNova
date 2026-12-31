// SPDX-License-Identifier: BSD-3-Clause
// This provider is installed on TailNova's display only. Do not change the
// user's GNOME accent, shell, file portal or other applications.
string paletteCss(bool dark){
    const auto& p=dark?ui::dark:ui::light;
    string css;auto add=[&](const char* label,unsigned color){char text[96];std::snprintf(text,sizeof text,"@define-color %s #%06x;\n",label,color);css+=text;};
    add("tn_bg",p.bg);add("tn_panel",p.panel);add("tn_sidebar",p.sidebar);
    add("tn_text",p.ink);add("tn_muted",p.muted);add("tn_edge",p.line);
    add("tn_warning",p.warning);add("tn_raised",p.raised);
    add("tn_focus",p.focus);add("tn_pressed",p.pressed);add("tn_subtle",p.subtle);
    add("tn_control",p.tint);add("tn_hover",p.line);add("tn_active",p.tint);add("tn_accent",p.accent);
    add("tn_primary_fill",p.button);add("tn_primary_hover",p.hoverButton);add("tn_inverse",p.onButton);
    add("tn_online",p.good);add("tn_error",p.bad);return css;
}
constexpr auto styleSheet = R"CSS(
.tn-window.tn-progress {background-color:@tn_panel;}
.tn-window.tn-progress label.tn-meta {color:@tn_muted;font-size:13px;}
.tn-window.tn-progress label.tn-meta.success {color:@tn_online;}
.tn-window.tn-progress label.tn-meta.error {color:@tn_error;}
.tn-window.tn-progress button {background:transparent;border:none;box-shadow:none;color:@tn_muted;font-size:13px;font-weight:normal;min-width:24px;min-height:24px;padding:0 4px;}
.tn-window.tn-progress button:hover {background:@tn_control;}
.tn-window.tn-progress button:active {background:@tn_edge;}
.tn-progress progressbar trough,.tn-progress progressbar progress {background:@tn_edge;border:none;box-shadow:none;min-height:3px;}
.tn-progress progressbar progress {background:@tn_accent;}
.tn-progress progressbar.tn-progress-success progress {background:@tn_online;}
.tn-window label.tn-policy-address link { color: @tn_text; text-decoration-line: underline; }
.tn-window .tn-empty {padding:16px 14px; background:@tn_panel; border-radius:10px; border:1px solid @tn_edge;}
.tn-window button.tn-action {padding:5px 12px; border-radius:8px;}
.tn-window .tn-share-list > row:selected { background-color: @tn_active; color: @tn_text; }

.tn-window, .tn-window headerbar, .tn-window toolbarview { background-color: @tn_bg; color: @tn_text; }
.tn-window .boxed-list, .tn-window popover > contents {
  background-color: @tn_panel; color: @tn_text; border-color: @tn_edge;
}
.tn-window popover > contents {background-color:@tn_raised;border-radius:10px;}
.tn-window .boxed-list > row { background-color: transparent; color: @tn_text; }
.tn-window .boxed-list > row.activatable:hover, .tn-window modelbutton:hover { background-color: @tn_control; }
.tn-window .subtitle { color: @tn_muted; }
.tn-window button, .tn-window button.suggested-action, .tn-window button.destructive-action {
  background-image: none; background-color: @tn_control; color: @tn_text;
  border-color: @tn_edge; box-shadow: none;
}
.tn-window button:hover { background-color: @tn_hover; }
.tn-window button:active, .tn-window button:checked { background-color: @tn_active; }
.tn-window switch { background-image: none; background-color: @tn_muted; color: @tn_panel; }
.tn-window switch:checked, .tn-window check:checked, .tn-window radio:checked {
  background-image: none; background-color: @tn_primary_fill; color: @tn_inverse; border-color: @tn_primary_fill;
}
.tn-window switch slider { background-image: none; background-color: @tn_panel; }
.tn-window switch:checked slider { background-color: @tn_inverse; }
.tn-window :focus-visible { outline-color: @tn_focus; }
.tn-window selection { background-color: @tn_accent; color: @tn_inverse; }
.tn-window .tn-page button, .tn-window button.tn-nav-button, .tn-window button.tn-global-refresh {
  transition:background-color 140ms ease-out,color 140ms ease-out,border-color 140ms ease-out;
}
.tn-group-title {font-size:14px; font-weight:600; color:@tn_muted;}
.tn-window list.tn-section-card {background-color:@tn_panel; border-radius:10px; border:1px solid @tn_edge; box-shadow:none;}
.tn-window list.tn-section-card .subtitle {color:@tn_muted; opacity:1;}
.tn-window list.tn-section-card button {background-color:@tn_bg; border-radius:8px; border-color:@tn_edge;}
.tn-window list.tn-section-card button:hover {background-color:@tn_hover;}
.tn-window list.tn-section-card button.tn-primary {background-color:@tn_primary_fill; color:@tn_inverse;}
.tn-window list.tn-section-card button.tn-primary:disabled {background-color:@tn_control;color:@tn_muted;}
.tn-window list.tn-refreshing button:disabled {opacity:1;}
.tn-window list.tn-refreshing .tn-share-head button.tn-primary:disabled {background-color:@tn_primary_fill;color:@tn_inverse;}
.tn-window list.tn-section-card button.tn-primary:hover {background-color:@tn_primary_hover;}
.tn-window list.tn-section-card button.tn-quiet {background:@tn_subtle;color:@tn_accent;}
.tn-window list.tn-section-card button.tn-quiet:hover {background:@tn_control;}
.tn-window list.tn-section-card button.tn-quiet:disabled {color:@tn_muted;}
.tn-window list.tn-section-card button.tn-primary:active {background:@tn_pressed;}
.tn-window list.tn-section-card button.tn-share-danger,.tn-window button.tn-danger {color:@tn_error;}
.tn-window list.tn-section-card button.tn-share-danger:hover,.tn-window button.tn-danger:hover {background:alpha(@tn_error,0.10);}
.tn-window list.tn-section-card button.tn-share-danger:active,.tn-window button.tn-danger:active {background:alpha(@tn_error,0.18);}
.tn-window list.tn-section-card row:disabled .subtitle {opacity:1;color:@tn_muted;}
.tn-window list.tn-section-card row.tn-pending:disabled box,
.tn-window list.tn-section-card row.tn-pending:disabled label {opacity:1;}
.tn-window list.tn-section-card row.tn-pending:disabled .subtitle {color:@tn_warning;font-weight:600;}
.tn-window list.tn-section-card row.activatable:hover {background:@tn_subtle;}
.tn-window list.tn-section-card row.activatable:active {background:@tn_control;}
.tn-window list.tn-section-card button.tn-share-danger:disabled {color:@tn_muted;}
.tn-window list.tn-section-card .tn-share-actions button {padding:4px 8px;}
.tn-window list.tn-share-list {background:transparent;border:none;}
.tn-window list.tn-share-list > row {background:@tn_panel;border:none;border-bottom:1px solid @tn_edge;border-radius:0;padding:0;}
.tn-window list.tn-share-list > row.tn-share-head {background:transparent;padding-bottom:10px;border:none;}
.tn-window list.tn-share-list > row.tn-share-head + row {border-top-left-radius:10px;border-top-right-radius:10px;}
.tn-window list.tn-share-list > row.tn-last-folder,.tn-window list.tn-share-list > row:last-child {border-bottom-left-radius:10px;border-bottom-right-radius:10px;}
.tn-window list.tn-share-list > row.tn-connection {border:1px solid @tn_edge;border-radius:10px;}
.tn-window .tn-folder-name {font-weight:600;min-height:30px;}
.tn-window .tn-folder-path {font-size:13px;color:@tn_muted;min-height:19px;}
.tn-window list.tn-share-list button.tn-rename,.tn-window list.tn-share-list button.tn-stop {background:transparent;color:@tn_accent;font-weight:500;}
.tn-window list.tn-share-list button.tn-stop {color:@tn_muted;}
.tn-window list.tn-share-list button.tn-rename:hover {background:@tn_control;}
.tn-window list.tn-share-list button.tn-stop:hover {background:alpha(@tn_error,0.08);color:@tn_error;}
.tn-window .tn-share-form entry {background:@tn_bg;color:@tn_text;border-color:@tn_edge;min-height:30px;padding:0 6px;border-radius:7px;}
.tn-window .tn-share-form entry:focus-within {outline-color:@tn_focus;}
.tn-window .tn-share-form entry.error {outline-color:@tn_error;color:@tn_error;}
.tn-window .tn-access {font-size:12px;color:@tn_online;}
.tn-window .tn-address-slot {color:@tn_muted;font-family:monospace;font-size:13px;}
.tn-window list.tn-section-card .title {font-weight:600;}
.tn-window list.tn-section-card .subtitle {font-weight:400;font-size:0.94em;}
.tn-window .tn-device-options {padding:2px 12px 10px;}
.tn-window .tn-send-mode {background:transparent;padding:0;}
.tn-window list.tn-section-card button.tn-mode-choice {background:@tn_panel;color:@tn_muted;border:none;border-radius:8px;box-shadow:none;padding:5px 8px;font-size:13px;font-weight:400;}
.tn-window list.tn-section-card button.tn-mode-choice:hover {background:@tn_bg;}
.tn-window list.tn-section-card button.tn-mode-choice:checked {background:@tn_control;color:@tn_accent;}
.tn-window .tn-sidebar {background-color:@tn_sidebar;border-right:1px solid @tn_edge;padding:8px 6px;}
.tn-sidebar .tn-brand {font-size:16px;font-weight:700;}
.tn-sidebar .tn-nav-version {font-size:12px;color:@tn_muted;}
.tn-window button.tn-nav-button {transition:none;background:@tn_sidebar;border:none;box-shadow:none;border-radius:8px;padding:8px 8px 8px 11px;font-weight:400;}
.tn-window button.tn-nav-button:hover {background:@tn_bg;}
.tn-window button.tn-nav-button:not(.tn-nav-selected) drawingarea {color:@tn_muted;}
.tn-window button.tn-nav-button.tn-nav-selected {background:@tn_control;color:@tn_accent;font-weight:700;}
.tn-window headerbar windowcontrols button {background:transparent;border:none;}
.tn-window headerbar windowcontrols button:hover {background:@tn_control;}
.tn-window button.tn-files {background:@tn_panel;color:@tn_accent;border-radius:8px;padding:6px 14px;font-weight:600;}
.tn-window button.tn-files:hover {background:@tn_control;}
.tn-window button.tn-files:active {background:@tn_edge;}
.tn-window button.tn-send {background:@tn_primary_fill;color:@tn_inverse;border-radius:8px;padding:6px 16px;}
.tn-window button.tn-send:hover {background:@tn_primary_hover;}
.tn-window button.tn-send:active {background:@tn_pressed;}
.tn-window button.tn-files:disabled,.tn-window button.tn-send:disabled {background:@tn_edge;color:@tn_muted;opacity:1;}
.tn-window .tn-home-card {padding:4px 0 10px;border-bottom:1px solid @tn_edge;}
.tn-window .tn-meta {color:@tn_muted;font-size:0.94em;}
.tn-window list.tn-section-card row.tn-failed .subtitle {color:@tn_error;}
.tn-window .tn-peer-switch {margin-left:12px;}
.tn-window .tn-home-title {font-size:16px;font-weight:600;}
.tn-window .tn-page-title {font-size:21px;font-weight:700;}
.tn-window .tn-page-title.compact {font-size:16px;}
.tn-window list.tn-section-card row:disabled {opacity:1;color:@tn_muted;}
.tn-window .tn-folder,.tn-window .tn-row-icon,.tn-window .tn-peer-icon {color:@tn_accent;background:@tn_control;padding:7px;border-radius:8px;}
.tn-window .tn-row-icon:disabled,.tn-window .tn-peer-icon.offline {opacity:1;color:@tn_muted;background:@tn_subtle;}
.tn-window .tn-send-picker {padding:14px;}
.tn-window .tn-send-picker-title {font-size:20px;font-weight:650;}

.tn-window button.tn-global-refresh {background:transparent;color:@tn_muted;border:none;border-radius:8px;padding:5px 9px;font-weight:400;}
.tn-window button.tn-global-refresh:hover {background:@tn_control;color:@tn_accent;}
.tn-dot { font-size: 11px; }
.tn-dot-online { color: @tn_online; }
.tn-dot-offline { color: @tn_muted; }
.tn-dot-error { color: @tn_error; }
.tn-page list.boxed-list > row { border: none; box-shadow: none; }
.tn-page list.tn-section-card > row + row {border-top:1px solid @tn_edge;}
)CSS";


void refreshPalette(AdwStyleManager* manager, GParamSpec*, GtkCssProvider* provider) {
    // High Contrast is an explicit accessibility choice; respect its system colors.
    string css = adw_style_manager_get_high_contrast(manager) ?
        ".tn-nav-selected, .tn-mode-choice:checked {font-weight:bold;}" :
        paletteCss(adw_style_manager_get_dark(manager)) + styleSheet;
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(provider, css.c_str());
#else
    gtk_css_provider_load_from_data(provider, css.c_str(), -1);
#endif
}
void installStyle() {
    auto* display=gdk_display_get_default();
    if(!display||g_object_get_data(G_OBJECT(display),"tn-style-installed"))return;
    g_object_set_data(G_OBJECT(display),"tn-style-installed",GINT_TO_POINTER(1));
    auto* manager=adw_style_manager_get_for_display(display);
    auto* provider=gtk_css_provider_new();
    refreshPalette(manager,nullptr,provider);
    g_signal_connect_object(manager,"notify::dark",G_CALLBACK(refreshPalette),provider,G_CONNECT_DEFAULT);
    g_signal_connect_object(manager,"notify::high-contrast",G_CALLBACK(refreshPalette),provider,G_CONNECT_DEFAULT);
    gtk_style_context_add_provider_for_display(display,GTK_STYLE_PROVIDER(provider),GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}
