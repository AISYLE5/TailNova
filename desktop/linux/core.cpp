// SPDX-License-Identifier: BSD-3-Clause
#include "core.hpp"
#include "../common/send-scope.hpp"
#include "../common/workspace.hpp"
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <cstring>
#include <algorithm>

#include "../common/status-events.hpp"
#include "../common/files.hpp"
namespace tn { void watchStatus(int cancel,const std::function<void(StatusEvent,bool)>& changed); }
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/wayland/gdkwayland.h>
#endif

namespace tn {
Core::Core(GtkApplication* app,std::function<void(const Job&)> delivery)
    : app(app),progress(app),
      settings(loadSettings()),
      queue(delivery?delivery:std::function<void(const Job&)>([](const Job& job) { if (!stopped()) job.deliver(); }),
            [this](const string& why) { sendFailed(why); }),
      listener([this](ClipboardMessage message) { return commitClipboard(std::move(message)); },
               [this](const string& why) { notify(why, tr("剪贴板", "Clipboard"), true); }) {
    // An injected delivery runs only the existing queue (the isolated GTK test
    // uses this without starting system watchers, collectors or network services).
    simulatedDelivery=bool(delivery);
    if(delivery)queue.start();
    shortcutText = acceleratorLabel(settings.hotkey);
    if(app)g_object_set_data(G_OBJECT(app),"tn-background-core",this);
}

Core::~Core() { shutdown(); }

namespace {
constexpr const char* managerName="org.freedesktop.systemd1";
constexpr const char* managerPath="/org/freedesktop/systemd1";
constexpr const char* managerIface="org.freedesktop.systemd1.Manager";
constexpr const char* dbusName="org.freedesktop.DBus";
bool watchedUnit(const char* unit){return !strcmp(unit,"tailscaled.service")||!strcmp(unit,"tailnova-core.service");}
bool watchedProperty(const char* key){
    return !strcmp(key,"LoadState")||!strcmp(key,"ActiveState")||
           !strcmp(key,"NeedDaemonReload")||!strcmp(key,"InvocationID");
}

}
void Core::post(std::function<void(Core&)> action){
    struct Dispatch { Core* core;std::weak_ptr<int> life;std::function<void(Core&)> action; };
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,+[](gpointer data)->gboolean{
        auto* d=static_cast<Dispatch*>(data);
        if(d->life.lock()&&!d->core->quitting)d->action(*d->core);
        return G_SOURCE_REMOVE;
    },new Dispatch{this,lifetime(),std::move(action)},+[](gpointer data){delete static_cast<Dispatch*>(data);});
}

void Core::start() {
    if(started)return;
    started=true;resetRuntime();queue.start();
    connectSystemBus();
    watcher=std::make_unique<NetlinkWatcher>([this]{updateBackend();});
    updateBackend();
}

