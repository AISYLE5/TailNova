// SPDX-License-Identifier: BSD-3-Clause
#include "files.hpp"
#include "clipboard.hpp"
#include "protocol.hpp"
#include <algorithm>
#include <exception>
#include <limits>
#ifdef _WIN32
#include <bit>
#endif
#include <unordered_set>

namespace tn {
namespace {
NativeString imageName(){return nativeString("Clipboard-"+randomReceiveName()+".png");}
void cancellation(WatchCancel cancel){
    require(!stopped());
#ifdef _WIN32
    require(!cancel||WaitForSingleObject(cancel,0)==WAIT_TIMEOUT);
#else
    if(cancel>=0){pollfd p{cancel,POLLIN,0};int n;do{n=::poll(&p,1,0);}while(n<0&&errno==EINTR);require(n==0);}
#endif
}
void sendLocalFile(string_view peer,const NativeString& name,const string& id,
                   std::optional<uint64_t> length,const LocalProducer& body,SendProgress* progress,const Network& net,const string& target){
    auto filename=utf8(name);require(validTaildropName(filename));
    require(!peer.empty()&&peer.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==peer.npos);
    require(validPeerKey(net.identity)&&validPeerKey(target)&&validSession(net.session));
    auto escaped=urlFileSegment(filename),boundary="tailnova-"+randomReceiveName();
    string prefix="--"+boundary+"\r\nContent-Type: application/json\r\n\r\n"
        "[{\"ID\":\""+id+"\",\"PeerID\":\""+string(peer)+"\",\"Name\":\""+escaped+"\",\"DeclaredSize\":"+
        (length?std::to_string(*length):"-1")+"}]\n\r\n--"+boundary+
        "\r\nContent-Disposition: form-data; name=\"file\"; filename=\""+escaped+
        "\"\r\nContent-Type: application/octet-stream\r\n\r\n";
    string suffix="\r\n--"+boundary+"--\r\n";
    require(!length||*length<=INT64_MAX-prefix.size()-suffix.size());
    string path="/localapi/v0/file-put/"+string(peer);
    string head="POST "+path+(length?" HTTP/1.0\r\n":" HTTP/1.1\r\n")+
        "Host: local-tailscaled.sock\r\nConnection: close\r\nContent-Type: multipart/form-data; boundary="+boundary+
        "\r\nX-TailNova-Account: "+net.identity+"\r\nX-TailNova-Session: "+net.session+"\r\nX-TailNova-Target: "+target+"\r\n"+
        (length?"Content-Length: "+std::to_string(*length+prefix.size()+suffix.size())+"\r\n":"Transfer-Encoding: chunked\r\n")+"\r\n";
    localExchange(head,nowMs()+transferTimeoutMs,progress?progress->cancelEvent():noLocalCancel,200,
        [&](const LocalSink& write){
            uint64_t count=0;
            // Fit a complete HTTP chunk in one native pipe/socket write. ZIP
            // headers, descriptors and small entries share the same buffer.
            constexpr size_t header=6, block=65536;
            string chunk;
            if(!length){chunk.reserve(block);chunk.resize(header);}
            auto flush=[&]{
                if(chunk.size()==header)return;
                size_t size=chunk.size()-header;
                for(size_t i=4;i>0;--i){
                    chunk[i-1]="0123456789abcdef"[size&15];size>>=4;
                }
                chunk[4]='\r';chunk[5]='\n';chunk+="\r\n";
                write(chunk);chunk.resize(header);
            };
            auto part=[&](string_view data){
                if(progress)progress->checkCancelled();
                if(data.empty())return;
                if(length){write(data);return;}
                while(!data.empty()){
                    auto n=std::min(block-2-chunk.size(),data.size());
                    chunk.append(data.data(),n);data.remove_prefix(n);
                    if(chunk.size()==block-2)flush();
                }
            };
            part(prefix);
            body([&](string_view data){
                require(data.size()<=UINT64_MAX-count&&(!length||data.size()<=*length-count));
                count+=data.size();part(data);
            });
            if(length)require(count==*length);
            part(suffix);
            if(!length){flush();write("0\r\n\r\n");}
        },{});
}
void readSource(InputFile& source,uint64_t length,const LocalSink& write,const std::function<void()>& check){
    unsigned char data[65536];
    while(length){check();auto n=readEntry(source,data,size_t(std::min<uint64_t>(length,sizeof data)));
        require(n&&n<=length);write({reinterpret_cast<const char*>(data),n});length-=n;}
}
string encode(string_view bytes){
    string out;constexpr char h[]="0123456789abcdef";out.reserve(bytes.size()*2);
    for(unsigned char c:bytes){out+=h[c>>4];out+=h[c&15];}return out;
}
string decode(string_view bytes){
    require(bytes.size()%2==0&&validHexID(bytes,bytes.size()));string out;out.reserve(bytes.size()/2);
    auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};
    for(size_t i=0;i<bytes.size();i+=2)out+=char(digit(bytes[i])*16+digit(bytes[i+1]));
    require(validUtf8(out)&&out.find('\0')==out.npos);return out;
}
string serialize(const Receipt& r){
    require(validInboxID(r.id)&&!r.directory.empty()&&!r.temp.empty()&&(!r.committed||!r.target.empty()));
    return r.id+"\n"+(r.committed?"1":"0")+"\n"+encode(utf8(r.directory))+"\n"+encode(utf8(r.temp))+"\n"+encode(utf8(r.target))+"\n"+
        std::to_string(r.stamp.volume)+"\n"+std::to_string(r.stamp.id)+"\n"+std::to_string(r.stamp.size)+"\n"+
        std::to_string(r.stamp.modified)+"\n"+std::to_string(r.stamp.changed)+"\n"+
        std::to_string(r.directoryStamp.volume)+"\n"+std::to_string(r.directoryStamp.id)+"\n"+
        std::to_string(r.stamp.idHigh)+"\n"+std::to_string(r.directoryStamp.idHigh)+"\n";
}
Receipt parseReceipt(string_view data){
    require(data.size()<=1024*1024);
    auto line=[&]{auto n=data.find('\n');require(n!=data.npos);auto l=data.substr(0,n);data.remove_prefix(n+1);return l;};
    Receipt r;r.id=string(line());require(validInboxID(r.id));
    auto state=line();require(state=="0"||state=="1");r.committed=state=="1";
    r.directory=nativeString(decode(line()));r.temp=nativeString(decode(line()));r.target=nativeString(decode(line()));
    r.stamp={httpNumber(line()),httpNumber(line()),httpNumber(line()),httpNumber(line()),httpNumber(line()),false};
    r.directoryStamp={httpNumber(line()),httpNumber(line()),0,0,0,true};
    r.stamp.idHigh=httpNumber(line());r.directoryStamp.idHigh=httpNumber(line());
    require(data.empty()&&!r.directory.empty()&&!r.temp.empty()&&(!r.committed||!r.target.empty())&&
        utf8(r.temp).starts_with(".tailnova-")&&validTaildropName(utf8(r.temp))&&(r.target.empty()||validTaildropName(utf8(r.target))));
    return r;
}

}
string randomReceiveName(){
    unsigned char bytes[16];randomBytes(bytes);string out;
    constexpr char hex[]="0123456789abcdef";
    for(unsigned char b:bytes){out+=hex[b>>4];out+=hex[b&15];}return out;
}
// Match Android and the core: graphic characters, including interior spaces.
// UTF-8 validity and the 255-byte component limit are checked by the caller.
static bool graphicName(string_view name){
#ifdef _WIN32
    // Windows ships ICU on current systems. Resolve it only for non-ASCII names.
    using Printable=int8_t(__cdecl*)(int32_t);
    static const auto printable=[]()->Printable{
        auto icu=LoadLibraryExW(L"icu.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        return icu?std::bit_cast<Printable>(GetProcAddress(icu,"u_isprint")):nullptr;
    }();
    wchar_t text[255];
    int size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,name.data(),int(name.size()),text,255);
    if(!size)return false;
    for(int i=0;i<size;++i){
        uint32_t c=text[i];
        if(c>=0xd800&&c<=0xdbff)c=0x10000+((c-0xd800)<<10)+(text[++i]-0xdc00);
        if(c==0x2028||c==0x2029)return false;
        if(printable){if(!printable(c))return false;}
        else if(c<32||(c>=127&&c<160)||(c>=0xe000&&c<=0xf8ff)||c>=0xf0000||
                (c>=0x200b&&c<=0x200f)||(c>=0x202a&&c<=0x202e)||(c>=0x2060&&c<=0x206f)||c==0xfeff)return false;
    }
#else
    for(auto p=name.data();p<name.data()+name.size();p=g_utf8_next_char(p)){
        auto c=g_utf8_get_char(p);
        if(!g_unichar_isprint(c)||c==0x2028||c==0x2029||g_unichar_type(c)==G_UNICODE_PRIVATE_USE)return false;
    }
#endif
    return true;
}
bool validTaildropName(string_view name){
    if(name.empty()||name.size()>255||!validUtf8(name)||name=="."||name==".."||
       name.find_first_of("/\\:*\"<>|\0",0,9)!=name.npos)return false;
    for(unsigned char c:name)if(c<32||c==127)return false;
    if(std::any_of(name.begin(),name.end(),[](unsigned char c){return c>=128;})&&!graphicName(name))return false;
    // No DOS devices, streams or normalized aliases (trailing dot/space).
    if(name.find('?')!=name.npos||name.back()=='.')return false;
    constexpr string_view spaces[]={" ","\xc2\xa0","\xe1\x9a\x80","\xe2\x80\x80","\xe2\x80\x81","\xe2\x80\x82","\xe2\x80\x83","\xe2\x80\x84","\xe2\x80\x85","\xe2\x80\x86","\xe2\x80\x87","\xe2\x80\x88","\xe2\x80\x89","\xe2\x80\x8a","\xe2\x80\xaf","\xe2\x81\x9f","\xe3\x80\x80"};
    for(auto space:spaces)if(name.starts_with(space)||name.ends_with(space))return false;
    auto lower=lowerHttp(name);
    if(lower.ends_with(".partial")||lower.ends_with(".deleted"))return false;
    auto stem=lowerHttp(name.substr(0,name.find('.')));
    while(!stem.empty()&&stem.back()==' ')stem.pop_back();
    if(stem=="con"||stem=="prn"||stem=="aux"||stem=="nul"||stem=="conin$"||stem=="conout$")return false;
    if(stem.starts_with("com")||stem.starts_with("lpt")){
        auto suffix=string_view(stem).substr(3);
        if((suffix.size()==1&&suffix[0]>='0'&&suffix[0]<='9')||suffix=="\xc2\xb9"||suffix=="\xc2\xb2"||suffix=="\xc2\xb3")return false;
    }
    return true;
}
NativeString numberedReceiveName(const NativeString& name,unsigned n){
    if(!n)return name;
    size_t pos=name.rfind(TN_TEXT('.'));if(pos==0)pos=name.npos;
    if(pos!=name.npos){
        auto suffix=name.substr(pos);
        if(suffix==TN_TEXT(".gz")||suffix==TN_TEXT(".bz2")||suffix==TN_TEXT(".xz")||suffix==TN_TEXT(".zst")){
            if(pos>=4&&name.substr(pos-4,4)==TN_TEXT(".tar"))pos=pos==4?name.npos:pos-4;
        }
    }
    auto stem=utf8(name.substr(0,pos));
    auto suffix=" ("+std::to_string(n)+")"+(pos==name.npos?string{}:utf8(name.substr(pos)));
    if(suffix.size()+4>255){stem=utf8(name);suffix=" ("+std::to_string(n)+")";}
    if(stem.size()>255-suffix.size()){
        stem.resize(255-suffix.size());
        while(!stem.empty()&&!validUtf8(stem))stem.pop_back();
    }
    if(stem.empty()||!validTaildropName(stem+suffix))throw ReceiveNameError{};
    return nativeString(stem+suffix);
}
PreparedFile prepareFile(const NativeString& raw,bool multi,const std::function<void()>& check){
    constexpr uint64_t spoolLimit=64ULL*1024*1024*1024;
    check();auto [path,dir]=inspectPath(raw);
    PreparedFile file;file.path=std::move(path);file.directory=dir;
    file.name=fileLeaf(file.path);if(dir)file.name+=TN_TEXT(".zip");
    require(validTaildropName(utf8(file.name)));
    if(multi)file.spool=createSpool();
    if(!dir){
        auto source=openAnchored(file.path,false);file.stamp=fileStamp(source);file.length=file.stamp.size;
        if(multi){
            require(file.length<=spoolLimit);
            readSource(source,file.length,[&](string_view b){spoolWrite(file.spool,b);},check);
            require(fileStamp(source)==file.stamp,tr(TN_TEXT("文件在准备期间变化。"),TN_TEXT("File changed while preparing.")));
        }
    }else{
        Folder folder(file.path);file.stamp=folder.rootStamp;
        if(multi)folder.writeTo([&](string_view b){check();require(b.size()<=spoolLimit-file.length,
            tr(TN_TEXT("发送暂存超过 64 GiB。"),TN_TEXT("Send staging exceeds 64 GiB.")));
            spoolWrite(file.spool,b);file.length+=b.size();},nullptr,check);
    }
    return file;
}
bool sendFileBatch(const Payload& item,const Network& net,const vector<Recipient>& recipients){
    require(item.validPaths()&&net.protocol==tailnovaProtocol&&validPeerKey(net.identity)&&validSession(net.session)&&unlocked());
    struct Target {const Recipient* recipient;string stable;size_t confirmed=0;};
    vector<Target> targets;
    const auto unavailable=tr(TN_TEXT("该接收设备已离线或不可用。请检查连接。"),TN_TEXT("This recipient is offline or unavailable. Check the connection."));
    auto failureMessage=tr(TN_TEXT("未完成发送，请核对对方已收到的项目。"),TN_TEXT("Send not completed. Check what the recipient received."));
    bool failed=false;std::exception_ptr firstError;
    for(const auto& r:recipients){
        if(r.progress&&!r.progress->preparing()){r.progress->fail({});continue;}
        auto peer=net.findFile(r.key);
        if(!peer){
            if(r.progress){if(auto* display=net.offlineDisplayPeer(r.key))r.progress->target(display->name);r.progress->fail(unavailable);}
            failed=true;continue;
        }
        if(r.progress)r.progress->target(peer->name);
        targets.push_back({&r,peer->key.substr(peer->key.find(':')+1)});
    }
    auto active=[](const Target& t){return !t.recipient->progress||!t.recipient->progress->cancelRequested();};
    auto scope=[&]{require(unlocked());auto current=identityStatus();require(current.identity==net.identity&&current.session==net.session);};
    auto check=[&]{require(!stopped()&&!locked.load()&&std::any_of(targets.begin(),targets.end(),active));};
    std::unique_ptr<OutgoingWatch> watcher;
    const size_t total=item.paths.size()+!item.png.empty();
    for(size_t index=0;index<total&&std::any_of(targets.begin(),targets.end(),active);++index){
        try{
            check();scope();
            PreparedFile file;
            if(index<item.paths.size())file=prepareFile(item.paths[index],std::count_if(targets.begin(),targets.end(),active)>1,check);
            else{
                require(validPng(item.png),unreadableImage());
                file.name=imageName();file.png=&item.png;file.length=item.png.size();
            }
            for(auto& t:targets){
                if(!active(t))continue;
                auto progress=t.recipient->progress;
                auto targetCheck=[&]{check();if(progress)progress->checkCancelled();};
                try{
                    targetCheck();std::optional<uint64_t> length;
                    InputFile source;
                    if(file.png||file.spool||!file.directory)length=file.length;
                    if(!file.spool&&!file.directory&&!file.png){source=openAnchored(file.path,false);require(fileStamp(source)==file.stamp);}
                    auto id=randomReceiveName();
                    if(progress){
                        try{if(watcher)watcher->retarget(t.stable,progress);else watcher=std::make_unique<OutgoingWatch>(t.stable,progress);}catch(...){}
                        if(watcher)watcher->start(index+1,{{file.name,length,id}});
                        else progress->file(index+1,file.name,length);
                    }
                    sendLocalFile(t.stable,file.name,id,length,[&](const LocalSink& write){
                        if(file.png)write(*file.png);
                        else if(file.spool){seekInput(file.spool,0);readSource(file.spool,file.length,write,targetCheck);}
                        else if(file.directory){Folder folder(file.path);require(folder.rootStamp==file.stamp);folder.writeTo(write,progress.get(),targetCheck);}
                        else {readSource(source,file.length,write,targetCheck);require(fileStamp(source)==file.stamp);}
                    },progress.get(),net,t.recipient->key);
                    scope();++t.confirmed;
                    if(progress){if(watcher)watcher->finish(t.confirmed);else progress->confirmed(t.confirmed);}
                }catch(...){if(active(t)&&!firstError)firstError=std::current_exception();}
            }
        }catch(...){if(!firstError&&std::any_of(targets.begin(),targets.end(),active))firstError=std::current_exception();}
    }
    bool sent=false;
    for(auto& t:targets){
        auto progress=t.recipient->progress;
        if(!active(t)){if(progress)progress->fail({});continue;}
        if(t.confirmed==total&&total){if(progress)progress->complete();sent=true;continue;}
        if(progress)progress->fail(failureMessage);
        failed=true;
    }
    if(failed&&firstError)std::rethrow_exception(firstError);
    if(failed&&(!targets.empty()||std::any_of(recipients.begin(),recipients.end(),[](const Recipient& r){return bool(r.progress);})))
        throw Error{failureMessage};
    return sent;
}
bool collectInbox(const NativeString& directory,WatchCancel cancel,InboxRun& run){
    cancellation(cancel);
    auto snapshot=identityStatus();
    if(!inboxReady(snapshot)||snapshot.protocol!=tailnovaProtocol||!validSession(snapshot.session))throw InboxIdle{};
    const auto& identity=snapshot.identity;const auto& session=snapshot.session;
    if(run.session!=session)run={session};
    auto scope=[&]{cancellation(cancel);auto current=identityStatus();require(current.identity==identity&&current.session==session);};
    auto request=[&](string_view method,string_view path){
        auto req=localHttpRequest(method,path);
        req.insert(req.size()-2,"X-TailNova-Account: "+identity+"\r\nX-TailNova-Session: "+session+"\r\n");return req;
    };
    auto path=[](const string& id){return "/localapi/v0/tailnova-inbox/"+id;};
    auto acknowledge=[&](const Receipt& receipt){
        cancellation(cancel);
        try{localExchange(request("DELETE",path(receipt.id)),nowMs()+5000,cancel,204,{},{});}
        catch(const LocalStatusError& e){if(e.status!=404)throw;}
        saveReceipt(identity,receipt.id,{});
    };
    auto list=[&](const string& after,unsigned wait){
        string json,endpoint="/localapi/v0/tailnova-inbox?limit=1024&waitsec="+std::to_string(wait);
        if(!after.empty())endpoint+="&after="+after;
        localExchange(request("GET",endpoint),nowMs()+wait*1000ULL+10000,cancel,200,{},[&](string_view p){json.append(p);});
        return parseInboxPage(json);
    };
    bool ok=true;
    std::unordered_set<string> blocked;
    auto failure=[&](const string& id){scope();ok=false;blocked.insert(id);};
    for(const auto& [id,data]:pendingReceipts(identity)){
        try{
            auto receipt=parseReceipt(data);require(receipt.id==id);
            switch(recoverReceipt(receipt)){
            case Recovery::Published: acknowledge(receipt);break;
            case Recovery::Retry: saveReceipt(identity,id,{});break;
            case Recovery::Uncertain: failure(id);break;
            }
        }catch(const Error&){failure(id);}
    }
    // Local repairs do not change the inbox revision. The worker already backed off.
    auto page=list({},ok&&!run.retry?collectorWaitSeconds:0);
    for(;;){
        if(page.incomplete)ok=false;
        for(const auto& file:page.items){
            cancellation(cancel);
            if(blocked.contains(file.id))continue;
            if(!validTaildropName(file.name)){ok=false;continue;}
            Receipt receipt;receipt.id=file.id;
            try{
                receiveFileTransaction(directory,nativeString(file.name),[&](const LocalSink& write){
                    localExchange(request("GET",path(file.id)),nowMs()+transferTimeoutMs,cancel,200,{},write,file.size);
                    scope();
                },receipt,[&](const Receipt& prepared){receipt=prepared;saveReceipt(identity,file.id,serialize(prepared));});
                require(receipt.committed);acknowledge(receipt);
            }catch(const ReceiveNameError&){failure(file.id);}
            catch(const Error&){failure(file.id);}
        }
        if(page.next.empty())break;
        auto after=std::move(page.next);
        page=list(after,0);
        require(page.items.empty()||page.items.front().id>after);
    }
    run.retry=!ok;
    return ok;
}
} // namespace tn
