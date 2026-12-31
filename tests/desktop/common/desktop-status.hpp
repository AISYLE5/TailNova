// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "fixture.hpp"
#include "../../../desktop/common/bypass.hpp"
#include "desktop-localapi.hpp"
#include "../../../desktop/common/workspace.hpp"
#include "../../../desktop/common/clipboard.hpp"
#include "../../../desktop/common/status-events.hpp"
#include "../../../desktop/common/jobs.hpp"
#include "../../../desktop/common/send-scope.hpp"
#include <cstring>

namespace tn::test {
inline void testInteractiveScope(){
    Network now;now.protocol=tailnovaProtocol;now.backend="Running";now.hasAccount=true;
    now.identity="42:pc";now.session=string(32,'a');
    SendScope current{now.identity,now.session},other{"43:other",string(32,'b')};
    require(accountScope(now)==current&&!sendScope(now,current,{})); // Running before map-poll
    now.online=true;
    require(sendScope(now,current,{})==current&&sendScope(now,{},current)==current&&sendScope(now,{},{})==current);
    require(!sendScope(now,current,other)&&!sendScope(now,other,current)&&!sendScope(now,{},other));
    require(!sendScope(now,{"42:pc",{}},{})&&!sendScope(now,{},{"42:pc",{}}));
    now.session=string(32,'b');require(!sendScope(now,current,current));now.session=current.second;
    now.protocol=4;require(emptyScope(accountScope(now))&&!sendScope(now,{},{}));now.protocol=tailnovaProtocol;
    now.hasAccount=false;require(emptyScope(accountScope(now))&&!sendScope(now,{},{}));now.hasAccount=true;
    now.backend="Stopped";require(emptyScope(accountScope(now))&&!sendScope(now,{},{}));
}

inline void testLocalStatus() {
    // Empty strings are valid UTF-8 (optional names), but not sendable text.
    require(validUtf8("")&&!validText("")&&!validUtf8("\xff"));
    auto caps=[](const string& attrs){return parseStatus(R"({"TailNovaProtocol":1,"BackendState":"Running","Self":{"ID":"pc","UserID":1,"Online":true,"TailscaleIPs":["100.64.0.1"],"CapMap":)"+attrs+R"(},"Peer":{"p":{"CapMap":{"drive:share":null}}}})");};
    auto emptyCaps=caps("{}"); require(emptyCaps.driveCapsKnown && !emptyCaps.driveAccess && !emptyCaps.driveShare);
    auto accessOnly=caps(R"({"drive:access":null})"); require(accessOnly.driveAccess && !accessOnly.driveShare);
    auto shareOnly=caps(R"({"drive:share":[]})"); require(!shareOnly.driveAccess && shareOnly.driveShare);
    auto missing=caps("null"); require(!missing.driveCapsKnown && !missing.driveShare && !missing.driveAccess);

    // The receiver only starts a user file server for a real, nonempty share
    // snapshot. Unrelated events and null must not revoke an active snapshot.
    auto initial=receiverNotification(R"({"State":6,"DriveShares":[{"name":"folder","path":"D:\\folder"}]})");
    require(initial.session&&initial.running==true&&initial.publishing==true);
    require(receiverNotification(R"({"State":4})").running==false);
    auto cleared=receiverNotification(R"({"DriveShares":[]})");
    require(!cleared.session&&cleared.publishing==false);
    require(!receiverNotification(R"({"DriveShares":null,"OutgoingFiles":[]})").publishing);
    require(!receiverNotification(R"({"OutgoingFiles":[{"Name":"DriveShares"}]})").publishing);
    rejects([]{receiverNotification(R"({"DriveShares":{}})");});

    require(receiverNotification(R"({"TailNovaBypassChanged":true})").status);
    auto peerChange=receiverNotification(R"({"TailNovaStatusChanged":true})");
    auto sessionChange=receiverNotification(R"({"TailNovaSessionChanged":true})");
    require(peerChange.status&&!peerChange.shares&&!peerChange.session);
    require(sessionChange.status&&sessionChange.shares&&sessionChange.session);
    auto inboxPage=[](string_view items,string_view next={}){
        return parseInboxPage(R"({"Revision":7,"Incomplete":false,"Items":)"+string(items)+R"(,"Next":")"+string(next)+R"("})");
    };
    auto page=inboxPage(R"([{"ID":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","Name":"test% 文.txt","Size":4},{"ID":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","Name":"zero","Size":0}])",string(64,'b'));
    require(page.revision==7&&page.items.size()==2&&page.items[0].size==4&&page.items[1].size==0&&page.next==page.items[1].id);
    require(inboxPage("[]").items.empty());
    rejects([&]{inboxPage("null");});
    rejects([&]{inboxPage(R"([{"Name":"missing ID","Size":1}])");});
    rejects([&]{inboxPage(R"([{"Name":"bad","Size":-1}])");});
    rejects([&]{inboxPage(R"([{"ID":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","Name":"same","Size":1},{"ID":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","Name":"same","Size":1}])");});
    rejects([&]{inboxPage("[]","not-an-id");});
    rejects([&]{inboxPage(R"([{"ID":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","Name":"one","Size":0},{"ID":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","Name":"two","Size":0}])");});
    require(validTaildropName("中文 🌐.png"));
    for(auto name:{"a\u200bb","a\u202eb","a\ue000b","a\u2028b","a\u2029b"})
        require(!validTaildropName(name));
    require(numberedReceiveName(TN_TEXT(".tar.gz"),1)==TN_TEXT(".tar.gz (1)"));
    require(numberedReceiveName(TN_TEXT("file.tar.xz"),2)==TN_TEXT("file (2).tar.xz"));
    require(!validTaildropName("../bad")&&!validTaildropName("a/b")&&!validTaildropName("a\\b"));
    auto decode=[](string wire,unsigned code,std::optional<uint64_t> size={}){
        string output;
        localFixture::response(wire,code,[&](string_view b){output+=b;},size);
        return output;
    };
    require(decode("HTTP/1.0 200 OK\r\nContent-Length: 4\r\n\r\ndata",200,4)=="data");
    require(decode("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\ndata\r\n0\r\n\r\n",200)=="data");
    string binary(131073,'\0');binary[65535]='\n';binary.back()='x';
    string wire="HTTP/1.0 200 OK\r\nContent-Length: 131073\r\n\r\n"+binary;
    string decoded;
    localFixture::response(wire,200,[&](string_view s){decoded+=s;},binary.size(),65536);
    require(decoded==binary);
    decoded.clear();
    localFixture::response("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1\r\na\r\n2\r\nbc\r\n0\r\nX-End: ok\r\n\r\n",
        200,[&](string_view s){decoded+=s;},{},1);
    require(decoded=="abc");
    rejects([&]{decode("HTTP/1.0 200 OK\nContent-Length: 0\r\n\r\n",200);});
    require(decode("HTTP/1.0 204 No Content\r\n\r\n",204).empty());
    rejects([&]{decode("HTTP/1.0 200 OK\r\nContent-Length: 4\r\n\r\ndat",200,4);});
    rejects([&]{decode("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nTransfer-Encoding: chunked\r\n\r\n",200);});
    rejects([&]{decode("HTTP/1.0 200 OK\r\n\r\ndata",200,4);});
    const string body =
        R"({"TailNovaProtocol":1,"BackendState":"Running","Self":{"ID":"pc","UserID":123,"Online":true,"TailscaleIPs":["100.64.0.1"]}})";
    const string header = "HTTP/1.0 200 OK\r\n";
    // Decode status through the same bounded HTTP reader used by both
    // native clients, not a second legacy implementation.
    auto decodeStatus=[&](string wire){return parseStatus(decode(std::move(wire),200));};
    require(decodeStatus(header + "\r\n" + body).identity == "123:pc");
    require(decodeStatus("HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
                              "\r\n\r\n" + body).online);
    rejects([&] { decodeStatus("HTTP/1.0 403 Forbidden\r\n\r\n" + body); });
    rejects([&] { decodeStatus(header + "Transfer-Encoding: chunked\r\n\r\n" + body); });
    rejects([&] { decodeStatus(header + "Content-Length: 4\r\n\r\n" + body); });
    rejects([&] { decodeStatus(header + "Content-Length: " + std::to_string(body.size()) +
                                    "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body); });
    rejects([&] { decodeStatus(header + "\r\n" + body.substr(0, body.size() - 1)); });
    rejects([&] { decodeStatus(header + string(8192, 'a') + "\r\n\r\n" + body); });
    rejects([&] { decodeStatus(header + "\r\n"); });
    rejects([] { status(nowMs() - 1); });
}

inline void testPeerStatus() {
    const string json = R"({
        "TailNovaProtocol":1,
        "BackendState":"Running",
        "Self":{"ID":"pc","Online":true,"UserID":9007199254740993,"TailscaleIPs":["100.64.0.1"]},
        "Peer":{
            "a":{"ID":"a","HostName":"test\u673a","UserID":9007199254740993,"OS":"android","TailNovaFile":true,"TailNovaText":true,"Online":true,"TailscaleIPs":["::1","100.64.0.2"]},
            "b":{"ID":"b","UserID":9007199254740992,"OS":"android","TailNovaFile":true,"TailNovaText":true,"Online":true,"TailscaleIPs":["100.64.0.3"]},
            "c":{"ID":"c","UserID":9007199254740993,"OS":"android","TailNovaFile":true,"TailNovaText":true,"Online":false,"TailscaleIPs":["100.64.0.4"]},
            "other-offline":{"ID":"other-offline","UserID":9007199254740992,"OS":"linux","TailNovaFile":true,"TailNovaText":true,"Online":false,"TailscaleIPs":["100.64.0.11"]},
            "tag-offline":{"ID":"tag-offline","UserID":9007199254740993,"OS":"linux","TailNovaFile":true,"TailNovaText":true,"Tags":["tag:server"],"Online":false,"TailscaleIPs":["100.64.0.12"]},
            "win":{"ID":"win","UserID":9007199254740993,"OS":"Windows","TailNovaFile":true,"TailNovaText":true,"Online":true,"TailscaleIPs":["100.64.0.9"]},
            "mac":{"ID":"mac","UserID":9007199254740993,"OS":"darwin","TailNovaFile":true,"TailNovaText":true,"Online":true,"TailscaleIPs":["100.64.0.10"]},
            "d":{"ID":"d","UserID":9007199254740993,"OS":"linux","TailNovaFile":true,"TailNovaText":true,"Online":true,"TailscaleIPs":["100.64.0.5"]},
            "e":{"ID":"bad|id","UserID":9007199254740993,"OS":"android","TailNovaFile":true,"TailNovaText":true,"Online":true,"TailscaleIPs":["100.64.0.6"]},
            "f":{"ID":"pc","UserID":9007199254740993,"OS":"android","TailNovaFile":true,"TailNovaText":true,"Online":true,"TailscaleIPs":["100.64.0.7"]},
            "g":{"ID":"g","UserID":9007199254740993,"Tags":["tag:server"],"HostName":"tagged","OS":"android","TailNovaFile":true,"TailNovaText":true,"Online":true,"TailscaleIPs":["100.64.0.8"]}
        }
    })";
    auto net = parseStatus(json);
    require(net.online && net.identity == "9007199254740993:pc");
    require(net.byAddress("100.64.0.2"));
    require(!net.byAddress("100.64.0.3"));
    require(!net.byAddress("100.64.0.8"));
    require(net.peers.size()==6 && net.offlinePeers.size()==3);
    require(!net.find("9007199254740993:c")&&!net.byAddress("100.64.0.4"));
    require(net.findFile("9007199254740992:b")&&!net.find("9007199254740992:b"));
    require(net.findFile("9007199254740993:mac")&&!net.find("9007199254740993:mac"));
    auto uiModel=ui::Devices::from(net);
    require(uiModel.count()==6&&uiModel.totalCount()==9&&!uiModel.device(6)->online);
    require(uiModel.onlineSelection({"9007199254740993:c","9007199254740993:a","9007199254740992:b"},true)==PeerKeys{"9007199254740993:a"});
    require(uiModel.onlineSelection({"9007199254740993:c","9007199254740993:a","9007199254740992:b"},false)==PeerKeys{"9007199254740993:a","9007199254740992:b"});
    require(net.find("9007199254740993:a"));
    auto phone = net.find("9007199254740993:a");
    require(phone->android && phone->name == TN_TEXT("test机"));
    for (auto ip : {"100.64.0.5", "100.64.0.9"}) {
        auto peer = net.byAddress(ip);
        require(peer && !peer->android && net.find(peer->key) == peer);
    }
    require(!net.byAddress("100.64.0.10"));
    net.peers.push_back(net.peers.front());
    require(!net.byAddress(net.peers.front().ip) && !net.find(net.peers.front().key));

    auto stopped = parseStatus(
        R"({"TailNovaProtocol":1,"BackendState":"Stopped","Self":{"ID":"pc","Online":true,"UserID":123,"TailscaleIPs":["100.64.0.1"]}})");
    require(!stopped.online);
    auto fresh=parseStatus(R"({"TailNovaProtocol":1,"BackendState":"NeedsLogin","HaveNodeKey":false,"Self":null})");
    require(!fresh.online && !fresh.hasAccount && ui::Devices::from(fresh).serviceReady);
    require(fresh.protocol==tailnovaProtocol);
    for(auto version:{"0","2","3","4","4294967297","18446744073709551617","\"1\"","1.0","01","+1","null"}){
        rejects([&]{parseStatus(string(R"({"BackendState":"NeedsLogin","TailNovaProtocol":)")+version+"}");});
    }
    rejects([]{parseStatus(R"({"BackendState":"NeedsLogin"})");});
    rejects([]{parseStatus(R"({"TailNovaProtocol":1,"TailNovaProtocol":1,"BackendState":"NeedsLogin"})");});
    auto stoppedAccount=parseStatus(R"({"TailNovaProtocol":1,"BackendState":"Stopped","HaveNodeKey":true,"Self":{"ID":"pc","UserID":123,"TailscaleIPs":["100.64.0.1"]}})");
    require(!stoppedAccount.online && stoppedAccount.hasAccount);
    rejects([] { parseStatus(R"({"TailNovaProtocol":1,"Self":{"UserID":123,"TailscaleIPs":["100.64.0.1"]}})"); });
    rejects([] { parseStatus(R"({"TailNovaProtocol":1,"BackendState":"Running","Self":{"ID":"pc","UserID":"123","Online":true,"TailscaleIPs":["100.64.0.1"]}})"); });
}

inline void testNetworkPreferences() {
    auto net=parseStatus(R"({"TailNovaProtocol":1,"BackendState":"Running","Self":{"ID":"pc","UserID":42,"Online":true,"TailscaleIPs":["fd7a:115c:a1e0::1","100.64.0.1"]},"Peer":{
        "exit":{"ID":"exit","UserID":99,"HostName":"router","OS":"darwin","Tags":["tag:server"],"Online":false,"ExitNodeOption":true,"TailscaleIPs":["100.64.0.2","fd7a:115c:a1e0::2"]},
        "plain":{"ID":"normal","UserID":42,"Online":true,"OS":"linux","TailscaleIPs":["100.64.0.3"]},
        "v6":{"ID":"v6exit","UserID":99,"Online":true,"ExitNodeOption":true,"TailscaleIPs":["fd7a:115c:a1e0::4"]}
    }})");
    require(net.pc=="100.64.0.1"&&net.ipv6=="fd7a:115c:a1e0::1");
    require(net.exitNodes.size()==2&&net.peers.size()==2);
    require(net.exitNodes[0].id=="v6exit"&&net.exitNodes[1].id=="exit"&&!net.exitNodes[1].online);
    auto prefs=parseNetworkPrefs(R"({"RunSSH":true,"RunWebClient":false,"RouteAll":true,"ShieldsUp":false,"CorpDNS":true,"ExitNodeAllowLANAccess":false,"ExitNodeID":"exit","ExitNodeIP":"","AdvertiseRoutes":["192.168.0.0/24","fd12:3456::/64","0.0.0.0/0","::/0"]})");
    require(prefs.runSSH&&!prefs.runWebClient);
    require(prefs.acceptRoutes&&!prefs.shieldsUp&&prefs.acceptDNS&&!prefs.exitLAN&&prefs.advertiseExit&&prefs.usingExit());
    require(prefs.routes=="192.168.0.0/24,fd12:3456::/64");
    auto empty=parseNetworkPrefs(R"({"RouteAll":false,"ShieldsUp":true,"CorpDNS":false,"ExitNodeAllowLANAccess":true,"ExitNodeID":"","ExitNodeIP":"","AdvertiseRoutes":null})");
    require(!empty.usingExit()&&!empty.advertiseExit&&empty.routes.empty()&&empty.exitLAN&&empty.shieldsUp);
    require(normalizeSubnetRoutes(" 192.168.0.0/24, fd12:3456::/64,192.168.0.0/24 ")==prefs.routes);
    require(normalizeSubnetRoutes(" ").empty());
    for(auto bad:{"0.0.0.0/0,::/0","192.168.0.1/24","10.0.0.0/33","a/24","192.168.0.0/24,","10.0.0.0/8 --shields-up=true"})
        rejects([&]{normalizeSubnetRoutes(bad);});
    rejects([]{parseNetworkPrefs(R"({"CorpDNS":true})");});
    require(networkSetArgument(net,NetworkSetting::ExitNode,"exit")=="--exit-node=100.64.0.2");
    require(networkSetArgument(net,NetworkSetting::ExitNode,"v6exit")=="--exit-node=fd7a:115c:a1e0::4");
    require(networkSetArgument(net,NetworkSetting::ExitNode,"")=="--exit-node=");
    rejects([&]{networkSetArgument(net,NetworkSetting::ExitNode,"normal");});
    require(networkSetArgument(net,NetworkSetting::ExitLAN,"true")=="--exit-node-allow-lan-access=true");
    require(networkSetArgument(net,NetworkSetting::AcceptDNS,"false")=="--accept-dns=false");
    require(networkSetArgument(net,NetworkSetting::AdvertiseRoutes,"192.168.0.0/24")=="--advertise-routes=192.168.0.0/24");
    require(networkSetArgument(net,NetworkSetting::AdvertiseExit,"true")=="--advertise-exit-node=true");
    require(networkSetArgument(net,NetworkSetting::AcceptRoutes,"false")=="--accept-routes=false");
    require(networkSetArgument(net,NetworkSetting::ShieldsUp,"true")=="--shields-up=true");
    rejects([&]{networkSetArgument(net,NetworkSetting::SSH,"true");});
    rejects([&]{networkSetArgument(net,NetworkSetting::WebClient,"true");});
    auto caps=parseStatus(R"({"TailNovaProtocol":1,"TailNovaSession":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","BackendState":"Running","Self":{"ID":"pc","UserID":42,"Online":true,"TailscaleIPs":["100.64.0.1"]},"TailNovaNetworkCapabilities":{"ssh":true,"webclient":true}})");
    require(caps.sshSupported&&caps.webClientSupported&&caps.protocol==tailnovaProtocol&&caps.session==string(32,'a'));
    require(preferenceBody("42:pc",caps.session,"run-ssh","true")==R"({"account":"42:pc","session":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","key":"run-ssh","value":"true"})");
    rejects([]{preferenceBody("42:pc","invalid","run-ssh","true");});
    require(networkSetArgument(caps,NetworkSetting::SSH,"true")=="--ssh=true");
    require(networkSetArgument(caps,NetworkSetting::WebClient,"false")=="--webclient=false");
    rejects([&]{networkSetArgument(net,NetworkSetting::ShieldsUp,"true --accept-dns=false");});
    net.prefs=prefs;
    auto model=ui::Devices::from(net);
    require(model.networkEditable()&&model.ipv4=="100.64.0.1"&&model.ipv6=="fd7a:115c:a1e0::1");
    require(model.exitLabel().find(TN_TEXT("router"))!=NativeString::npos&&model.routeLabel()==nativeString(prefs.routes));
    const string base=R"({"RouteAll":false,"ShieldsUp":false,"CorpDNS":true,"ExitNodeAllowLANAccess":false,"ExitNodeID":"","ExitNodeIP":"","AdvertiseRoutes":null)";
    auto withBypass=[&](string_view value){return parseNetworkPrefs(base+",\"TailNovaBypassRules\":"+string(value)+"}");};
    require(!parseNetworkPrefs(base+"}").bypassRoutes);
    require(withBypass("null").bypassRoutes=="[]"&&withBypass("[]").bypassRoutes=="[]");
    BypassRule sample,second;sample.destination="192.168.1.1";second.destination="2001:db8::/64";
    rejects([&]{sample.encode();});sample.device=second.device="system";
    auto config=encodeBypass({sample,second});
    require(bypassRules(config).front().name.empty());
    auto bypass=withBypass(config);require(bypass.bypassRoutes==config);
    require(normalizeBypassRoutes(config)==config);
    require(normalizeBypassRoutes(" ")=="[]");
    for(auto bad:{"0.0.0.0/0","::/0","192.0.2.1/24","192.0.2.1:80","example.com","192.0.2.1/33"}){
        BypassRule invalid;invalid.device="system";invalid.destination=bad;rejects([&]{invalid.encode();});
    }
    sample.name="家庭 NAS";sample.scope="192.168.1.0/24";sample.when="exit";