void Core::connectSystemBus(){
    if(quitting||busConnecting||systemBus)return;
    busConnecting=true;
    struct Attempt{Core* core;std::weak_ptr<int> life;};
    g_bus_get(G_BUS_TYPE_SYSTEM,nullptr,+[](GObject*,GAsyncResult* result,gpointer data){
        std::unique_ptr<Attempt> hold(static_cast<Attempt*>(data));
        auto* bus=g_bus_get_finish(result,nullptr);
        if(!hold->life.lock()||hold->core->quitting){g_clear_object(&bus);return;}
        auto& c=*hold->core;c.busConnecting=false;
        if(bus&&!g_dbus_connection_is_closed(bus))c.watchSystemBus(bus);
        else {g_clear_object(&bus);c.recoverSystemBus();}
        c.updateBackend();
    },new Attempt{this,lifetime()});
}
void Core::watchSystemBus(GDBusConnection* bus){
    systemBus=bus;
    g_dbus_connection_set_exit_on_close(bus,FALSE);
        unsigned i=0;
        for(auto path:{officialUnitPath,privateUnitPath}){
            serviceWatch[i++]=g_dbus_connection_signal_subscribe(systemBus,managerName,
                "org.freedesktop.DBus.Properties","PropertiesChanged",path,"org.freedesktop.systemd1.Unit",
                G_DBUS_SIGNAL_FLAGS_NONE,+[](GDBusConnection*,const gchar*,const gchar*,const gchar*,const gchar*,GVariant* v,gpointer data){
                    if(!g_variant_is_of_type(v,G_VARIANT_TYPE("(sa{sv}as)")))return;
                    const char* iface;GVariant *changed,*invalid;
                    g_variant_get(v,"(&s@a{sv}@as)",&iface,&changed,&invalid);
                    GVariantIter iter;const char* key;GVariant* value;
                    bool relevant=false;g_variant_iter_init(&iter,changed);
                    while(g_variant_iter_next(&iter,"{&sv}",&key,&value)){relevant|=watchedProperty(key);g_variant_unref(value);}
                    g_variant_iter_init(&iter,invalid);
                    while(g_variant_iter_next(&iter,"&s",&key))relevant|=watchedProperty(key);
                    g_variant_unref(changed);g_variant_unref(invalid);
                    if(relevant)static_cast<Core*>(data)->updateBackend();
                },this,nullptr);
        }
        managerWatch=g_dbus_connection_signal_subscribe(systemBus,managerName,managerIface,nullptr,managerPath,nullptr,
            G_DBUS_SIGNAL_FLAGS_NONE,+[](GDBusConnection*,const gchar*,const gchar*,const gchar*,const gchar* signal,GVariant* v,gpointer data){
                bool relevant=!strcmp(signal,"UnitFilesChanged")||!strcmp(signal,"Reloading");
                if((!strcmp(signal,"UnitNew")||!strcmp(signal,"UnitRemoved"))&&g_variant_is_of_type(v,G_VARIANT_TYPE("(so)"))){
                    const char *name,*path;g_variant_get(v,"(&s&o)",&name,&path);relevant=watchedUnit(name);
                }else if(!strcmp(signal,"JobRemoved")&&g_variant_is_of_type(v,G_VARIANT_TYPE("(uoss)"))){
                    guint id;const char *path,*name,*result;g_variant_get(v,"(u&o&s&s)",&id,&path,&name,&result);
                    relevant=watchedUnit(name);
                }
                if(relevant)static_cast<Core*>(data)->updateBackend();
            },this,nullptr);
        ownerWatch=g_dbus_connection_signal_subscribe(systemBus,dbusName,dbusName,"NameOwnerChanged",
            "/org/freedesktop/DBus",managerName,G_DBUS_SIGNAL_FLAGS_NONE,
            +[](GDBusConnection*,const gchar*,const gchar*,const gchar*,const gchar*,GVariant* v,gpointer data){
                if(!g_variant_is_of_type(v,G_VARIANT_TYPE("(sss)")))return;
                const char *name,*before,*after;g_variant_get(v,"(&s&s&s)",&name,&before,&after);
                auto& c=*static_cast<Core*>(data);
                ++c.busEpoch;c.busSubscribed=false;c.busSubscribing=false;
                if(*after)c.subscribeSystemd();else c.recoverSystemBus();
                c.updateBackend();
            },this,nullptr);
        g_signal_connect(systemBus,"closed",G_CALLBACK(+[](GDBusConnection*,gboolean,GError*,gpointer data){
            auto& c=*static_cast<Core*>(data);
            c.detachSystemBus();c.updateBackend();c.recoverSystemBus();
        }),this);
    subscribeSystemd();
}
void Core::subscribeSystemd(){
    if(quitting||!systemBus||busSubscribed||busSubscribing)return;
    busSubscribing=true;
    struct Attempt{Core* core;std::weak_ptr<int> life;uint64_t epoch;};
    g_dbus_connection_call(systemBus,managerName,managerPath,managerIface,"Subscribe",nullptr,nullptr,
        G_DBUS_CALL_FLAGS_NONE,1500,nullptr,+[](GObject* object,GAsyncResult* result,gpointer data){
            std::unique_ptr<Attempt> hold(static_cast<Attempt*>(data));GError* error=nullptr;
            auto* reply=g_dbus_connection_call_finish(G_DBUS_CONNECTION(object),result,&error);
            auto* remote=error?g_dbus_error_get_remote_error(error):nullptr;
            bool ok=reply||(remote&&!strcmp(remote,"org.freedesktop.systemd1.AlreadySubscribed"));
            if(reply)g_variant_unref(reply);
            g_free(remote);g_clear_error(&error);
            if(!hold->life.lock()||hold->core->quitting)return;
            auto& c=*hold->core;if(hold->epoch!=c.busEpoch)return;
            c.busSubscribing=false;c.busSubscribed=ok;
            if(ok){if(c.busRetry){g_source_remove(c.busRetry);c.busRetry=0;}}
            else c.recoverSystemBus();
            c.updateBackend();
        },new Attempt{this,lifetime(),busEpoch});
}
void Core::recoverSystemBus(){
    if(quitting||busRetry||busSubscribed)return;
    // Only enter a low-frequency recovery path when event subscriptions fail.
    busRetry=g_timeout_add_seconds(30,+[](gpointer data)->gboolean{
        auto& c=*static_cast<Core*>(data);c.busRetry=0;
        if(c.quitting||c.busSubscribed)return G_SOURCE_REMOVE;
        if(c.systemBus&&g_dbus_connection_is_closed(c.systemBus))c.detachSystemBus();
        if(c.systemBus)c.subscribeSystemd();else c.connectSystemBus();
        c.updateBackend();return G_SOURCE_REMOVE;
    },this);
}
void Core::detachSystemBus(){
    ++busEpoch;busSubscribed=busSubscribing=false;
    if(systemBus){
        for(auto& id:serviceWatch){if(id)g_dbus_connection_signal_unsubscribe(systemBus,id);id=0;}
        for(auto id:{managerWatch,ownerWatch})if(id)g_dbus_connection_signal_unsubscribe(systemBus,id);
        managerWatch=ownerWatch=0;
        g_signal_handlers_disconnect_by_data(systemBus,this);
        g_clear_object(&systemBus);
    }
}

