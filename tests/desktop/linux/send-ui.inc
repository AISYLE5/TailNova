// Capture the actual queue dispatch without opening a network transport.
struct DeliveryLog {
    struct Batch {
        tn::Payload payload;
        tn::PeerKeys recipients;
    };
    std::mutex deliveryLock;
    std::vector<Batch> delivered;
    void record(const tn::Job &job) {
        Batch batch{job.item, {}};
        for (auto &recipient : job.recipients) {
            batch.recipients.push_back(recipient.key);
            recipient.progress->preparing();
            recipient.progress->complete();
        }
        std::lock_guard guard(deliveryLock);
        delivered.push_back(std::move(batch));
    }

    size_t count() {
        std::lock_guard guard(deliveryLock);
        return delivered.size();
    }

    tn::Payload expect(size_t sequence, const tn::PeerKeys &targets) {
        if(!tn::gtkFixture::wait([&] { return count() >= sequence; })){
            std::fprintf(stderr,"Expected delivery %zu, observed %zu\n",sequence,count());
            assert(false);
        }
        std::lock_guard guard(deliveryLock);
        assert(delivered.size() == sequence && delivered.back().recipients == targets);
        return std::move(delivered.back().payload);
    }
};

static void checkProgress(GtkApplication *app) {
    tn::ProgressWindow progress(app);
    tn::Payload item;
    item.paths = {"安装包.apk", "照片.zip"};
    auto task = progress.add(item);
    task->preparing();
    task->target("Pixel 9 Pro");
    task->file(1, "安装包.apk", 128 * 1024 * 1024);
    auto now = tn::SendProgress::Clock::now();
    task->bytes(1, 40 * 1024 * 1024, 128 * 1024 * 1024, false, now - std::chrono::seconds(1));
    task->bytes(1, 48 * 1024 * 1024, 128 * 1024 * 1024, false, now);
    progress.toggle();
    GtkWindow *window = nullptr;
    auto getWindow = [&] {
        for (auto w = gtk_application_get_windows(app); w; w = w->next) {
            auto candidate = GTK_WINDOW(w->data);
            const char *caption = gtk_window_get_title(candidate);
            if (caption && std::string(caption) == "Send progress")
                return candidate;
        }
        return static_cast<GtkWindow *>(nullptr);
    };
    window = getWindow();
    assert(window && gtk_widget_get_visible(GTK_WIDGET(window)) && !gtk_window_get_decorated(window));
    assert(task->snapshot().speed == 8 * 1024 * 1024);
    auto bar = findWidget(GTK_WIDGET(window), [](GtkWidget *w) { return GTK_IS_PROGRESS_BAR(w); });
    assert(bar && gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(bar)) == 0.375);
    progress.toggle();
    assert(!gtk_widget_get_visible(GTK_WIDGET(window)) && task->snapshot().phase == tn::SendPhase::Sending);
    progress.toggle();
    assert(gtk_widget_get_visible(GTK_WIDGET(window)));
    gtk_window_close(window);
    assert(!gtk_widget_get_visible(GTK_WIDGET(window)) && task->snapshot().phase == tn::SendPhase::Sending);
    progress.toggle();
    assert(gtk_widget_get_visible(GTK_WIDGET(window)));
    auto cancel = findWidget(GTK_WIDGET(window), [](GtkWidget *w) {
        return GTK_IS_BUTTON(w) && g_strcmp0(gtk_button_get_label(GTK_BUTTON(w)), "Cancel") == 0;
    });
    assert(cancel && gtk_widget_get_visible(cancel));
    g_signal_emit_by_name(cancel, "clicked");
    assert(task->snapshot().phase == tn::SendPhase::Cancelling);
    task->fail({});
    assert(task->snapshot().phase == tn::SendPhase::Cancelled);
}