#ifndef _WIN32
    sample.protocol="tcp";sample.ports="445，80-82,82-84,445";
#endif
    auto encoded=encodeBypass({sample});
    auto rows=bypassRules(encoded);
    require(rows.size()==1&&rows[0].name==sample.name&&rows[0].when=="exit"&&encodeBypass(rows)==encoded);
#ifndef _WIN32
    require(rows[0].ports=="80-84,445");
    sample.ports="65536";rejects([&]{sample.encode();});sample.ports="*";
#endif
    sample.enabled=false;
    require(!bypassRules(encodeBypass({rows[0],sample}))[1].enabled);
    vector<BypassRule> many(33,second);rejects([&]{encodeBypass(many);});
    rejects([&]{withBypass(R"(["192.0.2.1","192.0.2.2"])" );});
    rejects([&]{withBypass("false");});
    require(!model.bypassEditable());
    rejects([&]{networkSetArgument(net,NetworkSetting::BypassRoutes,config);});
    net.prefs=bypass;
    require(networkSetArgument(net,NetworkSetting::BypassRoutes,config)=="--tailnova-bypass-rules="+config);
    require(networkSetArgument(net,NetworkSetting::BypassRoutes,"[]")=="--tailnova-bypass-rules=[]");
    auto observed=parseStatus(R"({"TailNovaProtocol":1,"BackendState":"Running","Self":{"ID":"pc","Online":true,"UserID":42,"TailscaleIPs":["100.64.0.1"]},"TailNovaBypassStates":["active","route"],"TailNovaBypassSnapshot":"[]"})");
    require(observed.bypassSnapshot=="[]"&&observed.bypassStates==vector<string>{"active","route"});
    net.bypassSnapshot=config;net.bypassStates=observed.bypassStates;
    model=ui::Devices::from(net);require(model.bypassEditable()&&model.bypassState(0)=="active"&&model.bypassState(1)=="route");
    net.bypassSnapshot="[]";model=ui::Devices::from(net);require(model.bypassState(0).empty());
    auto onlyV6=parseStatus(R"({"TailNovaProtocol":1,"BackendState":"Running","Self":{"ID":"v6","UserID":42,"Online":true,"TailscaleIPs":["fd7a:115c:a1e0::6"]}})");
    require(onlyV6.hasAccount&&onlyV6.online&&!onlyV6.textReady&&onlyV6.pc.empty()&&onlyV6.ipv6=="fd7a:115c:a1e0::6");
}