void Core::shutdown() {
    if (quitting.exchange(true)) return;
    deferredClipboard.reset();++clipboardGeneration;cancelSendRequests();g_clear_object(&fileDialogCancel);
    if(app&&g_object_get_data(G_OBJECT(app),"tn-background-core")==this)
        g_object_set_data(G_OBJECT(app),"tn-background-core",nullptr);
    if(backendTimer){g_source_remove(backendTimer);backendTimer=0;}
    if(refreshTimer){g_source_remove(refreshTimer);refreshTimer=0;}
    requestStop();
    picker.close();destroyWindow();stopStatusWatch();
    if(busRetry){g_source_remove(busRetry);busRetry=0;}
    detachSystemBus();
    watcher.reset();{std::lock_guard guard(collectorMutex);collectorChanged=true;}collectorWake.notify_one();if(collectorThread.joinable())collectorThread.join();listener.stop();
    if(backendThread.joinable())backendThread.join();
    if(refreshThread.joinable())refreshThread.join();
    if(admissionThread.joinable())admissionThread.join();
    queue.stop();
}

void Core::refresh(bool quiet,bool all) {
    if (refreshing || networkPending || quitting) return;
    if (refreshThread.joinable()) refreshThread.join();
    refreshing=true;quietRefreshing=quiet;
    bool withPrefs=all||networkPage;
    if(all&&!quiet)networkFeedback={};
    if(!quiet)applyNetworkUi();
    auto epoch=statusEpoch;
    refreshThread=std::thread([this,withPrefs,epoch]{
        auto result=ui::Devices::load(withPrefs);
        post([model=std::move(result),withPrefs,epoch](Core& c)mutable{
            c.quietRefreshing=false;
            if(c.refreshAllQueued){
                c.refreshAllQueued=false;
                c.refreshing=false;
                if(c.canGlobalRefresh()){
                    c.refreshAll();
                    return;
                }
            }
            if(epoch==c.statusEpoch)c.networkResult(std::move(model),withPrefs);
            else {c.refreshing=false;c.syncRefreshUi();c.scheduleRefresh();}
        });
    });
}

void Core::networkResult(ui::Devices result,bool withPrefs) {
    refreshing = false;
    if(result.identity!=networkFeedback.scope)networkFeedback={};
    // A status-only reply carries no preferences. Keep the last confirmed
    // values for this identity until the full network read completes.
    if(!withPrefs&&result.signedIn&&result.identity==model.identity&&result.session==model.session)
        result.prefs=model.prefs;
    if(settings.selectionIdentity!=result.identity){
        settings.selectionIdentity=result.identity;
        settings.selectedPeers=loadAccountSelection(result.identity);
    }
    bool changed=model!=result;
    model = std::move(result);
    if(changed||networkFeedback.target)applyNetworkUi();else syncRefreshUi();
    picker.devicesUpdated(model);
    if(networkPage&&!withPrefs)refresh(true);
    else if(refreshAgain){refreshAgain=false;scheduleRefresh();}
}

