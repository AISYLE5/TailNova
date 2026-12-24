// SPDX-License-Identifier: BSD-3-Clause
#include "files.hpp"
#include "clipboard.hpp"
#include "protocol.hpp"
#include <algorithm>
#include <limits>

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
struct SendItem {
    NativeString path,name;
    std::unique_ptr<Folder> folder;
    const string* png=nullptr;
};
void sendLocalFile(bool official,string_view peer,const NativeString& name,
                   std::optional<uint64_t> length,const LocalProducer& body,SendProgress* progress){
    auto filename=utf8(name);require(validTaildropName(filename));
    require(!peer.empty()&&peer.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==peer.npos);
    auto path="/localapi/v0/file-put/"+string(peer)+"/"+urlFileSegment(filename);
    // Unknown ZIP size is streamed as a legitimate HTTP/1.1 chunked body. The
    // daemon handles its usual partial-file hashes/resumption, not this client.
    string head="PUT "+path+(length?" HTTP/1.0\r\n":" HTTP/1.1\r\n")+
        "Host: local-tailscaled.sock\r\nConnection: close\r\nContent-Type: application/octet-stream\r\n"+
        (length?"Content-Length: "+std::to_string(*length)+"\r\n":"Transfer-Encoding: chunked\r\n")+"\r\n";
    localExchange(official,head,nowMs()+transferTimeoutMs,progress?progress->cancelEvent():noLocalCancel,200,
        [&](const LocalSink& write){
            uint64_t count=0;
            body([&](string_view part){
                if(progress)progress->checkCancelled();
                if(part.empty())return;
                require(part.size()<=UINT64_MAX-count&&(!length||part.size()<=*length-count));
                count+=part.size();
                if(length)write(part);
                else{
                    char hex[24];auto n=std::to_chars(hex,hex+sizeof hex,part.size(),16);
                    require(n.ec==std::errc{});write({hex,size_t(n.ptr-hex)});write("\r\n");write(part);write("\r\n");
                }
            });
            if(length)require(count==*length);
            else write("0\r\n\r\n");
        },{});
}
}
string randomReceiveName(){
    unsigned char bytes[16];randomBytes(bytes);string out;
    constexpr char hex[]="0123456789abcdef";
    for(unsigned char b:bytes){out+=hex[b>>4];out+=hex[b&15];}return out;
}
bool validTaildropName(string_view name){
    if(name.empty()||name.size()>255||!validUtf8(name)||name=="."||name==".."||
       name.find_first_of("/\\:*\"<>|\0",0,9)!=name.npos)return false;
    for(unsigned char c:name)if(c<32||c==127)return false;
#ifdef _WIN32
    // No DOS devices, streams or normalized aliases (trailing dot/space).
    if(name.find('?')!=name.npos||name.back()=='.'||name.back()==' ')return false;
    auto stem=lowerHttp(name.substr(0,name.find('.')));
    while(!stem.empty()&&stem.back()==' ')stem.pop_back();
    if(stem=="con"||stem=="prn"||stem=="aux"||stem=="nul"||stem=="conin$"||stem=="conout$")return false;
    if(stem.starts_with("com")||stem.starts_with("lpt")){
        auto suffix=string_view(stem).substr(3);
        if((suffix.size()==1&&suffix[0]>='0'&&suffix[0]<='9')||suffix=="\xc2\xb9"||suffix=="\xc2\xb2"||suffix=="\xc2\xb3")return false;
    }
#endif
    return true;
}
NativeString numberedReceiveName(const NativeString& name,unsigned n){
    if(!n)return name;
    size_t pos=name.rfind(TN_TEXT('.'));if(pos==0)pos=name.npos;
    if(pos!=name.npos){
        auto suffix=name.substr(pos);
        if(suffix==TN_TEXT(".gz")||suffix==TN_TEXT(".bz2")||suffix==TN_TEXT(".xz")||suffix==TN_TEXT(".zst")){
            if(pos>=4&&name.substr(pos-4,4)==TN_TEXT(".tar"))pos-=4;
        }
    }
    return name.substr(0,pos)+TN_TEXT(" (")+nativeString(std::to_string(n))+TN_TEXT(")")+
           (pos==name.npos?NativeString{}:name.substr(pos));
}
bool sendFiles(const Payload& item,const string& key,std::shared_ptr<SendProgress> progress){
    vector<SendItem> files;
    for(const auto& raw:item.paths){
        if(progress)progress->checkCancelled();
        auto [path,directory]=inspectPath(raw);
        SendItem send;
        if(directory){send.folder=std::make_unique<Folder>(path);send.name=send.folder->name;}
        else{send.name=fileLeaf(path);send.path=std::move(path);}
        require(validTaildropName(utf8(send.name)));
        files.push_back(std::move(send));
    }
    if(!item.png.empty()){require(validPng(item.png),unreadableImage());files.push_back({{},imageName(),{},&item.png});}
    require(!files.empty());

    std::unique_ptr<OutgoingWatch> watcher;
    string identity;bool official=false;size_t confirmed=0;
    for(auto& file:files){
        if(progress)progress->checkCancelled();
        auto net=status();auto peer=net.find(key);
        if(!peer&&!confirmed)return false;
        require(peer);checkedAdapter(net,*peer);
        auto colon=peer->key.find(':');require(colon!=string::npos);
        auto stable=peer->key.substr(colon+1);
        if(!confirmed){
            identity=net.identity;official=net.official;
            if(progress){
                progress->target(peer->name);
                try{watcher=std::make_unique<OutgoingWatch>(official,stable,progress);}catch(...){}
            }
        }else require(net.identity==identity&&net.official==official,
            tr(TN_TEXT("发送期间连接内核或账号发生变化，请核对已收到的项目。"),TN_TEXT("Backend or account changed during sending. Check received items.")));
        std::optional<uint64_t> length;
        InputFile source;
        if(file.png)length=file.png->size();
        else if(!file.folder){uint64_t size=0;source=openSendFile(file.path,size);length=size;}
        if(watcher)watcher->start(confirmed+1,{{file.name,length}});
        else if(progress)progress->file(confirmed+1,file.name,length);
        try{
            sendLocalFile(official,stable,file.name,length,[&](const LocalSink& write){
                if(file.folder)file.folder->writeTo(write,progress.get());
                else if(file.png)write(*file.png);
                else{
                    unsigned char data[65536];uint64_t left=*length;
                    while(left){
                        if(progress)progress->checkCancelled();
                        auto n=readEntry(source,data,size_t(std::min<uint64_t>(left,sizeof data)));
                        require(n&&n<=left);write({reinterpret_cast<const char*>(data),n});left-=n;
                    }
                    // A growing file is not the original snapshot.
                    require(readEntry(source,data,1)==0);
                }
            },progress.get());
            // Never claim an uncertain request as success after profile changes.
            auto current=status();require(current.identity==identity&&current.official==official);
            ++confirmed;
            if(watcher)watcher->finish(confirmed);else if(progress)progress->confirmed(confirmed);
        }catch(const Error& e){
            if(stopped()||(progress&&progress->cancelRequested())||e.hasMessage())throw;
            throw Error{tr(TN_TEXT("Taildrop 未完成传输。请先核对对方已收到的项目，再重试。"),
                           TN_TEXT("Taildrop did not finish. Check what the recipient received before retrying."))};
        }
    }
    return true;
}
bool collectInbox(const NativeString& directory,bool official,WatchCancel cancel,
                  const std::function<bool()>& mayCollect){
    cancellation(cancel);
    auto snapshot=status();
    require(snapshot.official==official&&snapshot.hasAccount&&validPeerKey(snapshot.identity));
    auto identity=snapshot.identity;
    auto validate=[&]{
        cancellation(cancel);
        auto current=status();require(current.official==official&&current.hasAccount&&current.identity==identity);
    };
    string json;
    auto endpoint="/localapi/v0/files/?waitsec="+std::to_string(collectorWaitSeconds);
    localExchange(official,localHttpRequest("GET",endpoint),nowMs()+collectorWaitSeconds*1000ULL+10000,
        cancel,200,{},[&](string_view p){json.append(p);});
    auto waiting=parseWaitingFiles(json);
    if(waiting.empty())return true;
    bool ok=true;
    for(auto& file:waiting){
        validate();
        if(mayCollect&&!mayCollect())return false; // official tray owns this inbox
        if(!validTaildropName(file.name)){ok=false;continue;} // leave unsafe names on daemon
        auto path="/localapi/v0/files/"+urlFileSegment(file.name);
        // Receive into a private temporary file, validate before publish and
        // delete only after fsync + no-replace publish succeeded.
        auto before=[&]{validate();require(!mayCollect||mayCollect());};
        receiveFileAtomically(directory,nativeString(file.name),[&](const LocalSink& write){
            localExchange(official,localHttpRequest("GET",path),nowMs()+transferTimeoutMs,
                cancel,200,{},write,file.size);
        },before);
        validate();
        if(mayCollect&&!mayCollect())return false;
        localExchange(official,localHttpRequest("DELETE",path),nowMs()+5000,cancel,204,{},{});
    }
    return ok;
}
} // namespace tn
