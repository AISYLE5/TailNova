// SPDX-License-Identifier: BSD-3-Clause
// Test fixtures for actual LocalAPI request framing, including streamed ZIPs.
#pragma once
#include "../../../desktop/common/local_http.hpp"
#include <atomic>
#include <cstring>
namespace tn::localFixture {
struct Upload {string peer,name,data;};
inline Upload upload(string_view request,const LocalProducer& produce){
    constexpr string_view prefix="PUT /localapi/v0/file-put/";
    require(request.starts_with(prefix)&&produce);
    auto end=request.find(' ',prefix.size());require(end!=request.npos);
    auto target=request.substr(prefix.size(),end-prefix.size());
    auto slash=target.find('/');require(slash!=target.npos);
    Upload file{string(target.substr(0,slash)),{},{}};
    auto name=target.substr(slash+1);
    while(!name.empty()){
        if(name.front()=='%'){
            require(name.size()>=3);file.name+=char(httpNumber(name.substr(1,2),16));name.remove_prefix(3);
        }else{file.name+=name.front();name.remove_prefix(1);}
    }
    string wire;produce([&](string_view p){wire+=p;});
    if(request.find("Transfer-Encoding: chunked\r\n")!=request.npos){
        string_view in(wire);
        for(;;){
            auto e=in.find("\r\n");require(e!=in.npos);
            auto n=httpNumber(in.substr(0,e),16);in.remove_prefix(e+2);
            require(n<=in.size()&&in.size()-n>=2&&in.substr(size_t(n),2)=="\r\n");
            file.data+=in.substr(0,size_t(n));in.remove_prefix(size_t(n)+2);
            if(!n){require(in.empty());break;}
        }
    }else{
        auto at=request.find("Content-Length: ");require(at!=request.npos);at+=16;
        auto e=request.find("\r\n",at);require(e!=request.npos&&httpNumber(request.substr(at,e-at))==wire.size());
        file.data=std::move(wire);
    }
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
struct Inbox {
    std::atomic_bool deleted=false;
    bool shortBody=false;
    // The caller supplies platform-specific cancellable long polling only
    // after successful DELETE; all file protocol and integrity cases are shared.
    bool serve(string_view request,unsigned expected,const LocalSink& consume,
               std::optional<uint64_t> length,const std::function<void()>& wait={}){
        if(request.starts_with("GET /localapi/v0/files/?")){
            require(expected==200);
            if(!deleted){consume(R"([{"Name":"collected.txt","Size":9}])");return true;}
            require(bool(wait));wait();throw Error{};
        }
        if(request.starts_with("GET /localapi/v0/files/collected.txt ")){
            require(expected==200&&length==9&&!deleted);
            string wire="HTTP/1.0 200 OK\r\nContent-Length: 9\r\n\r\n";
            wire+=shortBody?"col":"collected";
            response(wire,expected,consume,length);return true;
        }
        if(request.starts_with("DELETE /localapi/v0/files/collected.txt ")){
            require(expected==204&&!deleted);deleted=true;return true;
        }
        return false;
    }
};

}