void Core::changeNetworkPreference(NetworkSetting setting,const string& value){
    if(quitting)return;
    if(setting==NetworkSetting::BypassRoutes&&!model.bypassEditable()){applyNetworkUi();toast(tr("当前核心不支持绕行规则。","Bypass rules are unavailable for the current core."),true);return;}
    if(!networkAvailable()){applyNetworkUi();toast(tr("请等待当前网络操作完成后重试。","Wait for the current network operation and try again."),true);return;}
    if(refreshThread.joinable())refreshThread.join();
    auto target=std::find_if(std::begin(ui::networkRows),std::end(ui::networkRows),[&](auto row){
        return row.control<=ui::Control::WebClient&&ui::setting(row.control)==setting;
    });
    if(target==std::end(ui::networkRows)||!model.canChange(target->control)){applyNetworkUi();return;}
    networkFeedback.begin(setting,model.identity);
    networkPending=true;refreshing=true;
    auto scope=model.identity;auto session=model.session;auto epoch=statusEpoch;
    applyNetworkUi();
    refreshThread=std::thread([this,scope,session,setting,value,epoch,expected=model.prefs?model.prefs->bypassRoutes:std::nullopt]{
        struct Result { ui::Devices model; string error; };
        auto result=std::make_shared<Result>();
        try{result->model=ui::Devices::from(editNetwork(scope,setting,value,expected,session));}
        catch(const Error& e){result->error=e.hasMessage()?e.what():tr("网络设置未完成。","Network setting not completed.");}
        catch(...){result->error=tr("网络设置未完成。","Network setting not completed.");}
        post([result,epoch](Core& c){
            c.networkPending=false;c.refreshing=false;
            if(epoch!=c.statusEpoch){c.networkFeedback={};c.applyNetworkUi();c.scheduleRefresh();return;}
            c.networkFeedback.complete(result->error.empty(),result->error);
            if(result->error.empty())c.networkResult(std::move(result->model),true);
            else {
                c.toast(result->error,true);
                c.refresh(true,true);
                c.applyNetworkUi();
            }
        });
    });
}

void Core::sendFailed(const string& why) {
    if (quitting || stopped()) return;
    notify(why.empty() ? ui::transferFailed.get() : why,
           tr("发送失败", "Send failed"), true);
}

void Core::setSendMode(SendMode mode){
    if(updatingUi||quitting)return;
    if(settings.sendMode!=mode)try{
        auto updated=settings;updated.sendMode=mode;saveSettings(updated);settings=std::move(updated);
    }catch(const Error& e){notify(e.what(),title,true);}
    // Changing mode never alters the saved switches; clicking the active mode
    // again must not leave both choices visually off.
    applyNetworkUi();
}


void Core::setPeerChecked(const string& key,bool checked) {
    if(updatingUi||quitting)return;
    // A stable row must correspond to a currently displayed trusted device.
    if(!homePeerRows.contains(key)||!validPeerKey(model.identity)||settings.selectionIdentity!=model.identity)return;
    try {
        auto updated=settings;
        const bool was=containsPeerKey(updated.selectedPeers,key);
        if(was!=checked){
            if(!togglePeerKey(updated.selectedPeers,key,checked)){
                toast(tr("已达到可勾选设备数量上限。","The device selection limit has been reached."),true);
            }else{
                saveSettings(updated);
                settings=std::move(updated);
                if(checked)dismissNoCheckedRecipients();
                return;
            }
        }
    }catch(const Error& e){notify(e.what(),title,true);}
    applyNetworkUi();
}

