// Real GTK controls backed by the isolated, in-memory sharing helper.
static void checkNativePicker(GtkApplication *app) {
    assert(g_getenv("TN_TEST_NATIVE_PICKER"));
    tn::Core preview(app);
    tn::buildWindow(preview, g_getenv("TN_TEST_DRIVE_HELPER"));
    gtk_window_present(preview.window);
    auto *stack = workspace(preview);
    gtk_stack_set_visible_child_name(stack, "shares");
    auto *page = gtk_stack_get_visible_child(stack);
    assert(tn::gtkFixture::wait([&] { return labelIn(page, "Add folder"); }));
    auto *add = gtk_widget_get_ancestor(labelIn(page, "Add folder"), GTK_TYPE_BUTTON);
    GtkWindow *picker = nullptr;
    auto openPicker = [&] {
        assert(gtk_widget_is_sensitive(add));
        g_signal_emit_by_name(add, "clicked");
        assert(tn::gtkFixture::wait([&] {
            auto *windows = gtk_window_get_toplevels();
            for (guint i = 0; i < g_list_model_get_n_items(windows); ++i) {
                auto *w = GTK_WINDOW(g_list_model_get_item(windows, i));
                if (GTK_IS_FILE_CHOOSER(w) && gtk_widget_get_mapped(GTK_WIDGET(w))) {
                    picker = w;
                    return true;
                }
                g_object_unref(w);
            }
            return false;
        }));
        assert(!gtk_widget_is_sensitive(add) && gtk_window_get_transient_for(picker) == preview.window);
        // The path bar queries each ancestor asynchronously, even after
        // map. Let those callbacks run before closing or replacing the path.
        tn::gtkFixture::pump(300);
    };
    openPicker();
    gtk_window_close(picker);
    g_object_unref(picker);
    picker = nullptr;
    assert(tn::gtkFixture::wait([&] { return gtk_widget_is_sensitive(add); }));
    assert(!labelIn(page, "Start sharing") && labelIn(page, "fixture"));
    openPicker();
    auto folder = g_file_new_for_path((std::string(g_get_home_dir()) + "/selected share").c_str());
    GError *error = nullptr;
    assert(gtk_file_chooser_set_file(GTK_FILE_CHOOSER(picker), folder, &error) && !error);
    assert(tn::gtkFixture::wait([&] {
        auto selected = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(picker));
        bool same = selected && g_file_equal(selected, folder);
        g_clear_object(&selected);
        return same;
    }));
    tn::gtkFixture::pump(300);
    assert(GTK_IS_DIALOG(picker));
    gtk_dialog_response(GTK_DIALOG(picker), GTK_RESPONSE_ACCEPT);
    g_object_unref(picker);
    g_object_unref(folder);
    assert(tn::gtkFixture::wait([&] { return labelIn(page, "Start sharing"); }));
    assert(labelIn(page, "fixture") && labelIn(page, tn::ui::share::webdavAddress));
    auto *cancel = gtk_widget_get_ancestor(labelIn(page, "Cancel"), GTK_TYPE_BUTTON);
    g_signal_emit_by_name(cancel, "clicked");
    assert(tn::gtkFixture::wait([&] { return gtk_widget_is_sensitive(add) && !labelIn(page, "Start sharing"); }));
    preview.shutdown();
}
static bool hasPolicyCode(GtkWidget *page) {
    return findWidget(page, [](GtkWidget *w) {
        return GTK_IS_LABEL(w) && gtk_label_get_selectable(GTK_LABEL(w)) &&
               g_str_has_prefix(gtk_label_get_text(GTK_LABEL(w)), "{\n");
    });
}

static void checkPermissions(GtkApplication *app) {
    namespace share = tn::ui::share;
    const auto cap = g_getenv("TN_TEST_CAPABILITY");
    const bool publish = !g_strcmp0(cap, "share"), access = !g_strcmp0(cap, "access");
    const bool setup = g_getenv("TN_TEST_SETUP_ONLY"), unknown = g_getenv("TN_TEST_UNAVAILABLE");
    assert(publish + access + setup + unknown == 1);

    tn::Core core(app);
    tn::buildWindow(core, g_getenv("TN_TEST_DRIVE_HELPER"));
    gtk_window_present(core.window);
    auto stack = workspace(core);
    gtk_stack_set_visible_child_name(stack, "shares");
    auto page = gtk_stack_get_visible_child(stack);
    auto has = [&](const char *text) { return labelIn(page, text) != nullptr; };
    auto expected = publish ? "fixture" : access ? share::webdavAddress :
                    setup ? share::policyUrl : share::permissionsUnknown.get();
    assert(tn::gtkFixture::wait([&] {
        if (!setup)
            assert(!has(share::policyUrl));
        return has(expected);
    }));
    for (auto text : {"Add folder", "Rename", "Stop sharing", "fixture"})
        assert(has(text) == publish);
    assert(has(share::webdavAddress) == access);
    assert(has(share::copyWebdav.get()) == access);
    assert(has(share::policyUrl) == setup && hasPolicyCode(page) == setup);
    assert(has(share::permissionsUnknown.get()) == unknown);
    assert(!has("My shares") && !has("Shared with me"));
    core.shutdown();
}

