// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include "progress.hpp"
#include <charconv>
#include <functional>
#include <limits>

namespace tn {
struct ExchangeDeadline {
    Deadline limit;
    bool transfer;
    Deadline next(Deadline now,bool connecting=false) const {
        return transfer?std::min(limit,now+(connecting?10000:300000)):limit;
    }
};
struct LocalStatusError:Error{unsigned status;explicit LocalStatusError(unsigned code):Error{code==403?tr(TN_TEXT("Tailscale 文件访问权限不足。"),TN_TEXT("Tailscale file access denied.")):code==409?tr(TN_TEXT("账号或会话已改变。"),TN_TEXT("Account or session changed.")):tr(TN_TEXT("内核请求失败。"),TN_TEXT("Core request failed."))},status(code){}};
using LocalSink = std::function<void(string_view)>;
using LocalProducer = std::function<void(const LocalSink&)>;
#ifdef _WIN32
inline constexpr WatchCancel noLocalCancel=nullptr;
#else
inline constexpr WatchCancel noLocalCancel=-1;
#endif
// Writes the request and streams the response on the selected protected endpoint.
// A caller receiving a file must provide the expected length; other bodies are bounded.
void localExchange(string_view request,Deadline until,WatchCancel cancel,
                   unsigned expected,const LocalProducer& produce,const LocalSink& consume,
                   std::optional<uint64_t> length={});
inline string localHttpRequest(string_view method,string_view path,string_view body={}){
    require(method=="GET"||method=="PUT"||method=="POST"||method=="DELETE");
    require(path.starts_with("/localapi/v0/")&&path.find_first_of(" \t\r\n\0",0,5)==path.npos);
    string result=string(method)+" "+string(path)+" HTTP/1.0\r\nHost: local-tailscaled.sock\r\nConnection: close\r\n";
    if(!body.empty())result+="Content-Type: application/json\r\nContent-Length: "+std::to_string(body.size())+"\r\n";
    return result+"\r\n"+string(body);
}
inline string urlFileSegment(string_view name){
    constexpr char hex[]="0123456789ABCDEF";
    string out;
    for(unsigned char ch:name){
        if((ch>='a'&&ch<='z')||(ch>='A'&&ch<='Z')||(ch>='0'&&ch<='9')||ch=='-'||ch=='_'||ch=='.'||ch=='~')out+=char(ch);
        else{out+='%';out+=hex[ch>>4];out+=hex[ch&15];}
    }
    return out;
}
inline string lowerHttp(string_view s){
    string out(s);for(char& ch:out)if(ch>='A'&&ch<='Z')ch+=32;return out;
}
inline uint64_t httpNumber(string_view s,int base=10){
    uint64_t n=0;
    auto r=std::from_chars(s.data(),s.data()+s.size(),n,base);
    require(!s.empty()&&r.ec==std::errc{}&&r.ptr==s.data()+s.size());return n;
}
// Bounded HTTP framing shared by the small JSON responses and large streamed
// files. HTTP/1.0 responses are close-delimited unless a length is supplied;
// HTTP/1.1 chunking is permitted only with exact syntax, never alongside length.
template<class Read>
void readLocalResponse(Read read,unsigned expected,const LocalSink& sink,
                       std::optional<uint64_t> expectedLength={}){
    // Consume body bytes directly from the current read. Only lines spanning
    // reads need to accumulate, never the file contents.
    string_view pending;char buf[65536];
    auto fill=[&](){
        size_t n=read(buf,sizeof buf);require(n<=sizeof buf);
        pending={buf,n};
        return n!=0;
    };
    auto line=[&](){
        string result;
        for(;;){
            if(pending.empty())require(fill());
            auto end=pending.find('\n');
            auto part=pending.substr(0,end);
            require(result.size()+part.size()<=headerLimit+1);
            result.append(part);
            if(end==pending.npos){pending={};continue;}
            pending.remove_prefix(end+1);
            require(result.ends_with('\r'));
            result.pop_back();return result;
        }
    };
    auto status=line();
    require(status.size()>=12&&(status.starts_with("HTTP/1.0 ")||status.starts_with("HTTP/1.1 ")));
    auto code=httpNumber(string_view(status).substr(9,3));
    require(status.size()>=12&&(status.size()==12||status[12]==' '));
    if(code!=expected)throw LocalStatusError(unsigned(code));
    std::optional<uint64_t> contentLength;bool chunked=false;
    size_t headerBytes=status.size()+2;
    for(;;){
        auto h=line();headerBytes+=h.size()+2;require(headerBytes<=headerLimit+4);
        if(h.empty())break;
        auto colon=h.find(':');require(colon>0&&colon<h.size());
        auto name=lowerHttp(string_view(h).substr(0,colon));
        require(name.find_first_of(" \t\r\n\0",0,5)==name.npos);
        string_view value(h);value.remove_prefix(colon+1);
        while(!value.empty()&&(value.front()==' '||value.front()=='\t'))value.remove_prefix(1);
        while(!value.empty()&&(value.back()==' '||value.back()=='\t'))value.remove_suffix(1);
        if(name=="content-length"){require(!contentLength);contentLength=httpNumber(value);}
        else if(name=="transfer-encoding"){require(!chunked&&lowerHttp(value)=="chunked");chunked=true;}
    }
    require(!(contentLength&&chunked));
    if(expectedLength)require(contentLength&&*contentLength==*expectedLength);
    uint64_t limit=expectedLength.value_or(bodyLimit),received=0;
    auto deliver=[&](string_view s){require(s.size()<=limit-received);received+=s.size();if(!s.empty()&&sink)sink(s);};
    auto exact=[&](uint64_t left){
        require(left<=limit-received);
        while(left){
            if(pending.empty())require(fill());
            auto n=size_t(std::min<uint64_t>(left,pending.size()));
            deliver(pending.substr(0,n));pending.remove_prefix(n);left-=n;
        }
    };
    if(expected==204){require(!chunked&&contentLength.value_or(0)==0&&pending.empty());return;}
    if(contentLength){exact(*contentLength);require(pending.empty());}
    else if(chunked){
        for(;;){
            auto size=line();auto n=httpNumber(size,16);
            if(!n){size_t trailer=0;for(;;){auto t=line();trailer+=t.size()+2;require(trailer<=headerLimit);if(t.empty())break;require(t.find(':')!=string::npos);}require(pending.empty());break;}
            exact(n);require(line().empty());
        }
    }else{
        do{deliver(pending);}while(fill());
    }
}
// An IPN subscription is an unbounded HTTP/1.0 stream of individual bounded
// JSON lines. Only complete notifications are handed to UI/status consumers.
template<class Read,class Consume> void readLocalNotifications(Read read,Consume consume){
    string pending;char data[16384];bool headers=false;
    while(auto n=read(data,sizeof data)){
        require(n<=sizeof data);
        size_t scan=pending.size();
        pending.append(data,n);
        if(!headers){
            auto end=pending.find("\r\n\r\n");
            if(end==string::npos){require(pending.size()<=headerLimit+3);continue;}
            require(end<=headerLimit&&(pending.starts_with("HTTP/1.0 200 OK\r\n")||pending.starts_with("HTTP/1.1 200 OK\r\n")));
            auto header=lowerHttp(string_view(pending).substr(0,end));
            require(header.find("\r\ntransfer-encoding:")==string::npos);
            pending.erase(0,end+4);headers=true;scan=0;
        }
        size_t start=0;
        for(;;){
            // The retained partial line was already scanned on the last read.
            auto end=pending.find('\n',scan);
            if(end==string::npos)break;
            require(end-start<=bodyLimit);
            if(end>start)consume(string_view(pending).substr(start,end-start));
            scan=start=end+1;
        }
        require(pending.size()-start<=bodyLimit);
        if(start)pending.erase(0,start);
    }
}
template<class Read> void readOutgoingWatch(Read read,const OutgoingConsumer& consume){
    readLocalNotifications(read,[&](string_view line){consume(parseOutgoingFiles(line));});
}
} // namespace tn