void Core::queuePayload(Payload payload,const PeerKeys& destinations,const string& identity,const string& session) {
    if(destinations.empty()||quitting||locked)return;
    if(simulatedDelivery){admitPayload(std::move(payload),destinations,identity,session,model);return;}
    if(admissionPending){sendFailed(tr("正在确认上一任务，请稍后重试。","A send is being confirmed. Try again."));return;}
    if(!validPeerKey(identity)||!validSession(session)){sendFailed(tr("账号或会话不可用。","Account or session unavailable."));return;}
    if(admissionThread.joinable())admissionThread.join();
    admissionPending=true;auto epoch=sendEpoch;
    admissionThread=std::thread([this,epoch,payload=std::move(payload),destinations,identity,session]()mutable{
        auto now=ui::Devices::load();
        // std::function callbacks must own copyable state even if Payload is move-only on another platform.
        auto item=std::make_shared<Payload>(std::move(payload));
        post([item,destinations,identity,session,epoch,now=std::move(now)](Core& c)mutable{
            c.admissionPending=false;if(!locked&&c.sendEpoch==epoch)c.admitPayload(std::move(*item),destinations,identity,session,std::move(now));
        });
    });
}
void Core::admitPayload(Payload payload,const PeerKeys& destinations,const string& identity,const string& session,ui::Devices now) {
    // One immutable clipboard/file snapshot, with independent progress and cancellation
    // for each recipient. Transport revalidates the stable key immediately before sending.
    try {
        require(!now.identity.empty()&&(identity.empty()||now.identity==identity)&&(simulatedDelivery||(now.protocol==tailnovaProtocol&&now.session==session&&validSession(session))),tr("账号已切换，任务未发送。","Account changed. Job was not sent."));
        auto eligible=now.onlineSelection(destinations,payload.isText());
        require(!eligible.empty(),tr("勾选的设备均无法接收此内容。","No selected device can receive this payload."));
        auto batch=destinations.size()>1?std::make_shared<SendBatch>(eligible.size(),destinations.size()-eligible.size()):nullptr;
        auto job=makeRecipientJob(std::move(payload),eligible,[&](const Payload& item,Recipient& recipient){
            recipient.progress=progress.add(item,batch);
            recipient.progress->target(now.recipientName(recipient.key));
        });
        job.identity=now.identity;job.session=now.session;
        // Retain progress handles until admission succeeds; the queue accepts one batch.
        auto recipients=job.recipients;
        try{queue.push(std::move(job));}
        catch(const std::exception& exc){
            for(auto& r:recipients)if(r.progress)r.progress->fail(exc.what());
            sendFailed(exc.what());
        }catch(...){
            for(auto& r:recipients)if(r.progress)r.progress->fail(ui::transferFailed.get());
            sendFailed({});
        }
    }catch(const std::exception& exc){sendFailed(exc.what());}
    catch(...){sendFailed({});}
}

void Core::withSendScope(std::function<void(string,string)> ready,bool displayed){
    if(quitting||locked)return;
    if(admissionPending||clipboardPending||fileDialogPending){sendFailed(tr("正在处理上一任务。","A send is already in progress."));return;}
    if(simulatedDelivery){if(model.signedIn&&validPeerKey(model.identity))ready(model.identity,model.session);return;}
    SendScope cached,expected;
    {
        std::lock_guard guard(clipboardLeaseMutex);cached={clipboardIdentity,clipboardSession};
    }
    // Only Home clicks have a displayed account to bind; shortcuts, tray
    // and CLI instead pin the cached lease at their actual trigger.
    if(displayed){
        expected={model.identity,model.session};
        if(!model.signedIn||model.protocol!=tailnovaProtocol||!validScope(expected)){
            sendFailed(tr("账号或会话不可用，请刷新重试。","Account or session unavailable. Refresh and try again."));
            scheduleRefresh();return;
        }
    }
    if(admissionThread.joinable())admissionThread.join();
    admissionPending=true;auto epoch=sendEpoch,watch=watchGeneration;
    try{
        admissionThread=std::thread([this,epoch,watch,cached=std::move(cached),expected=std::move(expected),ready=std::move(ready)]()mutable{
            SendScope current;std::optional<SendScope> scope;
            try{
                auto net=identityStatus();current=accountScope(net);scope=sendScope(net,cached,expected);
            }catch(...){}
            post([epoch,watch,cached=std::move(cached),expected=std::move(expected),current=std::move(current),
                  scope=std::move(scope),ready=std::move(ready)](Core& c)mutable{
                c.admissionPending=false;
                if(locked||c.sendEpoch!=epoch)return;
                if(!scope){
                    if(validScope(current)&&((!emptyScope(cached)&&cached!=current)||(!emptyScope(expected)&&expected!=current))){
                        // Recover a stale lease for a subsequent action; do
                        // not overwrite a concurrent watch update or retarget this one.
                        if(!emptyScope(cached)&&watch==c.watchGeneration){
                            std::lock_guard guard(c.clipboardLeaseMutex);
                            if(SendScope{c.clipboardIdentity,c.clipboardSession}==cached){
                                c.clipboardIdentity=current.first;c.clipboardSession=current.second;
                            }
                        }
                        c.sendFailed(tr("账号或会话已变化，请重试。","Account or session changed. Try again."));
                    }else c.sendFailed(tr("内核或账号不可用。","Core or account unavailable."));
                    c.scheduleRefresh();return;
                }
                ready(std::move(scope->first),std::move(scope->second));
            });
        });
    }catch(...){admissionPending=false;sendFailed({});}
}