static void checkSending(tn::Core &core, GtkApplication *app, DeliveryLog &log) {

    auto *modeHeader = gtk_widget_get_ancestor(core.homeMode, GTK_TYPE_LIST_BOX_ROW);
    // Check two online peers and one offline peer using their real checkbox
    // widgets, then verify persisted keys survive a fresh configuration load.
    core.model.state = tn::ui::State::Connected;
    core.model.signedIn=true;
    core.model.subtitle = "Connected · 100.64.0.1";
    if(core.model.identity.empty())core.model.identity="42:pc";
    core.model.protocol=tn::tailnovaProtocol;core.model.session=std::string(32,'a');
    core.settings.selectionIdentity=core.model.identity;
    core.model.devices = {{"42:one", "Fixture device · 100.64.0.2", "Fixture device", "100.64.0.2", false, true,true,true},
                          {"42:two", "Second device · 100.64.0.3", "Second device", "100.64.0.3", false, true,true,true}};
    core.model.offlineDevices = {
        {"42:three", "Offline device · 100.64.0.4", "Offline device", "100.64.0.4", false, false}};
    core.applyNetworkUi();
    assert(gtk_widget_get_first_child(core.homeDevices) == modeHeader && gtk_widget_get_next_sibling(modeHeader));
    assert(gtk_widget_get_ancestor(core.homeMode, GTK_TYPE_LIST_BOX_ROW) == modeHeader);
    auto switchFor = [&](const char *key) {
        for (auto *row = gtk_widget_get_first_child(core.homeDevices); row;
             row = gtk_widget_get_next_sibling(row)) {
            auto *peerSwitch = GTK_SWITCH(g_object_get_data(G_OBJECT(row), "tn-peer-switch"));
            if (!peerSwitch)
                continue;
            if (!strcmp(key, static_cast<const char *>(g_object_get_data(G_OBJECT(peerSwitch), "tn-peer-key"))))
                return peerSwitch;
        }
        return static_cast<GtkSwitch *>(nullptr);
    };
    assert(!gtk_widget_get_visible(GTK_WIDGET(switchFor("42:one"))));
    g_signal_emit_by_name(core.checkedMode, "clicked");
    assert(gtk_widget_get_visible(GTK_WIDGET(switchFor("42:one"))));
    for (const char *key : {"42:one", "42:two", "42:three"}) {
        auto *peerSwitch = switchFor(key);
        assert(peerSwitch && gtk_widget_get_sensitive(GTK_WIDGET(peerSwitch)) &&
               gtk_widget_get_focusable(GTK_WIDGET(peerSwitch)));
        assert(gtk_widget_has_css_class(GTK_WIDGET(peerSwitch), "tn-peer-switch"));
        gtk_switch_set_active(peerSwitch, TRUE);
        assert(gtk_switch_get_active(peerSwitch));
    }
    assert((core.settings.selectedPeers == tn::PeerKeys{"42:one", "42:two", "42:three"}));
    assert(tn::loadAccountSelection(core.model.identity) == core.settings.selectedPeers);
    gtk_switch_set_active(switchFor("42:three"), FALSE);
    core.settings = tn::loadSettings();
    core.settings.selectionIdentity=core.model.identity;
    core.settings.selectedPeers=tn::loadAccountSelection(core.model.identity);
    core.applyNetworkUi();
    assert(tn::loadAccountSelection(core.model.identity) == core.settings.selectedPeers);
    assert(gtk_switch_get_active(switchFor("42:one")) && gtk_switch_get_active(switchFor("42:two")) &&
           !gtk_switch_get_active(switchFor("42:three")));
    gtk_window_present(core.window);
    tn::gtkFixture::drain();
    auto stack = workspace(core);
    assert(gtk_widget_get_sensitive(core.homeSend));
    assert(gtk_widget_get_sensitive(core.homeProgress) && gtk_widget_get_first_child(core.homeDevices));
    auto mode = [&](tn::SendMode expected) {
        auto *option = expected == tn::SendMode::Checked ? core.checkedMode : core.chooseMode;
        g_signal_emit_by_name(option, "clicked");
        assert(core.settings.sendMode == expected && tn::loadSettings().sendMode == expected);
        assert(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(option)));
        g_signal_emit_by_name(option, "clicked"); // clicking active mode cannot deselect both
        assert(core.settings.sendMode == expected && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(option)));
        assert(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(core.chooseMode)) !=
               (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(core.checkedMode))));
    };

    auto settlePicker = [&](tn::ui::Devices saved) {
        core.picker.close();
        assert(tn::gtkFixture::wait(
            [&] { return !core.refreshing && !gtk_stack_get_child_by_name(stack, "send-target"); }));
        core.model = std::move(saved);
        core.applyNetworkUi();
        assert(!strcmp(gtk_stack_get_visible_child_name(stack), "home"));
    };
    mode(tn::SendMode::ChooseEachTime);
    assert(!gtk_widget_get_visible(GTK_WIDGET(switchFor("42:one"))));
    // Default choose-each-time always opens the picker despite two remembered
    // switches. Cancelling must not read/queue/send the clipboard.
    {
        auto saved = core.model;
        auto peers = core.settings.selectedPeers;
        g_signal_emit_by_name(core.homeSend, "clicked");
        assert(core.picker.window() == core.window &&
               !strcmp(gtk_stack_get_visible_child_name(stack), "send-target"));
        settlePicker(std::move(saved));
        assert(log.count() == 0 && core.settings.selectedPeers == peers);
    }
    auto checked = core.settings.selectedPeers;
    mode(tn::SendMode::Checked);
    assert(core.settings.selectedPeers == checked && tn::loadAccountSelection(core.model.identity) == checked);
    // Actual Home click reads the isolated clipboard once and dispatches one
    // queued payload to the two switches, without an explicit picker.
    const std::string text = "one immutable clipboard snapshot · 双目标";
    gdk_clipboard_set_text(gtk_widget_get_clipboard(core.homeSend), text.c_str());
    g_signal_emit_by_name(core.homeSend, "clicked");
    assert(!core.picker.window());
    auto clipboard = log.expect(1, {"42:one", "42:two"});
    assert(clipboard.text == text && clipboard.paths.empty() && clipboard.png.empty());
    // CLI and tray file sends share the same routing; the mocked transport
    // deliberately does not open/send these synthetic paths.
    const tn::PathList paths{"/fixture/a.txt", "/fixture/b.txt"};
    core.requestSend(paths);
    assert(!core.picker.window());
    assert(log.expect(2, {"42:one", "42:two"}).paths == paths);
    // Selected offline targets never turn into an unselected online delivery.
    gtk_switch_set_active(switchFor("42:one"), FALSE);
    gtk_switch_set_active(switchFor("42:two"), FALSE);
    gtk_switch_set_active(switchFor("42:three"), TRUE);
    g_signal_emit_by_name(core.homeSend, "clicked");
    assert(tn::gtkFixture::wait([&]{return !core.clipboardPending;}));
    assert(log.count()==2); // offline selection is remembered but never enqueued
    gtk_switch_set_active(switchFor("42:three"), FALSE);
    assert(core.settings.selectedPeers.empty() && tn::loadAccountSelection(core.model.identity).empty());
    // No checked recipients: clipboard and files must never open a device
    // chooser or queue a payload; tray file chooser preflight is also blocked.
    g_signal_emit_by_name(core.homeSend, "clicked");
    core.requestSend(paths);
    g_signal_emit_by_name(core.homeFiles, "clicked");
    core.selectSendFiles();
    tn::gtkFixture::drain();
    assert(!core.picker.window() && !core.fileDialogPending && log.count() == 2 && core.noCheckedToast);
    // Selecting a different mode preserves the switch list. A file send in
    // choose-each-time mode can choose an online peer not checked, and never
    // includes remembered offline recipients.
    gtk_switch_set_active(switchFor("42:three"), TRUE);
    assert(!core.noCheckedToast); // resolved warning must not remain visible
    checked = core.settings.selectedPeers;
    mode(tn::SendMode::ChooseEachTime);
    assert(core.settings.selectedPeers == checked && gtk_switch_get_active(switchFor("42:three")));
    // A chooser opened for one session cannot remain selectable after a
    // new session for the same account replaces it.
    {
        auto saved=core.model;
        core.requestSend(paths);
        core.model.session=std::string(32,'b');
        core.picker.devicesUpdated(core.model);
        assert(labelIn(gtk_stack_get_visible_child(stack),"Account or session changed. Send cancelled.")&&log.count()==2);
        settlePicker(std::move(saved));
    }
    {
        auto saved = core.model;
        core.requestSend(paths);
        assert(core.picker.window() == core.window &&
               !strcmp(gtk_stack_get_visible_child_name(stack), "send-target"));
        auto peerRow = [&](const char *key) {
            return findWidget(gtk_stack_get_visible_child(stack), [&](GtkWidget *w) {
                auto value = static_cast<const char *>(g_object_get_data(G_OBJECT(w), "tn-peer-key"));
                return !g_strcmp0(value, key);
            });
        };
        assert(!peerRow("42:three")); // offline devices are excluded from the picker
        auto *row = peerRow("42:two");
        assert(GTK_IS_LIST_BOX_ROW(row));
        auto *list = gtk_widget_get_parent(row);
        assert(GTK_IS_LIST_BOX(list));
        g_signal_emit_by_name(list, "row-activated", row);
        assert(log.expect(3, {"42:two"}).paths == paths);
        settlePicker(std::move(saved));
        assert(core.settings.selectedPeers == checked);
    }
    // An actual clipboard chooser likewise appears in choose-each-time, even
    // when an offline switch is remembered; cancellation remains non-sending.
    {
        auto saved = core.model;
        g_signal_emit_by_name(core.homeSend, "clicked");
        assert(core.picker.window() == core.window);
        settlePicker(std::move(saved));
        assert(log.count() == 3);
    }
    mode(tn::SendMode::Checked);
    gtk_switch_set_active(switchFor("42:three"), FALSE);
    mode(tn::SendMode::ChooseEachTime);
    // Hide automatic progress before further window-focus assertions.
    for (auto w = gtk_application_get_windows(app); w; w = w->next) {
        auto *window = GTK_WINDOW(w->data);
        auto *caption = gtk_window_get_title(window);
        if (caption && !strcmp(caption, "Send progress"))
            gtk_widget_set_visible(GTK_WIDGET(window), FALSE);
    }
}
