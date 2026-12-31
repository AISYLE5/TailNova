// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/workspace.hpp"
#include "queue.hpp"
#include "send-picker.hpp"
#include "receiver.hpp"
#include "transport.hpp"
#include "progress-window.hpp"
#include <gtk/gtk.h>
#include <condition_variable>
#include <map>
#include <memory>
#include <thread>

namespace tn {
class Core {
public:
    explicit Core(GtkApplication* app,std::function<void(const Job&)> delivery={});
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
        return (!refreshing||quietRefreshing)&&!refreshAllQueued&&!networkPending&&
            !accountPending&&!coreUpdatePending&&!networkDialog&&!quitting;
    }
    void syncRefreshUi();
    void applySettingsUi();
    void applyNetworkUi();
    void changeNetworkPreference(NetworkSetting setting,const string& value);
    bool networkAvailable() const {
        return model.networkEditable()&&!refreshing&&!networkPending&&!accountPending&&!coreUpdatePending;
    }

    void setSendMode(SendMode mode);
    void setPeerChecked(const string& key,bool checked);
    void requestSend(PathList paths = {}, const string& activationToken = {},bool displayed=false);
    void withSendScope(std::function<void(string,string)> ready,bool displayed=false);
    bool simulatedDelivery=false; // set only with explicitly injected test transport
    void queuePayload(Payload payload, const PeerKeys& destinations,const string& identity,const string& session);
    void captureClipboard(const PeerKeys& destinations,const string& identity,const string& session,uint64_t offer=0);
    void pickerVisibilityChanged(){syncStatusWatch();}
    void cancelSendRequests(){++sendEpoch;picker.close();cancelClipboardCapture(this);if(fileDialogCancel)g_cancellable_cancel(fileDialogCancel);}
    void setReceiveDir(const string& directory);
    void selectSendFiles(bool displayed=false);
    void openReceiveFolder();
    void setAutostart(bool enabled);
    void shortcutReady(bool available, const string& description);

    void toast(const string& body, bool error = false);
    void notify(const string& body, const string& heading = title, bool error = false);
    ClipReceipt commitClipboard(ClipboardMessage message);

    GtkApplication* app = nullptr;
    SendPicker picker{*this};
    ProgressWindow progress;
    Settings settings;
    ui::Devices model;
    bool refreshing=false,quietRefreshing=false,refreshAllQueued=false;
    bool networkPage=false, networkPending=false, networkDialog=false;
    GtkWidget *networkRows[ui::networkCount]{},*networkActions[ui::networkCount]{};
    ui::NetworkFeedback networkFeedback;
    GtkWidget* exitButton=nullptr;
    vector<std::pair<string,string>> exitChoices;
    bool updatingUi = false;
    std::atomic_bool quitting = false;
    bool clipboardPending = false, fileDialogPending = false,admissionPending=false;
    uint64_t sendEpoch=0;GCancellable* fileDialogCancel=nullptr;

    GtkWindow* window = nullptr;
    bool compactLayout=false;
    struct ActionSize { GtkWidget* widget; const char* label; const char* icon; const char* context; };
    vector<ActionSize> adaptiveActions;
    GtkWidget* toastOverlay = nullptr;
    GObject* noCheckedToast=nullptr; // weak reference to the transient native notice
    GtkWidget *refreshButton=nullptr,*refreshLabel=nullptr;
    bool sidebarCollapsed=false;
    guint sidebarTick=0;
    int sidebarFrom=0;
    gint64 sidebarStart=0;
    GtkWidget *sidebarToggle=nullptr;
    GtkWidget *sidebar=nullptr,*sidebarScroll=nullptr,*brandLabel=nullptr,*navVersion=nullptr,*pageTitle=nullptr;
    GtkWidget *navButtons[ui::pageCount]{},*navLabels[ui::pageCount]{};
    GtkWidget *homeActions=nullptr,*homeSend=nullptr,*homeFiles=nullptr,*homeProgress=nullptr,*progressLabel=nullptr;
    GtkWidget *homeMode=nullptr,*chooseMode=nullptr,*checkedMode=nullptr;
    GtkWidget *commandActions=nullptr,*copyStop=nullptr,*copyStart=nullptr;
    GtkWidget *homeAccount=nullptr,*homeDevices=nullptr,*emptyDevices=nullptr;
    struct PeerRow {GtkWidget *row{},*peerSwitch{},*icon{};std::optional<ui::Device> shown;};
    std::map<string,PeerRow> homePeerRows;
    vector<GtkWidget*> pageBodies, heroDots, heroSubtitles, heroWarnings, rowIcons;
    bool serviceConflict=false,coreUpdatePending=false;
    GtkWidget* accountRow=nullptr;
    GtkWidget* accountButton=nullptr;
    GtkWidget* coreVersionRow=nullptr;
    GtkWidget* coreUpdateButton=nullptr;
    bool accountPending=false;
    GtkWidget* shortcutRow = nullptr;
    GtkWidget* receiveDirRow = nullptr;
    GtkWidget* autostartRow = nullptr;
    bool shortcutAvailable = false;
    string shortcutText;

private:
    void sendFailed(const string& why);
    void showNoCheckedRecipients();
    void dismissNoCheckedRecipients();
    void networkResult(ui::Devices result,bool withPrefs);
    void startCollector();
    void queryBackend();
    void connectSystemBus();
    void watchSystemBus(GDBusConnection* bus);
    void subscribeSystemd();
    void recoverSystemBus();
    void detachSystemBus();
    void applyBackend(Backend current,const Adapter& adapter,bool conflict);
    void syncStatusWatch();
    void stopStatusWatch();
    void refreshVisibleShares();
    bool quietRefreshAllowed() const;
    Backend source = Backend::Unavailable;
    GDBusConnection* systemBus = nullptr;
    guint serviceWatch[2]{},managerWatch=0,ownerWatch=0;
    guint backendTimer=0,refreshTimer=0,busRetry=0;
    uint64_t busEpoch=0;bool busConnecting=false,busSubscribed=false,busSubscribing=false,windowShowing=false;
    bool started=false,backendReading=false,backendAgain=false,refreshAgain=false;
    std::thread backendThread,statusThread;
    Fd statusCancel;
    Backend watchedStatus=Backend::Unavailable;
    uint64_t watchGeneration=0;
    std::atomic_bool statusPosted{false},sharePosted{false},statusUiVisible{false};
    std::shared_ptr<int> alive=std::make_shared<int>(0);

    SendQueue queue;
    ClipboardListener listener;
    // Accessed only from the GLib main thread. Generation prevents an older
    // deferred write from replacing a newer arrival while validation runs.
    std::optional<ClipboardMessage> deferredClipboard;
    uint64_t clipboardGeneration=0;
    std::mutex clipboardLeaseMutex;
    string clipboardIdentity,clipboardSession;

    std::unique_ptr<NetlinkWatcher> watcher;
    std::thread collectorThread;
    std::mutex collectorMutex;
    std::condition_variable collectorWake;
    bool collectorChanged=false;
    string collectorDir;
    std::thread refreshThread,admissionThread;
    void requestScoped(PathList paths,const string& token,const string& identity,const string& session,SendMode mode,PeerKeys destinations,uint64_t offer=0);
    void admitPayload(Payload payload,const PeerKeys& destinations,const string& identity,const string& session,ui::Devices now);
    uint64_t statusEpoch=0;
};

void initUiStyle();
void buildWindow(Core& core,const char* driveHelper=nullptr);
} // namespace tn