void Core::requestSend(PathList paths,const string& token,bool displayed){
    if(quitting)return;
    if(locked){sendFailed(tr("桌面已锁定或无法确认锁定状态。","Desktop is locked or its lock state is unknown."));return;}
    uint64_t offer=0;
    if(paths.empty()){
        offer=clipboardOffer();
#ifdef GDK_WINDOWING_WAYLAND
        if(GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default())&&(!window||!gtk_window_is_active(window)))offer=0;
#endif
    }
    withSendScope([this,paths=std::move(paths),token,offer](string identity,string session) mutable{
        auto destinations=settings.selectionIdentity==identity?settings.selectedPeers:loadAccountSelection(identity);
        requestScoped(std::move(paths),token,identity,session,settings.sendMode,std::move(destinations),offer);
    },displayed);
}
void Core::requestScoped(PathList paths,const string& token,const string& identity,const string& session,SendMode mode,PeerKeys destinations,uint64_t offer){
    if(quitting||locked)return;
    // Choose-each-time deliberately ignores remembered switches; checked mode
    // never falls back to a picker when its recipient list is empty.
    if(mode==SendMode::ChooseEachTime){
        if(picker.open(std::move(paths),token,{},identity,session,offer)){
            // A visible Home already has a useful device model; don't leave the
            // picker blank during a fresh LocalAPI read.
            if(windowVisible()&&model.available())picker.devicesUpdated(model);
            if(!simulatedDelivery)refresh(true);
        }
        return;
    }
    if(destinations.empty()){showNoCheckedRecipients();return;}
    if(!paths.empty()){
        Payload payload;payload.paths=std::move(paths);
        queuePayload(std::move(payload),destinations,identity,session);
        return;
    }
#ifdef GDK_WINDOWING_WAYLAND
    if(GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default())&&!offer&&!simulatedDelivery){
        // Wayland provides clipboard offers to the active surface only.
        // The temporary surface captures ONCE for all checked destinations.
        picker.open({},token,std::move(destinations),identity,session,offer);
        return;
    }
#endif
    captureClipboard(destinations,identity,session,offer);
}

void Core::captureClipboard(const PeerKeys& destinations,const string& identity,const string& session,uint64_t offer) {
    if(clipboardPending||destinations.empty())return;
    clipboardPending=true;auto epoch=sendEpoch;
    tn::captureClipboard([this,life=lifetime(),destinations,identity,session,epoch](Payload payload,string error){
        if(!life.lock()||quitting)return;
        clipboardPending=false;
        if(locked||epoch!=sendEpoch)return;
        if(!error.empty()){
            notify(error,tr("发送失败","Send failed"),true);
            return;
        }
        queuePayload(std::move(payload),destinations,identity,session);
    },offer,this);
}

ClipReceipt Core::commitClipboard(ClipboardMessage message) {
    struct Commit {
        ClipboardMessage message;
        Core* core;
        std::weak_ptr<int> life;
        Deadline until;
        Fd done=makeEvent();
        std::atomic_bool cancelled{false};
        std::atomic<ClipReceipt> result{ClipReceipt::Rejected};
        Commit(ClipboardMessage value,Core& owner):message(std::move(value)),core(&owner),
            life(owner.lifetime()),until(nowMs()+5000){}
    };
    auto commit=std::make_shared<Commit>(std::move(message),*this);
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,+[](gpointer data)->gboolean{
        auto state=*static_cast<std::shared_ptr<Commit>*>(data);
        try{
            require(state->life.lock()&&!state->cancelled&&!stopped()&&nowMs()<state->until);
            auto& c=*state->core;
            std::lock_guard guard(c.clipboardLeaseMutex);
            require(!c.quitting&&c.clipboardSession==state->message.session);
            if(locked.load()){
                c.deferredClipboard=std::move(state->message);
                ++c.clipboardGeneration;
                state->result=ClipReceipt::Accepted;
            }else{
                putClipboard(state->message.text);
                c.deferredClipboard.reset();
                ++c.clipboardGeneration;
                state->result=ClipReceipt::Written;
            }
        }catch(...){}
        signalEvent(state->done.get());
        return G_SOURCE_REMOVE;
    },new std::shared_ptr<Commit>(commit),+[](gpointer data){delete static_cast<std::shared_ptr<Commit>*>(data);});
    // Do not join a receiver that is waiting for this GUI thread during exit.
    pollfd fds[]={{commit->done.get(),POLLIN,0},{stopFd(),POLLIN,0}};
    int result;
    do{
        auto remaining=std::max<int64_t>(0,commit->until-nowMs());
        result=::poll(fds,2,int(remaining));
    }while(result<0&&errno==EINTR);
    if(result<=0||fds[1].revents||!(fds[0].revents&POLLIN)){
        commit->cancelled=true;return ClipReceipt::Rejected;
    }
    return commit->result.load();
}

