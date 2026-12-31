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
    case SendPhase::Preparing:return tr(TN_TEXT("正在准备"),TN_TEXT("Preparing"));
    case SendPhase::Sending:return tr(TN_TEXT("正在发送"),TN_TEXT("Sending"));
    case SendPhase::Confirming:return tr(TN_TEXT("确认中"),TN_TEXT("Confirming"));
    case SendPhase::Cancelling:return tr(TN_TEXT("正在取消"),TN_TEXT("Cancelling"));
    case SendPhase::Cancelled:return tr(TN_TEXT("已取消"),TN_TEXT("Cancelled"));
    case SendPhase::Complete:
        if(s.clipboard==ClipReceipt::Accepted)return tr(TN_TEXT("对方已接收"),TN_TEXT("Accepted by recipient"));
        if(s.clipboard==ClipReceipt::Written)return tr(TN_TEXT("已写入对方剪贴板"),TN_TEXT("Written to clipboard"));
        return tr(TN_TEXT("发送完成"),TN_TEXT("Sent"));
    case SendPhase::Failed:return tr(TN_TEXT("发送失败"),TN_TEXT("Send failed"));
    }
    return {};
}
NativeString sendStatus(const SendInfo& s){
    auto text=sendPhaseLabel(s);
    if(s.skipped)text+=tr(TN_TEXT(" · 跳过 "),TN_TEXT(" · Skipped "))+number(s.skipped);
    if(!s.target.empty())text+=TN_TEXT(" · ")+s.target;
    return text;
}
NativeString ProgressListing::caption()const{
    if(single())return sendStatus(rows.front());
    if(rows.empty())return tr(TN_TEXT("发送进度"),TN_TEXT("Send progress"));
    if(!active&&!queued)return NativeString(tr(TN_TEXT("最近发送"),TN_TEXT("Recent sends")))+(total>rows.size()?TN_TEXT(" · ")+number(offset+1)+TN_TEXT("–")+number(offset+rows.size())+TN_TEXT("/")+number(total):NativeString{});
    NativeString text;
    if(active)text=number(active)+tr(TN_TEXT(" 发送中"),TN_TEXT(" sending"));
    if(queued){
        if(active)text+=TN_TEXT(" · ");
        text+=number(queued)+tr(TN_TEXT(" 等待"),TN_TEXT(" queued"));
    }
    if(hidden)text+=TN_TEXT(" · +")+number(hidden);
    if(total>rows.size())text+=TN_TEXT(" · ")+number(offset+1)+TN_TEXT("–")+number(offset+rows.size())+TN_TEXT("/")+number(total);
    return text;
}
NativeString sendDetail(const SendInfo& s){
    if(s.terminal()&&s.recipients>1&&s.succeeded+s.failed+s.cancelled==s.recipients){
        auto result=tr(TN_TEXT("成功 "),TN_TEXT("Sent "))+number(s.succeeded)+TN_TEXT("/")+number(s.recipients);
        if(s.failed)result+=tr(TN_TEXT(" · 失败 "),TN_TEXT(" · Failed "))+number(s.failed);
        if(s.cancelled)result+=tr(TN_TEXT(" · 取消 "),TN_TEXT(" · Cancelled "))+number(s.cancelled);
        if(!s.error.empty())result+=TN_TEXT(" · ")+s.error;
        return result;
    }
    if(s.phase==SendPhase::Cancelled)return s.error.empty()?tr(TN_TEXT("未开始传输"),TN_TEXT("Not started")):s.error;
    if(s.phase==SendPhase::Failed&&!s.error.empty())return s.error;
    NativeString detail;
    if(s.items>1){
        detail=number(s.phase==SendPhase::Complete?s.items:s.current)+TN_TEXT("/")+number(s.items);
    }
    if(s.measured){
        if(!detail.empty())detail+=TN_TEXT(" · ");
        auto sent=bytesLabel(s.sent);
        if(s.total){
            auto total=bytesLabel(*s.total);
            auto unit=sent.find(TN_TEXT(" "));
            if(unit!=NativeString::npos&&total.ends_with(sent.substr(unit)))sent.resize(unit);
            detail+=sent+TN_TEXT(" / ")+total;
            if(*s.total)detail+=TN_TEXT(" · ")+number(uint64_t(std::min(100.,100.*double(s.sent)/double(*s.total))))+TN_TEXT("%");
        }else detail+=sent+tr(TN_TEXT(" 已发送 · 总量未知"),TN_TEXT(" sent (size unknown)"));
    }else if(s.phase==SendPhase::Sending){
        if(!detail.empty())detail+=TN_TEXT(" · ");
        detail+=tr(TN_TEXT("等待字节进度"),TN_TEXT("Waiting for byte progress"));
    }
    if(s.confirmed&&s.phase!=SendPhase::Complete&&s.items>1)
        detail+=TN_TEXT(" · ")+number(s.confirmed)+tr(TN_TEXT(" 项已确认"),TN_TEXT(" confirmed"));
    return detail;
}
NativeString sendSpeed(const SendInfo& s){
    if(s.phase!=SendPhase::Sending)return {};
    return s.speed?bytesLabel(*s.speed)+TN_TEXT("/s"):NativeString{};
}
SendProgress::SendProgress(uint64_t id,NativeString label,size_t items,std::function<void(bool)> wake,std::shared_ptr<SendBatch> group)
    :batch(std::move(group)),wake(std::move(wake)){
    require(bool(cancel));info.id=id;info.label=std::move(label);info.items=items;
}
SendInfo SendProgress::snapshot() const {
    std::lock_guard guard(lock);auto copy=info;
    if(batch){
        copy.recipients=batch->recipients;copy.skipped=batch->skipped;
        copy.succeeded=batch->sent;copy.failed=batch->failed;copy.cancelled=batch->cancelled;
    }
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
        if(queued&&batch)++batch->cancelled;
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
std::shared_ptr<SendProgress> ProgressBook::add(const Payload& p,std::shared_ptr<SendBatch> batch){
    size_t items=p.paths.size()+!p.png.empty();
#ifdef _WIN32
    if(p.bitmap&&p.png.empty())++items;
#endif
    std::weak_ptr<State> weak=state;
    uint64_t id;
    {std::lock_guard guard(state->lock);id=++state->nextId;}
    auto entry=std::make_shared<SendProgress>(id,sendItemLabel(p),std::max(size_t(1),items),[weak](bool urgent){
        if(auto data=weak.lock())data->notify(false,urgent);
    },std::move(batch));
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
ProgressListing ProgressBook::listing(size_t limit,bool history,size_t offset) const{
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
    v.failed=!finished.empty()&&(finished.back().phase==SendPhase::Failed||finished.back().failed||finished.back().skipped);
    vector<SendInfo> ordered;
    for(auto& s:running)ordered.push_back(std::move(s));
    for(auto& s:queued)ordered.push_back(std::move(s));
    if(history)for(auto it=finished.rbegin();it!=finished.rend();++it)ordered.push_back(std::move(*it));
    else if(ordered.empty()&&!finished.empty())ordered.push_back(std::move(finished.back()));
    v.total=ordered.size();
    limit=std::max(size_t(1),limit);
    v.offset=v.total?std::min(offset,((v.total-1)/limit)*limit):0;
    for(size_t i=v.offset;i<v.total&&v.rows.size()<limit;++i)v.rows.push_back(std::move(ordered[i]));
    // Omitted completed history is not another active transfer.
    auto shown=std::count_if(v.rows.begin(),v.rows.end(),[](const SendInfo& s){return !s.terminal();});
    v.hidden=v.active+v.queued-size_t(shown);
    return v;
}
void OutgoingMatch::start(size_t first,vector<OutgoingItem> items){
    base=first;batch.clear();
    for(auto& item:items){require(validSession(item.id));batch.push_back({std::move(item)});}
    if(!batch.empty())progress->file(base,batch.front().item.name,batch.front().item.knownSize);
}
void OutgoingMatch::finish(size_t n){batch.clear();progress->confirmed(n);}
void OutgoingMatch::unavailable(){if(!batch.empty())progress->uncertain();}
void OutgoingMatch::observe(const std::optional<vector<OutgoingTransfer>>& snapshot){
    if(!snapshot||batch.empty())return;
    std::optional<size_t> selected;
    for(const auto& record:*snapshot){
        if(record.peer!=peer)continue;
        auto found=std::find_if(batch.begin(),batch.end(),[&](const Item&i){return i.item.id==record.id;});
        if(found==batch.end())continue;
        auto& size=found->item.knownSize;
        if(record.total&&size&&record.total!=size)continue;
        // IPN snapshots include unchanged transfers. Only a new observation
        // should refresh the speed sample or wake the progress window.
        if(found->observed&&record.sent<=found->sent&&(!record.finished||found->finished)&&(!record.total||size))continue;
        auto name=utf8(found->item.name);
        if(name!=record.name&&name!=percentDecode(record.name))continue;
        found->observed=true;
        if(record.total)size=record.total;
        found->sent=std::max(found->sent,record.sent);found->finished=found->finished||record.finished;
        size_t index=size_t(found-batch.begin());
        if(!selected||index>*selected)selected=index;
    }
    if(!selected)return;
    auto current=progress->snapshot();size_t index=base+*selected;
    if(index<current.current)return;
    auto& item=batch[*selected];auto size=item.item.knownSize;
    if(index!=current.current)progress->file(index,item.item.name,size);
    progress->bytes(index,item.sent,size,item.finished);
}
OutgoingWatch::OutgoingWatch(const string& peer,std::shared_ptr<SendProgress> p)
    :match(peer,std::move(p)){
    if(!cancel)return;
    // Exact random IDs remove the need to block a send waiting for baseline
    // history: progress is an optional asynchronous observation only.
    try{worker=std::thread([this]{
        try{watchOutgoing(event(),[this](auto snapshot){std::lock_guard guard(lock);match.observe(snapshot);});}catch(...){}
        std::lock_guard guard(lock);match.unavailable();
    });}catch(...){}
}
OutgoingWatch::~OutgoingWatch(){stop();if(worker.joinable())worker.join();}
void OutgoingWatch::retarget(const string& peer,std::shared_ptr<SendProgress> progress){
    std::lock_guard guard(lock);match=OutgoingMatch(peer,std::move(progress));
}
void OutgoingWatch::start(size_t first,vector<OutgoingItem> items){
    std::lock_guard guard(lock);match.start(first,std::move(items));
}
void OutgoingWatch::finish(size_t confirmed){std::lock_guard guard(lock);match.finish(confirmed);}
} // namespace tn