inline void testSendProgress(){
    Payload p;p.paths={TN_TEXT("a b.txt"),TN_TEXT("folder.zip")};
    ProgressBook book;int wakes=0;book.onChange([&](bool,bool){++wakes;});
    auto task=book.add(p);require(book.listing().queued==1&&task->snapshot().items==2);
    task->preparing();task->target(TN_TEXT("Fixture device"));
    OutgoingMatch observer("peer",task);
    observer.start(1,{{TN_TEXT("a b.txt"),{},"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},{TN_TEXT("folder.zip"),{},"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"}});
    observer.observe(parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"old","PeerID":"peer","Name":"a%20b.txt","DeclaredSize":1000,"Sent":1000,"Finished":true},{"ID":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","PeerID":"wrong","Name":"a%20b.txt","DeclaredSize":1000,"Sent":999}]})"));
    require(!task->snapshot().measured);
    observer.observe(parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","PeerID":"peer","Name":"a%20b.txt","Started":"2026-12-24T10:00:01.001+08:00","DeclaredSize":1000,"Sent":500}]})"));
    auto v=task->snapshot();require(v.measured&&v.sent==500&&v.total==1000&&v.fraction()==0.5&&v.confirmed==0);
    auto beforeRepeat=wakes;
    observer.observe(parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","PeerID":"peer","Name":"a%20b.txt","Started":"2026-12-24T10:00:01.001+08:00","DeclaredSize":1000,"Sent":400}]})"));
    observer.observe(parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","PeerID":"peer","Name":"a%20b.txt","Sent":500}]})"));
    require(task->snapshot().sent==500&&task->snapshot().total==1000&&wakes==beforeRepeat);
    observer.observe(parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","PeerID":"peer","Name":"a%20b.txt","Started":"2026-12-24T10:00:01.001+08:00","DeclaredSize":1000,"Sent":1000,"Finished":true}]})"));
    require(task->snapshot().phase==SendPhase::Confirming&&!task->snapshot().terminal());
    observer.observe(parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","PeerID":"peer","Name":"a%20b.txt","Started":"2026-12-24T10:00:01.001+08:00","DeclaredSize":1000,"Sent":1000,"Finished":true},{"ID":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","PeerID":"peer","Name":"folder.zip","Started":"2026-12-24T02:00:03Z","DeclaredSize":-1,"Sent":4096}]})"));
    v=task->snapshot();require(v.current==2&&v.sent==4096&&!v.total&&!v.fraction()&&v.file==TN_TEXT("folder.zip"));
    observer.finish(2);require(task->snapshot().confirmed==2&&!task->snapshot().terminal());
    task->complete();require(task->snapshot().terminal()&&task->snapshot().fraction()==1.&&wakes>4);
    // HTTP headers and JSON notifications fragmented over the native pipe.
    string wire="HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n\r\n{\"Version\":\"fixture\"}\n{\"OutgoingFiles\":[]}\n";
    size_t offset=0,events=0;
    readOutgoingWatch([&](char* data,size_t size){
        auto n=std::min({size_t(7),size,wire.size()-offset});memcpy(data,wire.data()+offset,n);offset+=n;return n;
    },[&](auto records){++events;if(events==1)require(!records);else require(records&&records->empty());});
    require(events==2);

    auto now=SendProgress::Clock::now();
    // Saturate at 2^64 before converting to uint64_t, including targets where
    // long double has the same precision as double (Windows ARM64).
    auto saturated=book.add(p);require(saturated->preparing());saturated->file(1,TN_TEXT("large.bin"),{});
    saturated->bytes(1,0,{},false,now-std::chrono::milliseconds(200));
    saturated->bytes(1,UINT64_MAX,{},false,now);
    require(saturated->snapshot().speed==UINT64_MAX);

    // Cancel affects exactly the selected ID, including a task waiting in line.
    auto queued=book.add(p),next=book.add(p);
    {
        ProgressBook group;
        auto batch=std::make_shared<SendBatch>(3,2);
        auto first=group.add(p,batch),second=group.add(p,batch),third=group.add(p,batch);
        first->complete();second->requestCancel();second->fail({});third->fail(TN_TEXT("error"));
        auto result=first->snapshot();
        require(result.succeeded==1&&result.failed==1&&result.cancelled==1&&result.skipped==2);
        require(group.listing().failed&&sendDetail(result).find(TN_TEXT("1/3"))!=NativeString::npos);
    }
    ProgressBook every;vector<std::shared_ptr<SendProgress>> entries;
    for(int i=0;i<5;++i)entries.push_back(every.add(p));
    auto lastPage=every.listing(4,false,4);require(lastPage.rows.size()==1&&lastPage.offset==4&&lastPage.total==5);
    every.cancel(lastPage.rows.back().id);require(entries.back()->snapshot().phase==SendPhase::Cancelled&&!entries.front()->cancelRequested());
    Jobs jobs; rejects([&]{jobs.push(Job{p,{}});});
    jobs.push(Job{p,{{"peer",queued}}});jobs.push(Job{p,{{"peer",next}}});
    book.cancel(queued->snapshot().id);
    require(queued->snapshot().phase==SendPhase::Cancelled&&!queued->preparing());
    require(!Job{p,{{"peer",queued}}}.deliver()); // must not touch the network
    Job job;require(jobs.pop(job)&&job.recipients.size()==1&&job.recipients.front().progress==next);jobs.finish();require(jobs.empty());
    auto active=book.add(p);require(active->preparing());active->file(2,TN_TEXT("folder.zip"),{});
    book.cancel(active->snapshot().id);
    require(active->snapshot().phase==SendPhase::Cancelling&&active->cancelRequested()&&!next->cancelRequested());
    rejects([&]{active->checkCancelled();});
    active->bytes(2,900,{},false); // late watcher events must not undo cancellation
    require(active->snapshot().phase==SendPhase::Cancelling);
    active->fail({});require(active->snapshot().phase==SendPhase::Cancelled&&!active->snapshot().cancellable());
    book.cancel(active->snapshot().id);require(active->snapshot().terminal());
    next->complete();book.cancel(next->snapshot().id);
    require(next->snapshot().phase==SendPhase::Complete&&!next->cancelRequested());

    // Failure creating a later progress row must resolve all earlier rows.
    auto first=book.add(p);
    rejects([&]{makeRecipientJob(p,{"123:a","123:b"},[&](const Payload&,Recipient& r){
        if(r.key=="123:b")throw Error{};
        r.progress=first;
    });});
    require(first->snapshot().phase==SendPhase::Failed);

    Job limit;limit.item=p;
    for(size_t i=0;i<maxSelectedPeers;++i)limit.recipients.push_back({"123:"+std::to_string(i),{}});
    jobs.push(std::move(limit));rejects([&]{jobs.push(Job{p,{{"123:extra",{}}}});});jobs.clear();
    auto a=book.add(p),b=book.add(p);Job both;both.item=p;both.recipients={{"123:a",a},{"123:b",b}};
    a->requestCancel();b->requestCancel();require(both.allCancelled()&&!both.deliver()); // no network
}

} // namespace tn::test