void Core::updateBackend() {
    if(!started||quitting)return;
    if(backendReading){backendAgain=true;return;}
    if(backendTimer)return;
    backendTimer=g_timeout_add(100,+[](gpointer data)->gboolean{
        auto& c=*static_cast<Core*>(data);c.backendTimer=0;c.queryBackend();return G_SOURCE_REMOVE;
    },this);
}

void Core::queryBackend(){
    if(quitting||backendReading)return;
    if(backendThread.joinable())backendThread.join();
    backendReading=true;auto epoch=statusEpoch;
    auto generation=clipboardGeneration;
    auto pending=locked.load()?std::optional<ClipboardMessage>{}:std::exchange(deferredClipboard,{});
    backendThread=std::thread([this,epoch,generation,pending=std::move(pending)]() mutable {
        Backend current=Backend::Unavailable;Adapter adapter;bool conflict=false;
        try{current=activeBackend();adapter=adapterFor(current);conflict=officialServiceConflict();}catch(...){}
        // Reuse the existing backend worker; no extra resident thread or polling.
        if(pending&&!ownsClipboard(*pending))pending.reset();
        post([current,conflict,adapter=std::move(adapter),epoch,generation,pending=std::move(pending)](Core& c) mutable {
            c.backendReading=false;
            if(epoch==c.statusEpoch){
                c.applyBackend(current,adapter,conflict);
                std::lock_guard guard(c.clipboardLeaseMutex);
                if(pending&&generation==c.clipboardGeneration&&c.clipboardSession==pending->session){
                    if(locked.load())c.deferredClipboard=std::move(pending);
                    else try{putClipboard(pending->text);++c.clipboardGeneration;}catch(...){}
                }
            }
            if(std::exchange(c.backendAgain,false))c.updateBackend();
        });
    });
}

void Core::applyBackend(Backend current,const Adapter& adapter,bool conflict){
    if(serviceConflict!=conflict){
        serviceConflict=conflict;applyNetworkUi();
        if(conflict&&app){
            const string message=string(ui::conflictWarning.get())+" "+tr("请在主页查看并复制恢复命令。","See Home for the recovery commands.");
            toast(message,true);
            auto* note=g_notification_new(title);
            g_notification_set_body(note,message.c_str());
            g_notification_set_default_action(note,"app.show-recovery");
            g_notification_add_button(note,tr("查看恢复命令","Show recovery commands"),"app.show-recovery");
            g_application_send_notification(G_APPLICATION(app),"service-conflict",note);g_object_unref(note);
        }else if(app)g_application_withdraw_notification(G_APPLICATION(app),"service-conflict");
    }
    bool changed=source!=current;
    if(changed){
        ++statusEpoch;source=current;
        deferredClipboard.reset();++clipboardGeneration;
        stopStatusWatch();startCollector();
    }
    if(changed||adapter!=listener.binding)listener.rebind(adapter);
    syncStatusWatch();scheduleRefresh();
}

void Core::syncStatusWatch(){
    statusUiVisible=windowVisible()||picker.window();
    auto wanted=started?source:Backend::Unavailable;
    if(watchedStatus==wanted)return;
    stopStatusWatch();
    if(wanted==Backend::Unavailable||quitting)return;
    statusCancel=makeEvent();watchedStatus=wanted;
    const int cancel=statusCancel.get();const auto generation=watchGeneration;
    statusThread=std::thread([this,cancel,generation]{
        auto wake=[&](StatusEvent event,bool shares){
            bool refresh=event!=StatusEvent::Changed;
            {
                std::lock_guard guard(clipboardLeaseMutex);
                if(refresh){clipboardIdentity.clear();clipboardSession.clear();}
                else refresh=clipboardIdentity.empty()||clipboardSession.empty();
            }
            if(refresh&&event!=StatusEvent::Disconnected)try{
                auto scope=accountScope(identityStatus());
                if(validScope(scope)){
                    std::lock_guard guard(clipboardLeaseMutex);
                    clipboardIdentity=std::move(scope.first);clipboardSession=std::move(scope.second);
                }
            }catch(...){}
            if(!statusUiVisible)return;
            if(shares)sharePosted=true;
            if(!statusPosted.exchange(true)){
                post([generation](Core& c){
                    if(c.watchGeneration!=generation)return;
                    c.statusPosted=false;c.scheduleRefresh();
                });
            }
        };
        unsigned delay=1000;
        while(!stopped()){
            pollfd check{cancel,POLLIN,0};
            if(::poll(&check,1,0)!=0)break;
            try{
                watchStatus(cancel,[&](StatusEvent event,bool shares){delay=1000;wake(event,shares);});
            }catch(...){}
            pollfd fds[]={{cancel,POLLIN,0},{stopFd(),POLLIN,0}};
            if(::poll(fds,2,0)!=0)break;
            // Reconnect a broken event stream; healthy hidden windows never poll.
            wake(StatusEvent::Disconnected,false);post([](Core& c){c.updateBackend();});
            int n;
            do{n=::poll(fds,2,delay);}while(n<0&&errno==EINTR);
            if(n!=0)break;
            delay=std::min(delay*2,30000u);
        }
    });
}
void Core::stopStatusWatch(){
    ++watchGeneration;
    if(statusCancel)signalEvent(statusCancel.get());
    if(statusThread.joinable())statusThread.join();
    statusCancel.close();watchedStatus=Backend::Unavailable;
    {std::lock_guard guard(clipboardLeaseMutex);clipboardIdentity.clear();clipboardSession.clear();}
    sharePosted=false;statusPosted=false;
}
void Core::windowActivity(){
    if(window&&gtk_window_is_active(window))scheduleRefresh();
}

