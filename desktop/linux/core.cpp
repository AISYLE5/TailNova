// SPDX-License-Identifier: BSD-3-Clause
#include "core.hpp"
#include "../common/workspace.hpp"
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <cstring>
#include <algorithm>

#include "../common/status-events.hpp"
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
    deferredClipboard.reset();++clipboardGeneration;
    if(app&&g_object_get_data(G_OBJECT(app),"tn-background-core")==this)
        g_object_set_data(G_OBJECT(app),"tn-background-core",nullptr);
    if(backendTimer){g_source_remove(backendTimer);backendTimer=0;}
    if(refreshTimer){g_source_remove(refreshTimer);refreshTimer=0;}
    requestStop();
    picker.close();destroyWindow();stopStatusWatch();
    if(busRetry){g_source_remove(busRetry);busRetry=0;}
    detachSystemBus();
    watcher.reset();collector.reset();listener.stop();
    if(backendThread.joinable())backendThread.join();
    if(refreshThread.joinable())refreshThread.join();
    queue.stop();
}

void Core::refresh(bool quiet,bool all) {
    if (refreshing || networkPending || quitting) return;
    if (refreshThread.joinable()) refreshThread.join();
    refreshing = true;
    bool withPrefs=all||networkPage;
    if(!quiet){model={};if(all)model.subtitle=ui::refreshing.get();applyNetworkUi();}
    else syncRefreshUi();
    auto epoch=statusEpoch;
    refreshThread=std::thread([this,withPrefs,epoch]{
        auto result=ui::Devices::load(withPrefs);
        post([model=std::move(result),withPrefs,epoch](Core& c)mutable{
            if(epoch==c.statusEpoch)c.networkResult(std::move(model),withPrefs);
            else {c.refreshing=false;c.syncRefreshUi();c.scheduleRefresh();}
        });
    });
}

void Core::networkResult(ui::Devices result,bool withPrefs) {
    refreshing = false;
    model = std::move(result);
    applyNetworkUi();
    picker.devicesUpdated(model);
    if(networkPage&&!withPrefs)refresh(true);
    else if(refreshAgain){refreshAgain=false;scheduleRefresh();}
}

