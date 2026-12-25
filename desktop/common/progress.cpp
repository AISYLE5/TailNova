// SPDX-License-Identifier: BSD-3-Clause
#include "progress.hpp"
#include <algorithm>
#include <cstdio>
#include <chrono>

namespace tn {
namespace {
NativeString number(uint64_t value){return nativeString(std::to_string(value));}
NativeString bytesLabel(uint64_t n){
    constexpr const char* units[]={"B","KiB","MiB","GiB","TiB"};
    double size=double(n);unsigned i=0;
    while(i<4&&size>=1024.){size/=1024.;++i;}
    char value[48]{};
    if(i==0)std::snprintf(value,sizeof value,"%llu B",(unsigned long long)n);
    else std::snprintf(value,sizeof value,"%.1f %s",size,units[i]);
    return nativeString(value);
}
string percentDecode(string_view text){
    auto hex=[](char ch)->int{
        if(ch>='0'&&ch<='9')return ch-'0';
        if(ch>='a'&&ch<='f')return ch-'a'+10;
        if(ch>='A'&&ch<='F')return ch-'A'+10;
        return -1;
    };
    string out;
    for(size_t i=0;i<text.size();++i){
        char ch=text[i];
        if(ch=='%'&&i+2<text.size()){
            int a=hex(text[i+1]),b=hex(text[i+2]);
            if(a>=0&&b>=0){out.push_back(char(a*16+b));i+=2;continue;}
        }
        out.push_back(ch);
    }
    return out;
}
}
NativeString fileLeaf(NativeView path){
#ifdef _WIN32
    auto end=path.find_last_not_of(L"\\/");
    if(end==NativeView::npos)return NativeString(path);
    auto slash=path.find_last_of(L"\\/",end);
#else
    auto end=path.find_last_not_of('/');
    if(end==NativeView::npos)return NativeString(path);
    auto slash=path.find_last_of('/',end);
#endif
    return NativeString(path.substr(slash==NativeView::npos?0:slash+1,end-(slash==NativeView::npos?0:slash+1)+1));
}
NativeString sendItemLabel(const Payload& p){
    if(!p.paths.empty()){
        auto label=fileLeaf(p.paths.front());
        if(p.paths.size()>1)label+=tr(TN_TEXT(" 等 "),TN_TEXT(" and "))+number(p.paths.size()-1)+tr(TN_TEXT(" 项"),TN_TEXT(" more"));
        return label;
    }
#ifdef _WIN32
    if(p.bitmap||!p.png.empty())
#else
    if(!p.png.empty())
#endif
        return tr(TN_TEXT("剪贴板图片"),TN_TEXT("Clipboard image"));
    return tr(TN_TEXT("剪贴板文字"),TN_TEXT("Clipboard text"));
}
NativeString sendPhaseLabel(const SendInfo& s){
    switch(s.phase){
    case SendPhase::Queued:return tr(TN_TEXT("等待发送"),TN_TEXT("Queued"));
    case SendPhase::Preparing:return tr(TN_TEXT("正在准备…"),TN_TEXT("Preparing…"));
    case SendPhase::Sending:return tr(TN_TEXT("正在发送…"),TN_TEXT("Sending…"));
    case SendPhase::Confirming:return tr(TN_TEXT("确认中…"),TN_TEXT("Confirming…"));
    case SendPhase::Cancelling:return tr(TN_TEXT("正在取消…"),TN_TEXT("Cancelling…"));
    case SendPhase::Cancelled:return tr(TN_TEXT("已取消"),TN_TEXT("Cancelled"));
    case SendPhase::Complete:
        if(s.clipboard==ClipReceipt::Accepted)return tr(TN_TEXT("对方已接收"),TN_TEXT("Accepted by recipient"));
        if(s.clipboard==ClipReceipt::Written)return tr(TN_TEXT("已写入对方剪贴板"),TN_TEXT("Written to clipboard"));
        return tr(TN_TEXT("发送完成"),TN_TEXT("Sent"));
    case SendPhase::Failed:return tr(TN_TEXT("发送失败"),TN_TEXT("Send failed"));
    }
    return {};
}
NativeString sendDetail(const SendInfo& s){
    if(s.phase==SendPhase::Cancelled)return s.error.empty()?tr(TN_TEXT("未开始传输"),TN_TEXT("Not started")):s.error;
    if(s.phase==SendPhase::Failed&&!s.error.empty())return s.error;
    NativeString detail;
    if(s.items>1){
        detail=number(s.phase==SendPhase::Complete?s.items:s.current)+TN_TEXT(" / ")+number(s.items)+tr(TN_TEXT(" 项"),TN_TEXT(" items"));
        if(s.confirmed&&s.phase!=SendPhase::Complete)detail+=TN_TEXT(" · ")+number(s.confirmed)+tr(TN_TEXT(" 项已确认"),TN_TEXT(" confirmed"));
    }
    if(s.measured){
        if(!detail.empty())detail+=TN_TEXT(" · ");
        detail+=bytesLabel(s.sent);
        if(s.total){
            detail+=TN_TEXT(" / ")+bytesLabel(*s.total);
            if(*s.total)detail+=TN_TEXT(" · ")+number(uint64_t(std::min(100.,100.*double(s.sent)/double(*s.total))))+TN_TEXT("%");
        }else detail+=tr(TN_TEXT(" 已发送 · 总量未知"),TN_TEXT(" sent (size unknown)"));
    }else if(s.phase==SendPhase::Sending){
        if(!detail.empty())detail+=TN_TEXT(" · ");
        detail+=tr(TN_TEXT("等待字节进度"),TN_TEXT("Waiting for byte progress"));
    }
    return detail;
}
NativeString sendSpeed(const SendInfo& s){
    if(s.phase!=SendPhase::Sending)return {};
    return s.speed?bytesLabel(*s.speed)+TN_TEXT("/s"):TN_TEXT("—");
}
SendProgress::SendProgress(uint64_t id,NativeString label,size_t items,std::function<void(bool)> wake)
    :wake(std::move(wake)){
    require(bool(cancel));info.id=id;info.label=std::move(label);info.items=items;
}
SendInfo SendProgress::snapshot() const {
    std::lock_guard guard(lock);auto copy=info;
    if(sampleAt&&Clock::now()-*sampleAt>=std::chrono::seconds(3))copy.speed.reset();
    return copy;
}
bool SendProgress::preparing(){
    bool begun=false;
    update([&](SendInfo& s){if(s.phase==SendPhase::Queued)s.phase=SendPhase::Preparing;begun=true;});
    return begun;
}
void SendProgress::requestCancel(){
    {
        std::lock_guard guard(lock);
        if(!info.cancellable())return;
        bool queued=info.phase==SendPhase::Queued;
        info.phase=queued?SendPhase::Cancelled:SendPhase::Cancelling;
        info.speed.reset();
        cancelFlag.store(true,std::memory_order_release);
#ifdef _WIN32
        SetEvent(cancel);
#else
        signalEvent(cancel.get());
#endif
    }
    notify();
}
void SendProgress::target(NativeString t){update([&](SendInfo&s){s.target=std::move(t);});}
void SendProgress::file(size_t i,NativeString n,std::optional<uint64_t> size){
    update([&](SendInfo&s){
        s.current=std::clamp(i,size_t(1),s.items);s.file=std::move(n);
        s.sent=0;s.total=size;s.measured=false;s.speed.reset();s.phase=SendPhase::Sending;
        sampleAt.reset();sampleBytes=0;
    });
}
void SendProgress::bytes(size_t i,uint64_t count,std::optional<uint64_t> size,bool finished,Clock::time_point now){
    update([&](SendInfo&s){
        if(i!=s.current)return;
        s.measured=true;s.total=size;s.sent=std::max(s.sent,count);
        if(size)s.sent=std::min(s.sent,*size);
        if(!sampleAt||s.sent<sampleBytes||now<*sampleAt){
            s.speed.reset();sampleAt=now;sampleBytes=s.sent;
        }else if(auto elapsed=now-*sampleAt;elapsed>=std::chrono::milliseconds(200)){
            auto rate=static_cast<long double>(s.sent-sampleBytes)/std::chrono::duration<long double>(elapsed).count();
            // 2^64 is exactly representable even when long double is IEEE double
            // (Windows ARM64); converting UINT64_MAX to floating point can round up.
            // Keep the integer conversion strictly below its exclusive upper bound.
            s.speed=rate>=0x1p64L?UINT64_MAX:uint64_t(rate);
            sampleAt=now;sampleBytes=s.sent;
        }
        s.phase=(finished||(size&&s.sent>=*size))?SendPhase::Confirming:SendPhase::Sending;
        if(s.phase!=SendPhase::Sending)s.speed.reset();
    },false,false);
}
void SendProgress::uncertain(){update([&](SendInfo&s){s.measured=false;s.speed.reset();sampleAt.reset();});}
void SendProgress::confirmed(size_t n){update([&](SendInfo&s){
    s.confirmed=std::min(n,s.items);
    if(s.confirmed==s.items){s.phase=SendPhase::Confirming;s.speed.reset();}
});}
void SendProgress::clipboardResult(ClipReceipt receipt){update([&](SendInfo&s){s.clipboard=receipt;});}
void SendProgress::complete(){update([](SendInfo&s){
    s.phase=SendPhase::Complete;s.confirmed=s.items;s.current=s.items;s.speed.reset();
    if(s.total&&s.measured)s.sent=*s.total;
},true);}
void SendProgress::fail(NativeString why){update([&](SendInfo&s){
    s.speed.reset();
    if(s.phase==SendPhase::Cancelling){
        s.phase=SendPhase::Cancelled;
        s.error=tr(TN_TEXT("请核对对方已收到的项目"),TN_TEXT("Check items already received"));
    }else{s.phase=SendPhase::Failed;s.error=std::move(why);}
},true);}
void ProgressBook::State::notify(bool show,bool urgent){
    std::function<void(bool,bool)> cb;{std::lock_guard guard(lock);cb=wake;}
    if(cb)try{cb(show,urgent);}catch(...){}
}
void ProgressBook::onChange(std::function<void(bool,bool)> wake){
    std::lock_guard guard(state->lock);state->wake=std::move(wake);
}
std::shared_ptr<SendProgress> ProgressBook::add(const Payload& p){
    size_t items=p.paths.size()+!p.png.empty();
#ifdef _WIN32
    if(p.bitmap&&p.png.empty())++items;
#endif
    std::weak_ptr<State> weak=state;
    uint64_t id;
    {std::lock_guard guard(state->lock);id=++state->nextId;}
    auto entry=std::make_shared<SendProgress>(id,sendItemLabel(p),std::max(size_t(1),items),[weak](bool urgent){
        if(auto data=weak.lock())data->notify(false,urgent);
    });
    {
        std::lock_guard guard(state->lock);
        auto& list=state->entries;
        size_t history=0;
        for(auto it=list.rbegin();it!=list.rend();++it)if((*it)->snapshot().terminal())++history;
        for(auto it=list.begin();it!=list.end()&&history>=8;){
            if((*it)->snapshot().terminal()){it=list.erase(it);--history;}else ++it;
        }
        list.push_back(entry);
    }
    state->notify(true,true);
    return entry;
}
void ProgressBook::cancel(uint64_t id){
    std::shared_ptr<SendProgress> entry;
    {
        std::lock_guard guard(state->lock);
        for(auto& p:state->entries)if(p->snapshot().id==id){entry=p;break;}
    }
    if(entry)entry->requestCancel();
}
ProgressListing ProgressBook::listing(size_t limit,bool history) const{
    vector<std::shared_ptr<SendProgress>> entries;
    {std::lock_guard guard(state->lock);entries=state->entries;}
    vector<SendInfo> running,queued,finished;
    ProgressListing v;
    for(const auto& p:entries){
        auto info=p->snapshot();
        if(info.terminal())finished.push_back(std::move(info));
        else if(info.phase==SendPhase::Queued){++v.queued;queued.push_back(std::move(info));}
        else {++v.active;running.push_back(std::move(info));}
    }
    v.failed=!finished.empty()&&finished.back().phase==SendPhase::Failed;
    auto add=[&](const SendInfo& s){if(v.rows.size()<limit)v.rows.push_back(s);};
    for(auto& s:running)add(s);
    for(auto& s:queued)add(s);
    if(history)for(auto it=finished.rbegin();it!=finished.rend();++it)add(*it);
    else if(running.empty()&&queued.empty()&&!finished.empty())add(finished.back());
    // Omitted completed history is not another active transfer.
    auto shown=std::count_if(v.rows.begin(),v.rows.end(),[](const SendInfo& s){return !s.terminal();});
    v.hidden=v.active+v.queued-size_t(shown);
    return v;
}
void OutgoingMatch::start(size_t first,vector<OutgoingItem> items,int64_t since){
    base=first;startedAt=since;batch.clear();ambiguous=false;
    for(auto& item:items)batch.push_back({std::move(item),{},0,false});
    if(!batch.empty())progress->file(base,batch.front().item.name,batch.front().item.knownSize);
}
void OutgoingMatch::finish(size_t n){
    batch.clear();progress->confirmed(n);
}
void OutgoingMatch::unavailable(){if(!batch.empty())progress->uncertain();}
void OutgoingMatch::observe(const std::optional<vector<OutgoingTransfer>>& snapshot){
    if(initial){
        if(snapshot)for(const auto& record:*snapshot)if(record.peer==peer)seen.insert(record.id);
        initial=false;return;
    }
    if(!snapshot)return;
    size_t selected=0;const OutgoingTransfer* latest=nullptr;
    for(const auto& record:*snapshot){
        if(record.peer!=peer)continue;
        bool fresh=seen.insert(record.id).second;
        if(batch.empty()||ambiguous)continue;
        auto found=std::find_if(batch.begin(),batch.end(),[&](const Item&i){return i.id==record.id;});
        if(found==batch.end()&&fresh&&!record.finished&&record.started&&*record.started>=startedAt){
            auto decoded=percentDecode(record.name);
            auto rawMatches=[&](const Item&i){return utf8(i.item.name)==record.name;};
            auto decodedMatches=[&](const Item&i){return utf8(i.item.name)==decoded;};
            bool hasDecoded=std::any_of(batch.begin(),batch.end(),decodedMatches);
            if(decoded!=record.name&&hasDecoded&&std::any_of(batch.begin(),batch.end(),rawMatches)){
                ambiguous=true;progress->uncertain();continue;
            }
            auto matches=[&](const Item&i){return hasDecoded?decodedMatches(i):rawMatches(i);};
            // Concurrent same-name external pushes are not distinguishable.
            // Fail closed on byte estimation if more than one is in progress.
            if(std::any_of(batch.begin(),batch.end(),[&](const Item&i){return !i.id.empty()&&!i.finished&&matches(i);})){
                ambiguous=true;progress->uncertain();continue;
            }
            found=std::find_if(batch.begin(),batch.end(),[&](const Item&i){return i.id.empty()&&matches(i);});
            if(found!=batch.end())found->id=record.id;
        }
        if(found==batch.end())continue;
        found->sent=std::max(found->sent,record.sent);found->finished=found->finished||record.finished;
        size_t index=size_t(found-batch.begin());
        if(!latest||index>=selected){selected=index;latest=&record;}
    }
    if(ambiguous||!latest)return;
    auto current=progress->snapshot();
    size_t index=base+selected;
    if(index<current.current)return; // never redisplay a previous file
    auto& item=batch[selected];
    auto size=latest->total?latest->total:item.item.knownSize;
    if(index!=current.current)progress->file(index,item.item.name,size);
    progress->bytes(index,item.sent,size,item.finished);
}
OutgoingWatch::OutgoingWatch(const string& peer,std::shared_ptr<SendProgress> p)
    : progress(std::move(p)),match(peer,progress){
    if(!cancel)return;
    try{worker=std::thread([this]{
        try{watchOutgoing(event(),[this](auto snapshot){
            std::lock_guard guard(lock);
            match.observe(snapshot);
            if(!started){started=true;ready.notify_all();}
        });}catch(...){}
        {std::lock_guard guard(lock);started=true;match.unavailable();}
        ready.notify_all();
    });}catch(...){return;}
    std::unique_lock guard(lock);
    if(!ready.wait_for(guard,std::chrono::milliseconds(750),[&]{return started;})){
        guard.unlock();stop();worker.join();
    }
}
OutgoingWatch::~OutgoingWatch(){stop();if(worker.joinable())worker.join();}
void OutgoingWatch::start(size_t first,vector<OutgoingItem> items){
    auto since=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    std::lock_guard guard(lock);match.start(first,std::move(items),since);
}
void OutgoingWatch::finish(size_t confirmed){std::lock_guard guard(lock);match.finish(confirmed);}
} // namespace tn