static void checkRefresh(tn::Core &core) {
    auto saved = core.model;
    auto peer = core.settings.selectedPeers;
    auto settle = [&] { assert(tn::gtkFixture::wait([&] { return !core.refreshing; }, 12000)); };
    settle();
    assert(gtk_widget_get_mapped(core.refreshButton) && gtk_widget_get_sensitive(core.refreshButton));
    g_signal_emit_by_name(core.refreshButton, "clicked");
    assert(core.refreshing && !gtk_widget_get_sensitive(core.refreshButton) &&
           core.model.totalCount() == saved.totalCount());
    settle();
    assert(core.settings.selectedPeers == peer && gtk_widget_get_sensitive(core.refreshButton));
    core.refresh(true);
    assert(core.refreshing && gtk_widget_get_sensitive(core.refreshButton));
    assert(!gtk_widget_get_has_tooltip(core.refreshButton));
    g_signal_emit_by_name(core.refreshButton, "clicked");
    assert(core.refreshAllQueued && !gtk_widget_get_sensitive(core.refreshButton));
    settle();
    assert(!core.refreshAllQueued && gtk_widget_get_sensitive(core.refreshButton));
    core.model = std::move(saved);
    core.applyNetworkUi();
}
static void checkSharing(tn::Core &core, GtkStack *stack) {
    auto windowCount = g_list_model_get_n_items(gtk_window_get_toplevels());
    checkRefresh(core);
    gtk_stack_set_visible_child_name(stack, "shares");
    auto sharingPage = gtk_stack_get_visible_child(stack);
    assert(labelIn(sharingPage, tn::ui::share::checking.get()) && !labelIn(sharingPage, tn::ui::share::policyUrl));

    auto lookup = [&](const char *label, GType type = 0) {
        GtkWidget *hit = nullptr;
        bool ready = tn::gtkFixture::wait([&] {
            hit = labelIn(sharingPage, label);
            if (!hit || !type)
                return hit != nullptr;
            hit = gtk_widget_get_ancestor(hit, type);
            return hit && gtk_widget_is_sensitive(hit);
        });
        if (!ready)
            fprintf(stderr, "GTK action not ready: %s\n", label);
        assert(ready);
        return hit;
    };

    lookup("Add folder");
    assert(!labelIn(sharingPage,"Shared folders"));
    assert(!hasPolicyCode(sharingPage) && !labelIn(sharingPage, "First-time setup") &&
           !labelIn(sharingPage, tn::ui::share::policyUrl));
    assert(g_list_model_get_n_items(gtk_window_get_toplevels()) == windowCount);
    auto click = [&](const char *label) { g_signal_emit_by_name(lookup(label, GTK_TYPE_BUTTON), "clicked"); };
    assert(!labelIn(sharingPage, "My shares") && !labelIn(sharingPage, "Shared with me"));
    lookup("http://100.100.100.100:8080/");
    auto stable = lookup("fixture");
    g_object_ref(stable);
    for (int pass = 0; pass < 3; ++pass) {
        gtk_stack_set_visible_child_name(stack, "settings");
        gtk_stack_set_visible_child_name(stack, "shares");
        lookup("Add folder", GTK_TYPE_BUTTON);
        assert(labelIn(sharingPage, "fixture") == stable && !labelIn(sharingPage, tn::ui::share::policyUrl));
    }
    checkRefresh(core);
    lookup("Add folder", GTK_TYPE_BUTTON);
    assert(labelIn(sharingPage, "fixture") == stable && !labelIn(sharingPage, tn::ui::share::policyUrl));
    g_object_unref(stable);
    auto *entry = gtk_widget_get_ancestor(lookup("fixture"), GTK_TYPE_LIST_BOX_ROW);
    assert(gtk_widget_is_ancestor(lookup("Rename", GTK_TYPE_BUTTON), entry));
    assert(gtk_widget_is_ancestor(lookup("Stop sharing", GTK_TYPE_BUTTON), entry));
    assert(!gtk_widget_get_ancestor(lookup("Stop sharing", GTK_TYPE_BUTTON), GTK_TYPE_POPOVER));
    click("Rename");
    lookup("Save");
    auto originalEntry = entryIn(sharingPage);
    assert(originalEntry);
    auto *list = gtk_widget_get_ancestor(originalEntry, GTK_TYPE_LIST_BOX);
    assert(list && gtk_widget_is_visible(originalEntry));
    assert(!gtk_widget_get_visible(entry));
    assert(gtk_widget_get_visible(
        gtk_widget_get_ancestor(lookup(tn::ui::share::webdavAddress), GTK_TYPE_LIST_BOX_ROW)));
    assert(gtk_widget_get_prev_sibling(entry) == gtk_widget_get_ancestor(originalEntry, GTK_TYPE_LIST_BOX_ROW));
    assert(!strcmp(gtk_editable_get_text(GTK_EDITABLE(originalEntry)), "fixture"));
    gtk_editable_set_text(GTK_EDITABLE(originalEntry), "unsaved fixture rename");
    checkRefresh(core);
    lookup("Save"); // unsaved form survives
    gtk_stack_set_visible_child_name(stack, "settings");
    assert(tn::gtkFixture::wait([&] { return !gtk_stack_get_transition_running(stack); }));
    gtk_stack_set_visible_child_name(stack, "shares");
    lookup("Save");
    assert(entryIn(sharingPage) == originalEntry &&
           !strcmp(gtk_editable_get_text(GTK_EDITABLE(originalEntry)), "unsaved fixture rename"));
    click("Cancel");
    lookup("fixture");
    assert(tn::gtkFixture::wait([&] { return !entryIn(sharingPage); }));
    click("Add folder");
    // Directory inspection completes on the main context after the picker returns.
    assert(!entryIn(sharingPage));
    lookup("Start sharing");
    auto *addEntry = entryIn(sharingPage);
    assert(addEntry);
    auto *addForm = gtk_widget_get_ancestor(addEntry, GTK_TYPE_LIST_BOX_ROW);
    assert(addForm && gtk_widget_get_ancestor(addEntry, GTK_TYPE_LIST_BOX) == list);
    assert(gtk_widget_is_ancestor(lookup("fixture"), list) &&
           gtk_widget_is_ancestor(lookup(tn::ui::share::webdavAddress), list));
    auto *hiddenAdd = gtk_widget_get_ancestor(lookup("Add folder"), GTK_TYPE_BUTTON);
    assert(gtk_widget_get_opacity(hiddenAdd) == 0 && !gtk_widget_get_focusable(hiddenAdd) &&
           !gtk_widget_get_can_target(hiddenAdd));
    assert(gtk_widget_is_sensitive(lookup(tn::ui::share::copyWebdav.get(), GTK_TYPE_BUTTON)));
    click(tn::ui::share::copyWebdav.get());
    assert(readClipboard(sharingPage) == tn::ui::share::webdavAddress);
    auto *submit = gtk_widget_get_ancestor(lookup("Start sharing"), GTK_TYPE_BUTTON);
    assert(submit && !gtk_widget_is_sensitive(submit));
    gtk_editable_set_text(GTK_EDITABLE(addEntry), "INVALID/NAME");
    assert(!gtk_widget_is_sensitive(submit));
    gtk_editable_set_text(GTK_EDITABLE(addEntry), "refresh");
    assert(gtk_widget_is_sensitive(submit));
    assert(gtk_widget_grab_focus(addEntry));
    g_signal_emit_by_name(addEntry, "activate"); // explicit keyboard confirmation of inline form
    assert(!gtk_widget_is_sensitive(submit));
    assert(tn::gtkFixture::wait([&] { return !entryIn(sharingPage) && labelIn(sharingPage, "refresh"); }));
    auto *newRow = gtk_widget_get_ancestor(lookup("refresh"), GTK_TYPE_LIST_BOX_ROW);
    auto *stopNew = gtk_widget_get_ancestor(labelIn(newRow, "Stop sharing"), GTK_TYPE_BUTTON);
    assert(stopNew && gtk_widget_is_sensitive(stopNew));
    g_signal_emit_by_name(stopNew, "clicked");
    lookup("Confirm stop sharing");
    click("Cancel");
    assert(gtk_widget_is_sensitive(stopNew));
    g_signal_emit_by_name(stopNew, "clicked");
    click("Confirm stop sharing");
    assert(tn::gtkFixture::wait([&] { return !labelIn(sharingPage, "refresh"); }));
    assert(g_file_test((std::string(g_get_home_dir()) + "/selected share/keep.txt").c_str(), G_FILE_TEST_EXISTS));
    lookup("fixture");
    lookup("http://100.100.100.100:8080/");
    click(tn::ui::share::copyWebdav.get());
    assert(readClipboard(sharingPage) == tn::ui::share::webdavAddress);
    assert(gtk_label_get_selectable(GTK_LABEL(lookup(tn::ui::share::webdavAddress))));
    assert(!labelIn(sharingPage, "Browse shares") && !labelIn(sharingPage, "Mount options"));
    lookup("fixture");
    auto *stop = lookup("Stop sharing", GTK_TYPE_BUTTON);
    g_signal_emit_by_name(stop, "clicked");
    click("Confirm stop sharing");
    assert(!gtk_widget_is_sensitive(stop)); // no duplicate operations while pending
    assert(tn::gtkFixture::wait([&] {
        assert(!labelIn(sharingPage, "Confirm"));
        return labelIn(sharingPage, tn::ui::share::noFolders.get());
    }));
    assert(!labelIn(sharingPage, "fixture") && !labelIn(sharingPage, "Stop sharing"));
    assert(g_list_model_get_n_items(gtk_window_get_toplevels()) == windowCount);
    gtk_stack_set_visible_child_name(stack, "settings");
}