void Core::changeNetworkPreference(NetworkSetting setting,const string& value){
    if(quitting)return;
    if(setting==NetworkSetting::BypassRoutes&&!model.bypassEditable()){applyNetworkUi();toast(tr("当前核心不支持绕行规则。","Bypass rules are unavailable for the current core."),true);return;}
    if(!networkAvailable()){applyNetworkUi();toast(tr("请等待当前网络操作完成后重试。","Wait for the current network operation and try again."),true);return;}
    if(refreshThread.joinable())refreshThread.join();
    networkPending=true;refreshing=true;
    auto scope=model.identity;auto epoch=statusEpoch;
    applyNetworkUi();
    refreshThread=std::thread([this,scope,setting,value,epoch]{
        struct Result { ui::Devices model; string error; };
        auto result=std::make_shared<Result>();
        try{result->model=ui::Devices::from(editNetwork(scope,setting,value));}
        catch(const Error& e){result->error=e.hasMessage()?e.what():tr("网络设置未完成。","Network setting not completed.");}
        catch(...){result->error=tr("网络设置未完成。","Network setting not completed.");}
        post([result,epoch](Core& c){
            c.networkPending=false;c.refreshing=false;
            if(epoch!=c.statusEpoch){c.scheduleRefresh();return;}
            if(result->error.empty())c.networkResult(std::move(result->model),true);
            else {c.toast(result->error,true);c.refresh();}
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
    bool known=false;
    for(int i=0;i<model.totalCount();++i)if(auto* d=model.device(i);d&&d->key==key){known=true;break;}
    if(!known)return;
    try {
        auto updated=settings;
        const bool was=containsPeerKey(updated.selectedPeers,key);
        if(was!=checked){
            if(!togglePeerKey(updated.selectedPeers,key,checked)){
                toast(tr("已达到可勾选设备数量上限。","The device selection limit has been reached."),true);
            }else{
                saveSettings(updated);
                settings=std::move(updated);
            }
        }
    }catch(const Error& e){notify(e.what(),title,true);}
    applyNetworkUi();
}

void Core::clearPeerSelection(){
    if(quitting||settings.selectedPeers.empty())return;
    try{
        auto updated=settings;updated.selectedPeers.clear();saveSettings(updated);settings=std::move(updated);
    }catch(const Error& e){notify(e.what(),title,true);}
    applyNetworkUi();
}

void Core::queuePayload(Payload payload,const string& destination) {
    queuePayload(std::move(payload),PeerKeys{destination});
}
void Core::queuePayload(Payload payload,const PeerKeys& destinations) {
    if(destinations.empty()||quitting||locked)return;
    // One immutable clipboard/file snapshot, with independent progress and cancellation
    // for each recipient. Transport revalidates the stable key immediately before sending.
    Job job;job.item=std::move(payload);
    try {
        for(const auto& key:destinations){
            auto task=progress.add(job.item);
            auto name=key;
            for(int i=0;i<model.totalCount();++i)if(auto* d=model.device(i);d&&d->key==key){
                name=d->name.empty()?d->label:d->name;break;
            }
            task->target(name);
            job.recipients.push_back({key,task});
        }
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
    }catch(const std::exception& exc){job.failAll(exc.what());sendFailed(exc.what());}
    catch(...){job.failAll(ui::transferFailed.get());sendFailed({});}
}

void Core::requestSend(PathList paths, const string& token) {
    if(quitting||locked||(paths.empty()&&clipboardPending))return;
    // Choose-each-time deliberately ignores remembered switches; checked mode
    // never falls back to a picker when its recipient list is empty.
    if(settings.sendMode==SendMode::ChooseEachTime){
        if(picker.open(std::move(paths),token)){
            // A visible Home already has a useful device model; don't leave the
            // picker blank during a fresh LocalAPI read.
            if(windowVisible()&&model.available())picker.devicesUpdated(model);
            refresh(true);
        }
        return;
    }
    auto destinations=settings.selectedPeers; // immutable recipients for this action
    if(destinations.empty()){showNoCheckedRecipients();return;}
    if(!paths.empty()){
        Payload payload;payload.paths=std::move(paths);
        queuePayload(std::move(payload),destinations);
        return;
    }
#ifdef GDK_WINDOWING_WAYLAND
    if(GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default())&&(!window||!gtk_window_is_active(window))){
        // Wayland provides clipboard offers to the active surface only.
        // The temporary surface captures ONCE for all checked destinations.
        picker.open({},token,std::move(destinations));
        return;
    }
#endif
    captureClipboard(destinations);
}

void Core::captureClipboard(const PeerKeys& destinations) {
    if(clipboardPending||destinations.empty())return;
    clipboardPending=true;
    tn::captureClipboard([this,life=lifetime(),destinations](Payload payload,string error){
        if(!life.lock()||quitting)return;
        clipboardPending=false;
        if(locked)return;
        if(!error.empty()){
            notify(error,tr("发送失败","Send failed"),true);
            return;
        }
        queuePayload(std::move(payload),destinations);
    });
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
            require(!c.quitting);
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
                if(pending&&generation==c.clipboardGeneration){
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
    auto wanted=started&&windowVisible()?source:Backend::Unavailable;
    if(watchedStatus==wanted)return;
    stopStatusWatch();
    if(wanted==Backend::Unavailable||quitting)return;
    statusCancel=makeEvent();watchedStatus=wanted;
    const int cancel=statusCancel.get();const auto generation=watchGeneration;
    statusThread=std::thread([this,cancel,generation]{
        auto wake=[&](StatusEvent event,bool shares){
            if(shares)sharePosted=true;
            if(event!=StatusEvent::Changed){
                post([generation](Core& c){
                    if(c.watchGeneration!=generation)return;
                    c.scheduleRefresh();
                });
            }else if(!statusPosted.exchange(true)){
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
            // UI-only reconnect; no idle polling in the closed-window case.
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
    collector.reset();
    if (source == Backend::Unavailable) return;
    collector = std::make_unique<FileCollector>(
        settings.receiveDir, [this](const string& why) {
            if (!quitting && !stopped()) notify(why, tr("自动收件", "Auto-receive"), true);
        });
    collector->start();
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

void Core::rebindClipboardListener() {
    if(!locked)updateBackend();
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
