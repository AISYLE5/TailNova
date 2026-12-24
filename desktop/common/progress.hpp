// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <functional>
#include <algorithm>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <set>
#include <map>
#include <chrono>
#include <atomic>

namespace tn {
enum class SendPhase { Queued, Preparing, Sending, Confirming, Cancelling, Complete, Failed, Cancelled };
#ifdef _WIN32
using WatchCancel=HANDLE;
#else
using WatchCancel=int;
#endif
struct SendInfo {
    uint64_t id=0;
    SendPhase phase=SendPhase::Queued;
    NativeString label,target,file,error;
    size_t items=1,current=1,confirmed=0;
    uint64_t sent=0;
    std::optional<uint64_t> total;
    bool measured=false;
    ClipReceipt clipboard=ClipReceipt::Rejected;
    std::optional<uint64_t> speed; // measured bytes per second, never estimated from file size
    bool operator==(const SendInfo&)const=default;
    bool terminal() const {return phase==SendPhase::Complete||phase==SendPhase::Failed||phase==SendPhase::Cancelled;}
    bool cancellable() const {return !terminal()&&phase!=SendPhase::Cancelling;}
    std::optional<double> fraction() const {
        if(phase==SendPhase::Complete)return 1.;
        if(!measured||!total||!*total)return {};
        return std::min(1.,double(sent)/double(*total));
    }
};
NativeString sendPhaseLabel(const SendInfo&);
NativeString sendDetail(const SendInfo&);
NativeString sendSpeed(const SendInfo&);
NativeString sendItemLabel(const Payload&);
NativeString fileLeaf(NativeView path);

class SendProgress {
public:
    using Clock=std::chrono::steady_clock;
    SendProgress(uint64_t id,NativeString label,size_t items,std::function<void(bool)> wake);
    SendInfo snapshot() const;
    bool preparing();
    void requestCancel();
    bool cancelRequested() const {return cancelFlag.load(std::memory_order_acquire);}
    void checkCancelled() const {
        require(!cancelRequested(),tr(TN_TEXT("操作已取消。"),TN_TEXT("Cancelled.")));
    }
#ifdef _WIN32
    WatchCancel cancelEvent() const {return cancel.h;}
#else
    WatchCancel cancelEvent() const {return cancel.get();}
#endif
    void target(NativeString value);
    void file(size_t index,NativeString name,std::optional<uint64_t> size={});
    void bytes(size_t index,uint64_t count,std::optional<uint64_t> size,bool finished,Clock::time_point now=Clock::now());
    void uncertain();
    void confirmed(size_t count);
    void clipboardResult(ClipReceipt receipt);
    void complete();
    void fail(NativeString reason);
private:
    template<class Fn> void update(Fn fn,bool finishing=false,bool urgent=true) {
        {std::lock_guard guard(lock);if(info.terminal()||(!finishing&&info.phase==SendPhase::Cancelling))return;
            auto phase=info.phase;fn(info);urgent=urgent||phase!=info.phase;}
        notify(urgent);
    }
    void notify(bool urgent=true) {if(wake)try{wake(urgent);}catch(...){}}
    mutable std::mutex lock;
    SendInfo info;
    std::optional<Clock::time_point> sampleAt;
    uint64_t sampleBytes=0;
    std::atomic_bool cancelFlag=false;
#ifdef _WIN32
    Handle cancel{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
#else
    Fd cancel=makeEvent();
#endif
    std::function<void(bool)> wake;
};

struct ProgressListing {
    vector<SendInfo> rows;
    size_t active=0,queued=0,hidden=0;
    bool failed=false;
    bool operator==(const ProgressListing&)const=default;
};
// One short in-memory history per existing desktop process, no extra daemon.
class ProgressBook {
    struct State {
        std::mutex lock;
        vector<std::shared_ptr<SendProgress>> entries;
        uint64_t nextId=0;
        std::function<void(bool,bool)> wake;
        void notify(bool show,bool urgent);
    };
    std::shared_ptr<State> state=std::make_shared<State>();
public:
    void onChange(std::function<void(bool,bool)> wake);
    std::shared_ptr<SendProgress> add(const Payload&);
    ProgressListing listing(size_t limit=4,bool history=true) const;
    void cancel(uint64_t id);
};

// Native daemon IPN notifications supply real byte counts. A missing or
// inaccessible subscription must never stop an otherwise authorized send.
struct OutgoingTransfer {
    string id,peer,name;
    uint64_t sent=0;
    std::optional<uint64_t> total;
    std::optional<int64_t> started;
    bool finished=false;
};
std::optional<vector<OutgoingTransfer>> parseOutgoingFiles(string_view json);
using OutgoingConsumer=std::function<void(std::optional<vector<OutgoingTransfer>>)>;
void watchOutgoing(bool official,WatchCancel cancel,const OutgoingConsumer& consume);
// InitialState (2) forces a subscription acknowledgement even when the
// daemon has no previous outgoing files. NoPrivateKeys (16), OutgoingFiles (64).
inline constexpr string_view outgoingWatchRequest=
    "GET /localapi/v0/watch-ipn-bus?mask=82 HTTP/1.0\r\nHost: local-tailscaled.sock\r\nConnection: close\r\n\r\n";
// HTTP/1.0 streams contain complete JSON notifications separated by LF.
// Handle arbitrary split pipe/socket reads and bound buffering.
template<class Read> void readOutgoingWatch(Read read,const OutgoingConsumer& consume){
    string pending;char data[16384];bool headers=false;
    while(auto n=read(data,sizeof data)){
        require(pending.size()+n<=bodyLimit+headerLimit+4);
        pending.append(data,n);
        if(!headers){
            auto end=pending.find("\r\n\r\n");
            if(end==string::npos){require(pending.size()<=headerLimit+3);continue;}
            require(end<=headerLimit&&(pending.starts_with("HTTP/1.0 200 OK\r\n")||pending.starts_with("HTTP/1.1 200 OK\r\n")));
            // The HTTP/1.0 request deliberately asks for close-delimited data.
            string head=pending.substr(0,end);
            for(auto& ch:head)if(ch>='A'&&ch<='Z')ch+=32;
            require(head.find("\r\ntransfer-encoding:")==string::npos);
            pending.erase(0,end+4);headers=true;
        }
        size_t start=0;
        while(true){
            auto end=pending.find('\n',start);
            if(end==string::npos)break;
            if(end>start)consume(parseOutgoingFiles(string_view(pending).substr(start,end-start)));
            start=end+1;
        }
        if(start)pending.erase(0,start);
    }
}

struct OutgoingItem {
    NativeString name;
    std::optional<uint64_t> knownSize;
};
// Baseline and transfer IDs prevent completed history from being mistaken for
// a new send of the same file. Only peer-specific, expected filenames count.
class OutgoingMatch {
    struct Item { OutgoingItem item;string id;uint64_t sent=0;bool finished=false; };
    std::set<string> seen;
    vector<Item> batch;
    size_t base=0;
    int64_t startedAt=0;
    string peer;
    std::shared_ptr<SendProgress> progress;
    bool initial=true,ambiguous=false;
public:
    OutgoingMatch(string peer,std::shared_ptr<SendProgress> p):peer(std::move(peer)),progress(std::move(p)){}
    void observe(const std::optional<vector<OutgoingTransfer>>&);
    void start(size_t first,vector<OutgoingItem> items,int64_t since);
    void finish(size_t confirmed);
    void unavailable();
    bool initialized() const{return !initial;}
};

class OutgoingWatch {
    std::shared_ptr<SendProgress> progress;
    OutgoingMatch match;
    std::mutex lock;
    std::condition_variable ready;
    bool started=false;
#ifdef _WIN32
    Handle cancel{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    WatchCancel event()const{return cancel.h;}
    void stop(){if(cancel)SetEvent(cancel);}
#else
    Fd cancel=makeEvent();
    WatchCancel event()const{return cancel.get();}
    void stop(){if(cancel)signalEvent(cancel.get());}
#endif
    std::thread worker;
public:
    OutgoingWatch(bool official,const string& peer,std::shared_ptr<SendProgress>);
    ~OutgoingWatch();
    void start(size_t first,vector<OutgoingItem> items);
    void finish(size_t confirmed);
};
} // namespace tn
