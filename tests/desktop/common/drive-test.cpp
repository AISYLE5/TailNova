// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include "../../../desktop/common/drive.hpp"
#include <deque>
#include <iostream>
using namespace tn;
static const string sessionID="0123456789abcdef0123456789abcdef";

struct Expected {
    string method,path,body;
    unsigned code;
    string response;
    bool failure=false;
    string scope,session,precondition;
};
struct Fixture {
    std::deque<Expected> replies;
    DriveClient client{[this](string_view method,string_view path,string_view body,unsigned code,string_view scope,string_view session,string_view precondition){
        require(!replies.empty());auto e=std::move(replies.front());replies.pop_front();
        require(e.method==method&&e.path==path&&e.body==body&&e.code==code&&e.scope==scope&&e.session==session&&e.precondition==precondition);
        if(e.failure)throw Error{};
        return e.response;
    }};
    void state(string caps=R"({"drive:share":[],"drive:access":[]})",string user="42",string session=sessionID){
        string json="{\"TailNovaProtocol\":1,\"TailNovaSession\":\""+session+"\",\"BackendState\":\"Running\",\"Self\":{\"ID\":\"fixture\",\"UserID\":"+user+
            ",\"Online\":true,\"TailscaleIPs\":[\"100.64.0.1\"]";
        if(!caps.empty())json+=",\"CapMap\":"+caps;
        replies.push_back({"GET","/localapi/v0/tailnova-status?peers=false","",200,json+"}}",false,""});
    }
    void list(string json){replies.push_back({"GET",string(driveSharesPath),"",200,json,false,"42:fixture",sessionID,{}});}
    void write(string method,string body,unsigned code,string precondition,bool failure=false){replies.push_back({std::move(method),string(driveSharesPath),std::move(body),code,"",failure,"42:fixture",sessionID,std::move(precondition)});}
    void rejected(const std::function<void()>& work){
        bool failed=false;try{work();}catch(...){failed=true;}
        require(failed&&replies.empty());
    }
};
#ifdef _WIN32
int wmain(){
#else
int main(){
#endif
    try{
        const string one=R"([{"name":"docs","path":"/old","who":"user"}])";
        const DriveShare old{"docs","/old","user"};
        const DriveMutation stop{DriveAction::Stop,"docs",{},{},driveShareKey(old)};
        {
            Fixture f;f.state("");auto n=f.client.snapshot();
            require(!n.known&&!n.share&&!n.access&&f.replies.empty());
            f.state("{}");n=f.client.snapshot();require(n.known&&!n.share&&!n.access&&f.replies.empty());
            f.state(R"({"drive:access":[]})");n=f.client.snapshot();
            require(n.known&&!n.share&&n.access&&f.replies.empty());
            f.state(R"({"drive:share":[]})");f.list("[]");f.state(R"({"drive:share":[]})");n=f.client.snapshot();
            require(n.known&&n.share&&!n.access&&n.listed&&f.replies.empty());
        }
        {
            Fixture f;f.state();f.list(one);f.state();
            auto n=f.client.snapshot();require(n.scope=="42:fixture"&&n.listed&&n.share&&n.access&&n.shares==vector<DriveShare>{old}&&f.replies.empty());
        }
        {
            Fixture f;f.state();f.list(one);f.state(R"({"drive:share":[]})","43");
            f.rejected([&]{f.client.snapshot();});
        }
        {
            Fixture f;
            f.rejected([&]{f.client.mutate("42:fixture","bad-session",stop);});
            f.rejected([&]{f.client.mutate("42:fixture",sessionID,{DriveAction::Add,{},"INVALID/NAME","/new",{}});});
        }
        {
            // The atomic core rejects the single conditional request on any
            // account/session/capability/row conflict; no stale GET or retry.
            Fixture f;f.write("DELETE","docs",204,stop.expected,true);
            f.rejected([&]{f.client.mutate("42:fixture",sessionID,stop);});
            f.write("PUT",R"({"name":"docs","path":"/new"})",201,"absent",true);
            f.rejected([&]{f.client.mutate("42:fixture",sessionID,{DriveAction::Add,{},"docs","/new",{}});});
        }
        {
            Fixture f;f.write("DELETE","docs",204,stop.expected);
            f.state();f.list("[]");f.state();
            auto n=f.client.mutate("42:fixture",sessionID,stop);require(n.listed&&n.shares.empty()&&f.replies.empty());
        }
        {
            Fixture f;f.write("POST",R"(["docs","refresh"])",204,stop.expected);
            f.state();f.list(R"([{"name":"refresh","path":"/old","who":"user"}])");f.state();
            auto n=f.client.mutate("42:fixture",sessionID,{DriveAction::Rename,"docs","refresh",{},driveShareKey(old)});
            require(n.listed&&n.shares.front().name=="refresh"&&f.replies.empty());
        }
        {
            Fixture f;f.write("PUT",R"({"name":"refresh","path":"/new\"path"})",201,"absent");
            f.state();f.list("[]");f.state();
            f.client.mutate("42:fixture",sessionID,{DriveAction::Add,{},"refresh","/new\"path",{}});
            require(f.replies.empty());
        }
        {
            Fixture f;
            f.rejected([&]{f.client.mutate("42:fixture",sessionID,stop,[]{throw Error{};});}); // folder/closed token checks before any write
        }
        {
            Fixture f;f.write("DELETE","docs",204,stop.expected);
            f.state(R"({"drive:share":[]})","42","ffeeddccbbaa99887766554433221100");
            f.rejected([&]{f.client.mutate("42:fixture",sessionID,stop);}); // postwrite session change, no repeat
        }
        std::cout<<"PASS shared Taildrive scoped snapshot, mutations and permission races\n";
        return 0;
    }catch(...){std::cerr<<"FAIL shared Taildrive fixture\n";return 1;}
}
