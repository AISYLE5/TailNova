// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include "drive.hpp"
#include "local_http.hpp"
#include <algorithm>

namespace tn {
namespace {
constexpr string_view statePath="/localapi/v0/tailnova-status?peers=false";
const NativeChar* changed(){return tr(TN_TEXT("账号或权限已切换，请刷新。"),TN_TEXT("Account or permissions changed. Refresh first."));}
const NativeChar* unavailable(){return tr(TN_TEXT("无法访问 Taildrive，请检查服务及权限。"),TN_TEXT("Cannot access Taildrive. Check the service and permissions."));}
}
string driveShareKey(const DriveShare& s){
    return "["+driveJsonString(s.name)+","+driveJsonString(s.path)+","+driveJsonString(s.who)+"]";
}
DriveClient::DriveClient():request([](string_view method,string_view path,string_view body,unsigned expected,string_view scope,string_view session,string_view precondition){
    auto wire=localHttpRequest(method,path,body);
    if(!scope.empty()){
        require(validPeerKey(scope)&&validSession(session));
        auto boundary=wire.find("\r\n\r\n");require(boundary!=string::npos);
        string headers="X-TailNova-Account: "+string(scope)+"\r\nX-TailNova-Session: "+string(session)+"\r\n";
        if(!precondition.empty()){
            string encoded;
            if(precondition=="absent")encoded="absent";
            else{constexpr char hex[]="0123456789abcdef";for(unsigned char ch:precondition){encoded+=hex[ch>>4];encoded+=hex[ch&15];}}
            headers+="X-TailNova-Share-Expected: "+encoded+"\r\n";
        }
        wire.insert(boundary+2,headers);
    }
    string result;
    try {localExchange(wire,nowMs()+5000,noLocalCancel,expected,{},
        [&](string_view data){
            require(result.size()+data.size()<=4*1024*1024);
            result.append(data);
        });}
    catch(const LocalStatusError& e){
        if(e.status==409)throw Error{tr(TN_TEXT("共享、账号或权限已变更，请刷新。"),TN_TEXT("Share, account, or permissions changed. Refresh first."))};
        if(e.status==403)throw Error{tr(TN_TEXT("没有操作该共享的权限。"),TN_TEXT("Permission to manage this share is denied."))};
        throw;
    }
    return result;
}){}
Network DriveClient::state()const{
    auto n=parseStatus(request("GET",statePath,{},200,{},{},{}));
    require(n.backend=="Running"&&validPeerKey(n.identity)&&n.protocol==tailnovaProtocol&&validSession(n.session),
        tr(TN_TEXT("网络服务未连接或已切换。"),TN_TEXT("Backend disconnected or changed.")));
    return n;
}
void DriveClient::requireScope(const Network& n,string_view scope,string_view session){
    require(n.identity==scope&&n.session==session&&n.driveCapsKnown&&n.driveShare,changed());
}
DriveSnapshot DriveClient::snapshot(string_view observed,string_view session)const{
    const auto initial=state();
    if(!observed.empty())requireScope(initial,observed,session);
    DriveSnapshot result{initial.identity,initial.session,initial.driveCapsKnown,initial.driveShare,initial.driveAccess,false,{},{}};
    if(!result.known||!result.share)return result;
    try {result.shares=parseDriveShares(request("GET",driveSharesPath,{},200,result.scope,result.session,{}));result.listed=true;}
    catch(const Error& e){result.note=e.hasMessage()?NativeString(e.why):unavailable();}
    catch(...){result.note=unavailable();}
    const auto final=state();
    requireScope(final,result.scope,result.session);
    result.access=final.driveAccess;
    return result;
}
DriveSnapshot DriveClient::mutate(string_view scope,string_view session,const DriveMutation& m,const std::function<void()>& beforeWrite)const{
    require(validPeerKey(scope)&&validSession(session),changed());
    require((m.action==DriveAction::Add||(validShareName(m.old)&&!m.expected.empty()))&&
            (m.action==DriveAction::Stop||validShareName(m.name)));
    if(m.action==DriveAction::Add)
        require(!m.path.empty()&&validUtf8(m.path)&&m.path.find('\0')==string::npos);
    // The private route checks session, account, permission, exact
    // old row and vacant destination in the same backend lock as the write.
    // A preliminary GET cannot add safety to that CAS and would cost two to
    // three additional IPC calls. Never retry an uncertain mutation.
    if(beforeWrite)beforeWrite();
    switch(m.action){
        case DriveAction::Add:
            request("PUT",driveSharesPath,"{\"name\":"+driveJsonString(m.name)+",\"path\":"+driveJsonString(m.path)+"}",201,scope,session,"absent");break;
        case DriveAction::Rename:
            request("POST",driveSharesPath,"["+driveJsonString(m.old)+","+driveJsonString(m.name)+"]",204,scope,session,m.expected);break;
        case DriveAction::Stop:
            request("DELETE",driveSharesPath,m.old,204,scope,session,m.expected);break;
    }
    return snapshot(scope,session);
}
}
