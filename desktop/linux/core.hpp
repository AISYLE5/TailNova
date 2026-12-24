// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/ui.hpp"
#include "queue.hpp"
#include "send-picker.hpp"
#include "receiver.hpp"
#include "transport.hpp"
#include "progress-window.hpp"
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
    void presentWindow();
    void destroyWindow();
    void scheduleRefresh();
    void windowActivity();
    void windowVisibilityChanged();
    bool windowVisible() const;
    GdkSurface* windowSurface=nullptr;
    void resumeRefresh(){if(refreshAgain)scheduleRefresh();}
    void updateBackend();
    // For asynchronous completions: do not dereference Core after shutdown.
    std::weak_ptr<int> lifetime() const { return alive; }
    void post(std::function<void(Core&)> action);
    void refresh(bool quiet=false,bool all=false);
    void refreshAll();
    bool canGlobalRefresh()const {
        return !refreshing&&!networkPending&&!switchPending&&!accountPending&&!coreUpdatePending&&!networkDialog&&!switchDialog&&!quitting;
    }
    void syncRefreshUi();
    void beginBackendSwitch(Backend target);
    void finishBackendSwitch();
    void applySettingsUi();
    void applyNetworkUi();
    void changeNetworkPreference(NetworkSetting setting,const string& value);
    bool networkAvailable() const {
        return model.networkEditable()&&!refreshing&&!networkPending&&!switchPending&&!accountPending&&!coreUpdatePending;
    }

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
    ClipReceipt commitClipboard(ClipboardMessage message);

    GtkApplication* app = nullptr;
    SendPicker picker{*this};
    ProgressWindow progress;
    Settings settings;
    ui::Devices model;
    bool refreshing = false;
    bool networkPage=false, networkPending=false, networkDialog=false;
    GtkWidget *networkRows[ui::networkCount]{},*networkActions[ui::networkCount]{};
    GtkWidget* exitButton=nullptr;
    vector<std::pair<string,string>> exitChoices,deviceChoices;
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
    GtkWidget *refreshButton=nullptr,*refreshLabel=nullptr;
    vector<GtkWidget*> pageBodies, heroDots, heroSubtitles, heroCounts, rowIcons;
    GtkWidget *backendRow=nullptr,*backendButton=nullptr,*backendCancel=nullptr;
    Backend confirmBackend=Backend::Unavailable;
    bool switchPending=false,switchDialog=false,coreUpdatePending=false;
    Backend switchTarget=Backend::Unavailable;
    string backendNotice;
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
    void networkResult(ui::Devices result,bool withPrefs);
    void startCollector();
    void queryBackend();
    void connectSystemBus();
    void watchSystemBus(GDBusConnection* bus);
    void subscribeSystemd();
    void recoverSystemBus();
    void detachSystemBus();
    void applyBackend(Backend current,const Adapter& adapter);
    void syncStatusWatch();
    void stopStatusWatch();
    void updateLegacyTimer();
    void refreshVisibleShares();
    bool quietRefreshAllowed() const;
    Backend source = Backend::Unavailable;
    GDBusConnection* systemBus = nullptr;
    guint serviceWatch[2]{},managerWatch=0,ownerWatch=0;
    guint backendTimer=0,refreshTimer=0,legacyTimer=0,busRetry=0;
    uint64_t busEpoch=0;bool busConnecting=false,busSubscribed=false,busSubscribing=false,windowShowing=false;
    bool statusLegacy=false;
    bool started=false,backendReading=false,backendAgain=false,refreshAgain=false;
    std::thread backendThread,statusThread;
    Fd statusCancel;
    Backend watchedStatus=Backend::Unavailable;
    uint64_t watchGeneration=0;
    std::atomic_bool statusPosted{false},sharePosted{false};
    std::shared_ptr<int> alive=std::make_shared<int>(0);

    SendQueue queue;
    ClipboardListener listener;
    // Accessed only from the GLib main thread. Generation prevents an older
    // deferred write from replacing a newer arrival while validation runs.
    std::optional<ClipboardMessage> deferredClipboard;
    uint64_t clipboardGeneration=0;
    std::unique_ptr<NetlinkWatcher> watcher;
    std::unique_ptr<FileCollector> collector;
    std::thread refreshThread;
    uint64_t statusEpoch=0;
};

void initUiStyle();
void buildWindow(Core& core,const char* driveHelper="/usr/lib/tailnova/taildrive.py");
} // namespace tn