void Core::scheduleRefresh(){
    if(!started||quitting||(!windowVisible()&&!picker.window()))return;
    refreshAgain=true;
    if(refreshing||networkPending||refreshTimer)return;
    refreshTimer=g_timeout_add(250,+[](gpointer data)->gboolean{
        auto& c=*static_cast<Core*>(data);c.refreshTimer=0;
        if(c.quitting||(!c.windowVisible()&&!c.picker.window()))return G_SOURCE_REMOVE;
        if(!c.refreshing&&!c.networkPending&&c.quietRefreshAllowed()){
            c.refreshAgain=false;
            if(c.sharePosted.exchange(false))c.refreshVisibleShares();
            c.refresh(true);
        }
        return G_SOURCE_REMOVE;
    },this);
}

void Core::startCollector() {
    {
        std::lock_guard guard(collectorMutex);
        collectorDir=source==Backend::Unavailable?string{}:settings.receiveDir;
        collectorChanged=true;
    }
    if(!collectorThread.joinable())collectorThread=std::thread([this]{
        std::unique_ptr<FileCollector> collector;
        for(;;){
            string dir;
            {
                std::unique_lock guard(collectorMutex);
                collectorWake.wait(guard,[&]{return quitting||collectorChanged;});
                if(quitting)break;
                collectorChanged=false;dir=collectorDir;
            }
            collector.reset();
            if(dir.empty()||quitting)continue;
            try{collector=std::make_unique<FileCollector>(dir,[this](const string& why){
                if(!quitting&&!stopped())notify(why,tr("自动收件","Auto-receive"),true);
            });
            collector->waitForLogin=[](int cancel){
                struct Ready {};
                try{watchStatus(cancel,[](StatusEvent,bool){if(inboxReady(identityStatus()))throw Ready{};});}
                catch(const Ready&){return;}
                throw Error{};
            };
            collector->start();
            }catch(...){collector.reset();if(!quitting)notify(tr("无法启动自动收件。","Cannot start automatic receive."),title,true);}
        }
    });
    collectorWake.notify_one();
}
void Core::setReceiveDir(const string& directory) {
    if (directory.empty() || directory == settings.receiveDir) return;
    try {
        auto updated = settings;
        updated.receiveDir = directory;
        saveSettings(updated);
        settings = std::move(updated);
    } catch (const Error& error) {
        notify(error.what(), title, true);
        return;
    }
    startCollector();
    applySettingsUi();
}

void Core::setAutostart(bool enabled) {
    try {
        tn::setAutostart(enabled);
    } catch (const std::exception& exc) {
        notify(exc.what() && *exc.what() ? exc.what() : ui::autostartFailed.get(),
               tr("自动启动", "Autostart"), true);
    }
    applySettingsUi();
}

void Core::shortcutReady(bool available, const string& description) {
    shortcutAvailable = available;
    shortcutText = description.empty() ? acceleratorLabel(settings.hotkey) : description;
    applySettingsUi();
}

void Core::notify(const string& body, const string& heading, bool error) {
    post([body,heading,error](Core& self){
        self.toast(body,error);
        if(error&&self.app){
            GNotification* note=g_notification_new(heading.c_str());g_notification_set_body(note,body.c_str());
            g_application_send_notification(G_APPLICATION(self.app),"message",note);g_object_unref(note);
        }
    });
}
} // namespace tn
