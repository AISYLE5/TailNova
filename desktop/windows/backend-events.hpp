// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <bit>

namespace tn {
void invalidateBackendIdentity();
// Observe SCM state, configuration and creation/deletion without polling.
// Callbacks only signal the event; the receiver/UI does all RPC work itself.
// Windows 10+ supports the persistent subscription API in SecHost.
class BackendEvents {
    using Callback=void(CALLBACK*)(DWORD,void*);
    using Subscribe=DWORD(WINAPI*)(SC_HANDLE,int,Callback,void*,void**);
    using Unsubscribe=void(WINAPI*)(void*);
    static constexpr int databaseChange=0,propertyChange=1,statusChange=2;
    HMODULE dll{};
    Subscribe subscribe{};
    Unsubscribe unsubscribe{};
    SC_HANDLE manager{};
    SC_HANDLE services[2]{};
    void* inventoryRegistration{};
    void* registrations[3]{};
    unsigned count=0;
    ULONGLONG retryAt=0;
    std::atomic_bool rebuild=false;
    struct Context{BackendEvents* owner;bool inventory;};
    Context database{this,true},service{this,false};
    static void CALLBACK changed(DWORD events,void* context){
        auto& source=*static_cast<Context*>(context);
        if(source.inventory||(events&SERVICE_NOTIFY_DELETE_PENDING))source.owner->rebuild=true;
        invalidateBackendIdentity();SetEvent(source.owner->signal);
    }
    bool add(SC_HANDLE service,int kind){
        void* registration=nullptr;
        if(subscribe(service,kind,changed,kind==databaseChange?&database:&this->service,&registration)!=ERROR_SUCCESS||!registration)return false;
        if(kind==databaseChange)inventoryRegistration=registration;
        else registrations[count++]=registration;
        return true;
    }
    void clearServices(){
        // Unsubscribe waits for outstanding callbacks before returning.
        while(count){unsubscribe(registrations[--count]);registrations[count]=nullptr;}
        for(auto& service:services)if(service){CloseServiceHandle(service);service=nullptr;}
    }
public:
    Handle signal{CreateEventW(nullptr,FALSE,TRUE,nullptr)};
    BackendEvents(){
        require(bool(signal));
        dll=LoadLibraryExW(L"sechost.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(dll){
            subscribe=std::bit_cast<Subscribe>(GetProcAddress(dll,"SubscribeServiceChangeNotifications"));
            unsubscribe=std::bit_cast<Unsubscribe>(GetProcAddress(dll,"UnsubscribeServiceChangeNotifications"));
        }
    }
    BackendEvents(const BackendEvents&)=delete;
    ~BackendEvents(){
        if(inventoryRegistration)unsubscribe(inventoryRegistration);
        clearServices();
        if(manager)CloseServiceHandle(manager);
        if(dll)FreeLibrary(dll);
    }
    bool arm(){
        // The event remains valid throughout re-registration. Re-read the
        // backend only after all subscriptions are armed to cover this gap.
        // SCM sends an initial inventory callback (including a zero mask).
        // Replacing that subscription on every callback would loop forever.
        rebuild=false;clearServices();
        bool ready=subscribe&&unsubscribe;
        if(ready){
            if(!inventoryRegistration){
                if(manager)CloseServiceHandle(manager);
                manager=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT|SC_MANAGER_ENUMERATE_SERVICE);
            }
            ready=inventoryRegistration||(manager&&add(manager,databaseChange));
            if(manager){
                const wchar_t* names[]={L"Tailscale",L"TailNovaCore"};
                for(unsigned i=0;i<2;++i){
                    services[i]=OpenServiceW(manager,names[i],SERVICE_QUERY_STATUS|(i?SERVICE_QUERY_CONFIG:0));
                    if(!services[i]){
                        // Creation of a missing service is observed by SCM.
                        auto error=GetLastError();
                        if(error!=ERROR_SERVICE_DOES_NOT_EXIST&&error!=ERROR_SERVICE_MARKED_FOR_DELETE)ready=false;
                        continue;
                    }
                    bool status=add(services[i],statusChange);
                    // Official Tailscale only needs live status changes; its
                    // configuration and startup mode never create a conflict.
                    bool properties=i==0||add(services[i],propertyChange);
                    ready=ready&&status&&properties;
                }
            }
        }
        // Only a missing/failed subscription needs a recovery timer.
        retryAt=ready?0:nowMs()+10000;
        return ready;
    }
    void refresh(){if(rebuild.exchange(false)||timeout()==0)arm();}
    DWORD timeout() const {
        if(!retryAt)return INFINITE;
        auto now=nowMs();
        return now>=retryAt?0:DWORD(retryAt-now);
    }
};
} // namespace tn
