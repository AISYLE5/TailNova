// SPDX-License-Identifier: BSD-3-Clause
// Test fixtures for actual LocalAPI request framing, including streamed ZIPs.
#pragma once
#include "fixture.hpp"
#include <atomic>
#include <cstring>
#include <filesystem>
#include <set>
namespace tn::localFixture {
inline Network network(bool peers,bool switched){
    Network net;
    net.pc=switched?"127.0.0.3":"127.0.0.1";
    net.identity=switched?"456:other":"123:pc";
    net.session="0123456789abcdef0123456789abcdef";net.protocol=tailnovaProtocol;
    net.backend="Running";net.online=net.textReady=net.hasAccount=true;
    if(peers&&!switched)net.peers={{"123:phone","127.0.0.2",TN_TEXT("phone"),true,true,true},
                                  {"123:desktop","127.0.0.4",TN_TEXT("desktop"),false,true,true}};
    return net;
}
inline bool sendFiles(const Payload& item,const string& key,std::shared_ptr<SendProgress> progress={},const string& pinned={}){
    auto net=status();require(pinned.empty()||net.identity==pinned);return sendFileBatch(item,net,{{key,std::move(progress)}});
}
struct Upload {string peer,name,data,account,target,id;};
inline Upload upload(string_view request,const LocalProducer& produce){
    constexpr string_view prefix="POST /localapi/v0/file-put/";
    require(request.starts_with(prefix)&&produce);
    auto end=request.find(' ',prefix.size());require(end!=request.npos);
    Upload file;file.peer=string(request.substr(prefix.size(),end-prefix.size()));
    auto header=[&](string_view field){auto at=request.find(field);require(at!=request.npos);at+=field.size();auto e=request.find("\r\n",at);require(e!=request.npos);return string(request.substr(at,e-at));};
    file.account=header("X-TailNova-Account: ");file.target=header("X-TailNova-Target: ");
    require(validPeerKey(file.account)&&validPeerKey(file.target)&&validSession(header("X-TailNova-Session: "))&&file.target.substr(file.target.find(':')+1)==file.peer);
    auto boundary=header("Content-Type: multipart/form-data; boundary=");
    size_t writes=0;
    string wire;produce([&](string_view p){++writes;wire+=p;});string mime;
    if(request.find("Transfer-Encoding: chunked\r\n")!=request.npos){
        printf("ZIP upload: %zu bytes in %zu writes\n",wire.size(),writes);
        require(writes<=2+wire.size()/65536);
        string_view in(wire);
        for(;;){
            auto e=in.find("\r\n");require(e!=in.npos);
            auto n=httpNumber(in.substr(0,e),16);in.remove_prefix(e+2);
            require(n<=in.size()&&in.size()-n>=2&&in.substr(size_t(n),2)=="\r\n");
            mime+=in.substr(0,size_t(n));in.remove_prefix(size_t(n)+2);
            if(!n){require(in.empty());break;}
        }
    }else{require(httpNumber(header("Content-Length: "))==wire.size());mime=std::move(wire);}
    auto field=[&](string_view start){auto at=mime.find(start);require(at!=mime.npos);at+=start.size();auto end=mime.find('"',at);require(end!=mime.npos);return mime.substr(at,end-at);};
    file.id=field("\"ID\":\"");require(validSession(file.id));
    auto encoded=field("\"Name\":\"");require(field("filename=\"")==encoded);
    string_view name(encoded);
    while(!name.empty()){if(name.front()=='%'){require(name.size()>=3);file.name+=char(httpNumber(name.substr(1,2),16));name.remove_prefix(3);}else{file.name+=name.front();name.remove_prefix(1);}}
    auto marker=mime.find("Content-Type: application/octet-stream\r\n\r\n");require(marker!=mime.npos);
    marker+=string_view("Content-Type: application/octet-stream\r\n\r\n").size();
    auto suffix="\r\n--"+boundary+"--\r\n";require(mime.ends_with(suffix)&&marker<=mime.size()-suffix.size());
    file.data=mime.substr(marker,mime.size()-suffix.size()-marker);
    return file;
}
// Shared fragmented wire decoder: exercises production HTTP framing with an
// independent in-memory transport, including premature EOF.
inline void response(string_view wire,unsigned expected,const LocalSink& sink,
                     std::optional<uint64_t> length={},size_t fragment=3){
    size_t pos=0;
    readLocalResponse([&](char* data,size_t capacity){
        auto n=std::min({capacity,fragment,wire.size()-pos});
        std::memcpy(data,wire.data()+pos,n);pos+=n;return n;
    },expected,sink,length);
}
inline string rejectCommit;
struct Inbox {
    std::atomic_bool deleted=false,switched=false;
    bool shortBody=false,batch=false,lost=false,failAck=false,switchDuringRead=false;
    bool checkedFailure=false;
    unsigned reads=0,acks=0;
    std::set<string> gone;
    static string token(char c){return string(64,c);}
    static string entry(string_view name,char id,int size){return "{\"Name\":\""+string(name)+"\",\"Size\":"+std::to_string(size)+",\"ID\":\""+token(id)+"\"}";}
    void exercise(const NativeString& dir,bool collectFinal=true){
        const std::filesystem::path root(dir);
        size_t bytes=32*1024*1024;vector<Entry> entries;
        bool rejected=false;try{appendEntry(entries,bytes,"","x",false);}catch(const Error&){rejected=true;}
        require(rejected&&entries.empty());entries.resize(100000);bytes=0;
        rejected=false;try{appendEntry(entries,bytes,"","x",false);}catch(const Error&){rejected=true;}
        require(rejected&&entries.size()==100000);
        InboxRun run;
        shortBody=true;require(!collectInbox(dir,noLocalCancel,run)&&!deleted&&acks==0&&!std::filesystem::exists(root/"collected (1).txt"));
        shortBody=false;reads=0;
        switchDuringRead=true;bool switchedRejected=false;
        try{collectInbox(dir,noLocalCancel,run);}catch(const Error&){switchedRejected=true;}
        require(switchedRejected&&switched&&!std::filesystem::exists(root/"switch-file")&&acks==0);
        switched=false;switchDuringRead=false;reads=0;
        batch=true;failAck=true;rejectCommit=token('b');
        bool failed=false;
        require(!collectInbox(dir,noLocalCancel,run)&&reads==2&&acks==1&&std::filesystem::exists(root/"B")&&std::filesystem::exists(root/"C"));
        failAck=false;rejectCommit.clear();
        // B was renamed after publication but before its commit record. Only C can be ACKed.
        std::filesystem::rename(root/"B",root/"moved");
        require(!collectInbox(dir,noLocalCancel,run)&&reads==2&&acks==2);
        require(!std::filesystem::exists(root/"B")&&gone.contains(token('c'))&&!gone.contains(token('b')));
        require(pendingReceipts("123:pc").size()==1);
        std::filesystem::rename(root/"moved",root/"B");
        require(collectInbox(dir,noLocalCancel,run)&&reads==2&&acks==3&&pendingReceipts("123:pc").empty());
        require(!std::filesystem::exists(root/"B (1)"));
        batch=false;lost=true;
        for(int i=0;i<7;++i)require(!collectInbox((root/"B").native(),noLocalCancel,run)&&reads==2&&acks==3);
        require(!collectInbox(dir,noLocalCancel,run)&&reads==3&&acks==4);
        lost=false;batch=true;
        // The old ID has disappeared; a new same-name item must not be deleted.
        require(collectInbox(dir,noLocalCancel,run)&&reads==4&&acks==6);
        batch=false;
        gone.clear();
        if(collectFinal)require(collectInbox(dir,noLocalCancel,run)&&deleted);
        // Crash at each publication boundary, using the actual native writer.
        Receipt first,staged;first.id=token('7');failed=false;
        try{receiveFileTransaction(dir,TN_TEXT("prepare-cut"),[](const LocalSink& sink){sink("x");},first,[&](const Receipt& r){if(!r.target.empty())throw Error{};staged=r;});}
        catch(const Error&){failed=true;}
        require(failed&&!std::filesystem::exists(root/"prepare-cut")&&recoverReceipt(staged)==Recovery::Retry);
        first.id=token('8');failed=false;
        try{receiveFileTransaction(dir,TN_TEXT("commit-cut"),[](const LocalSink& sink){sink("x");},first,[&](const Receipt& r){if(r.committed)throw Error{};staged=r;});}
        catch(const Error&){failed=true;}
        require(failed&&std::filesystem::exists(root/"commit-cut")&&recoverReceipt(staged)==Recovery::Published);
        // Existing suffixes need no journal write. A competing creation after
        // PREPARED must still be protected by the atomic no-replace operation.
        for(unsigned i=0;i<10;++i)
            test::writeFixtureFile(test::path(dir,numberedReceiveName(TN_TEXT("duplicate.txt"),i)),"existing");
        unsigned prepared=0;
        first.id=token('9');
        receiveFileTransaction(dir,TN_TEXT("duplicate.txt"),[](const LocalSink& sink){sink("new");},first,[&](const Receipt& r){
            if(r.target.empty()||r.committed)return;
            ++prepared;
            if(r.target==TN_TEXT("duplicate (10).txt"))test::writeFixtureFile(test::path(dir,r.target),"late");
        });
        require(prepared==3&&test::readFixtureFile((root/"duplicate (10).txt").native())=="late"&&
                test::readFixtureFile((root/"duplicate (11).txt").native())=="new");
        puts("ok: immutable inbox tokens, lost/failed ACK, account switch, short body, destination and PREPARED/COMMITTED recovery");
        require(!inboxReady(Network{}));
    }
    bool serve(string_view req,unsigned expected,const LocalSink& consume,
               std::optional<uint64_t> length,const std::function<void()>& wait={}){
        if(req.find("/localapi/v0/tailnova-inbox")==req.npos)return false;
        require(req.find("X-TailNova-Account: 123:pc\r\n")!=req.npos&&req.find("X-TailNova-Session: ")!=req.npos);
        if(req.starts_with("GET /localapi/v0/tailnova-inbox?")){
            require(expected==200);
            auto page=[&](string items){consume("{\"Revision\":1,\"Items\":"+items+",\"Next\":\"\",\"Incomplete\":false}");};
            if(batch){string out="[";auto add=[&](char id,string_view name){if(gone.contains(token(id)))return;if(out.size()>1)out+=",";out+=entry(name,id,1);};
                add('b',"B");add('c',"C");if(gone.contains(token('d')))add('e',"uncertain");page(out+"]");return true;}
            if(lost){require(req.find("waitsec=0 ")!=req.npos||!checkedFailure);checkedFailure=true;page("["+entry("uncertain",'d',1)+"]");return true;}
            if(switchDuringRead){page("["+entry("switch-file",'f',1)+"]");return true;}
            if(!deleted){page("["+entry("collected.txt",'a',9)+"]");return true;}
            if(wait){wait();throw Error{};}page("[]");return true;
        }
        auto slash=req.find("/tailnova-inbox/");require(slash!=req.npos);
        auto id=string(req.substr(slash+16,64));require(id.size()==64);
        if(req.starts_with("GET ")){
            ++reads;require(expected==200&&!gone.contains(id));
            if(id==token('a')){
                require(length==9&&!deleted);string wire="HTTP/1.0 200 OK\r\nContent-Length: 9\r\n\r\n";wire+=shortBody?"col":"collected";
                response(wire,expected,consume,length);
            }else{require(length==1);consume("x");if(switchDuringRead)switched=true;}return true;
        }
        require(req.starts_with("DELETE ")&&expected==204);++acks;
        if(gone.contains(id))throw LocalStatusError(404);
        if(failAck)throw Error{};
        gone.insert(id);if(id==token('a'))deleted=true;
        if(lost)throw Error{};return true;
    }
};
}
