// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/ui.hpp"
#include "queue.hpp"
#include "send-picker.hpp"
#include "receiver.hpp"
#include "transport.hpp"
#include <gtk/gtk.h>
#include <future>
#include <memory>
#include <thread>

namespace tn {
class Core {
public:
    explicit Core(GtkApplication* app);
    ~Core();

    void start();
    void shutdown();
    void refresh(bool quiet=false);
    void applySettingsUi();
    void applyNetworkUi();

    void setDefaultPeer(const string& key);
    void requestSend(PathList paths = {}, const string& activationToken = {});
    void queuePayload(Payload payload, const string& destination);
    void captureClipboard(const string& destination);
    void setReceiveDir(const string& directory);
    void setAutostart(bool enabled);
    void shortcutReady(bool available, const string& description);
    void rebindClipboardListener();

    void toast(const string& body, bool error = false);
    void notify(const string& body, const string& heading = title, bool error = false);
    bool commitClipboard(const string& text);

    GtkApplication* app = nullptr;
    SendPicker picker{*this};
    Settings settings;
    ui::Devices model;
    bool refreshing = false;
    bool updatingUi = false;
    std::atomic_bool quitting = false;
    bool clipboardPending = false;

    GtkWindow* window = nullptr;
    bool compactLayout=false;
    struct ActionSize { GtkWidget* widget; const char* label; const char* icon; const char* context; };
    vector<ActionSize> adaptiveActions;
    GtkWidget* toastOverlay = nullptr;
    GtkWidget* heroSubtitle = nullptr;
    GtkWidget* heroDot = nullptr;
    vector<GtkWidget*> pageBodies, heroDots, heroSubtitles;
    GtkWidget *backendRow=nullptr,*backendButton=nullptr,*backendCancel=nullptr;
    Backend confirmBackend=Backend::Unavailable;
    bool switchPending=false;
    string backendNotice;
    GtkWidget *deviceOverview=nullptr,*deviceHeading=nullptr;
    GtkWidget* accountRow=nullptr;
    GtkWidget* accountButton=nullptr;
    GtkWidget* coreVersionRow=nullptr;
    GtkWidget* coreUpdateButton=nullptr;
    bool accountPending=false;
    GtkWidget* peerRow = nullptr;
    GtkWidget* deviceButton = nullptr;
    GtkWidget* shortcutRow = nullptr;
    GtkWidget* receiveDirRow = nullptr;
    GtkWidget* autostartRow = nullptr;
    bool shortcutAvailable = false;
    string shortcutText;

private:
    void sendFailed(const string& why);
    void networkResult(ui::Devices result);
    void startCollector();
    void updateBackend();
    Backend source = Backend::Unavailable;
    GDBusConnection* systemBus = nullptr;
    guint serviceWatch = 0;

    SendQueue queue;
    ClipboardListener listener;
    std::unique_ptr<NetlinkWatcher> watcher;
    std::unique_ptr<FileCollector> collector;
    std::thread refreshThread;
};

void buildWindow(Core& core,const char* driveHelper="/usr/lib/tailnova/taildrive.py");
} // namespace tn
