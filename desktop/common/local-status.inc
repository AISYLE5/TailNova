// SPDX-License-Identifier: BSD-3-Clause
string localRequest(string_view request,Deadline until,unsigned expected){
    string body;localExchange(request,until,noLocalCancel,expected,{},
        [&](string_view part){body.append(part);},{});
    return body;
}
string localRequest(string_view request,Deadline until){
    return localRequest(request,until,200);
}
// Shared status requests; each platform authenticates its actual LocalAPI connection.
Network localStatus(Deadline until,bool peers,bool prefs) {
    string endpoint="/localapi/v0/tailnova-status?peers="+string(peers?"true":"false")+"&prefs="+(prefs?"true":"false");
    auto result=parseStatus(localRequest(localHttpRequest("GET",endpoint),until));
    if(result.prefs&&result.prefs->bypassRoutes)result.prefs->links=localBypassLinks();
    return result;
}
Network peerStatus(const string& selector,bool byIP,Deadline until) {
    require(byIP?validIp(selector):validPeerKey(selector));
    auto endpoint=string("/localapi/v0/tailnova-peer?")+(byIP?"ip=":"key=")+selector;
    return parseStatus(localRequest(localHttpRequest("GET",endpoint),until));
}
