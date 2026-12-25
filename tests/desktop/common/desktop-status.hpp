// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "fixture.hpp"
#include "desktop-localapi.hpp"
#include "../../../desktop/common/workspace.hpp"
#include "../../../desktop/common/clipboard.hpp"
#include "../../../desktop/common/status-events.hpp"
#include "../../../desktop/common/jobs.hpp"
#include <cstring>

namespace tn::test {
inline void testLocalStatus() {
    auto caps=[](const string& attrs){return parseStatus(R"({"BackendState":"Running","Self":{"ID":"pc","UserID":1,"Online":true,"TailscaleIPs":["100.64.0.1"],"CapMap":)"+attrs+R"(},"Peer":{"p":{"CapMap":{"drive:share":null}}}})");};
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

    auto waiting=parseWaitingFiles(R"([{"Name":"test% 文.txt","Size":4},{"Name":"zero","Size":0}])");
    require(waiting.size()==2&&waiting[0].size==4&&waiting[1].size==0);
    require(parseWaitingFiles("null").empty()&&parseWaitingFiles("[]").empty());
    rejects([]{parseWaitingFiles(R"([{"Name":"bad","Size":-1}])");});
    rejects([]{parseWaitingFiles(R"([{"Name":"same","Size":1},{"Name":"same","Size":1}])");});
    require(!validTaildropName("../bad")&&!validTaildropName("a/b")&&!validTaildropName("a\\b"));
    auto decode=[](string wire,unsigned code,std::optional<uint64_t> size={}){
        string output;
        localFixture::response(wire,code,[&](string_view b){output+=b;},size);
        return output;
    };
    require(decode("HTTP/1.0 200 OK\r\nContent-Length: 4\r\n\r\ndata",200,4)=="data");
    require(decode("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\ndata\r\n0\r\n\r\n",200)=="data");
    require(decode("HTTP/1.0 204 No Content\r\n\r\n",204).empty());
    rejects([&]{decode("HTTP/1.0 200 OK\r\nContent-Length: 4\r\n\r\ndat",200,4);});
    rejects([&]{decode("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nTransfer-Encoding: chunked\r\n\r\n",200);});
    rejects([&]{decode("HTTP/1.0 200 OK\r\n\r\ndata",200,4);});
    const string body =
        R"({"BackendState":"Running","Self":{"ID":"pc","UserID":123,"Online":true,"TailscaleIPs":["100.64.0.1"]}})";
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
        "BackendState":"Running",
        "Self":{"ID":"pc","Online":true,"UserID":9007199254740993,"TailscaleIPs":["100.64.0.1"]},
        "Peer":{
            "a":{"ID":"a","HostName":"test\u673a","UserID":9007199254740993,"OS":"android","Online":true,"TailscaleIPs":["::1","100.64.0.2"]},
            "b":{"ID":"b","UserID":9007199254740992,"OS":"android","Online":true,"TailscaleIPs":["100.64.0.3"]},
            "c":{"ID":"c","UserID":9007199254740993,"OS":"android","Online":false,"TailscaleIPs":["100.64.0.4"]},
            "other-offline":{"ID":"other-offline","UserID":9007199254740992,"OS":"linux","Online":false,"TailscaleIPs":["100.64.0.11"]},
            "tag-offline":{"ID":"tag-offline","UserID":9007199254740993,"OS":"linux","Tags":["tag:server"],"Online":false,"TailscaleIPs":["100.64.0.12"]},
            "win":{"ID":"win","UserID":9007199254740993,"OS":"Windows","Online":true,"TailscaleIPs":["100.64.0.9"]},
            "mac":{"ID":"mac","UserID":9007199254740993,"OS":"darwin","Online":true,"TailscaleIPs":["100.64.0.10"]},
            "d":{"ID":"d","UserID":9007199254740993,"OS":"linux","Online":true,"TailscaleIPs":["100.64.0.5"]},
            "e":{"ID":"bad|id","UserID":9007199254740993,"OS":"android","Online":true,"TailscaleIPs":["100.64.0.6"]},
            "f":{"ID":"pc","UserID":9007199254740993,"OS":"android","Online":true,"TailscaleIPs":["100.64.0.7"]},
            "g":{"ID":"g","UserID":9007199254740993,"Tags":["tag:server"],"HostName":"tagged","OS":"android","Online":true,"TailscaleIPs":["100.64.0.8"]}
        }
    })";
    auto net = parseStatus(json);
    require(net.online && net.identity == "9007199254740993:pc");
    require(net.byAddress("100.64.0.2"));
    require(!net.byAddress("100.64.0.3"));
    require(!net.byAddress("100.64.0.8"));
    require(net.peers.size() == 3);
    require(net.offlinePeers.size()==1&&net.offlinePeers.front().key=="9007199254740993:c");
    require(!net.find("9007199254740993:c")&&!net.byAddress("100.64.0.4"));
    auto uiModel=ui::Devices::from(net);
    require(uiModel.count()==3&&uiModel.totalCount()==4&&!uiModel.device(3)->online);
    require(uiModel.device(3)->address==TN_TEXT("100.64.0.4")&&!uiModel.device(4));
    require(uiModel.onlineSelection({"9007199254740993:c","9007199254740993:a","9007199254740992:b"})==
        PeerKeys{"9007199254740993:a"});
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
        R"({"BackendState":"Stopped","Self":{"ID":"pc","Online":true,"UserID":123,"TailscaleIPs":["100.64.0.1"]}})");
    require(!stopped.online);
    auto fresh=parseStatus(R"({"BackendState":"NeedsLogin","HaveNodeKey":false,"Self":null})");
    require(!fresh.online && !fresh.hasAccount && ui::Devices::from(fresh).serviceReady);
    auto stoppedAccount=parseStatus(R"({"BackendState":"Stopped","HaveNodeKey":true,"Self":{"ID":"pc","UserID":123,"TailscaleIPs":["100.64.0.1"]}})");
    require(!stoppedAccount.online && stoppedAccount.hasAccount);
    rejects([] { parseStatus(R"({"Self":{"UserID":123,"TailscaleIPs":["100.64.0.1"]}})"); });
    rejects([] { parseStatus(R"({"BackendState":"Running","Self":{"ID":"pc","UserID":"123","Online":true,"TailscaleIPs":["100.64.0.1"]}})"); });
}

inline void testNetworkPreferences() {
    auto net=parseStatus(R"({"BackendState":"Running","Self":{"ID":"pc","UserID":42,"Online":true,"TailscaleIPs":["fd7a:115c:a1e0::1","100.64.0.1"]},"Peer":{
        "exit":{"ID":"exit","UserID":99,"HostName":"router","OS":"darwin","Tags":["tag:server"],"Online":false,"ExitNodeOption":true,"TailscaleIPs":["100.64.0.2","fd7a:115c:a1e0::2"]},
        "plain":{"ID":"normal","UserID":42,"Online":true,"OS":"linux","TailscaleIPs":["100.64.0.3"]},
        "v6":{"ID":"v6exit","UserID":99,"Online":true,"ExitNodeOption":true,"TailscaleIPs":["fd7a:115c:a1e0::4"]}
    }})");
    require(net.pc=="100.64.0.1"&&net.ipv6=="fd7a:115c:a1e0::1");
    require(net.exitNodes.size()==2&&net.peers.size()==1&&net.peers[0].key=="42:normal");
    require(net.exitNodes[0].id=="v6exit"&&net.exitNodes[1].id=="exit"&&!net.exitNodes[1].online);
    auto prefs=parseNetworkPrefs(R"({"RouteAll":true,"ShieldsUp":false,"CorpDNS":true,"ExitNodeAllowLANAccess":false,"ExitNodeID":"exit","ExitNodeIP":"","AdvertiseRoutes":["192.168.0.0/24","fd12:3456::/64","0.0.0.0/0","::/0"]})");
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
    rejects([&]{networkSetArgument(net,NetworkSetting::ShieldsUp,"true --accept-dns=false");});
    net.prefs=prefs;
    auto model=ui::Devices::from(net);
    require(model.networkEditable()&&model.ipv4=="100.64.0.1"&&model.ipv6=="fd7a:115c:a1e0::1");
    require(model.exitLabel().find(TN_TEXT("router"))!=NativeString::npos&&model.routeLabel()==nativeString(prefs.routes));
    const string base=R"({"RouteAll":false,"ShieldsUp":false,"CorpDNS":true,"ExitNodeAllowLANAccess":false,"ExitNodeID":"","ExitNodeIP":"","AdvertiseRoutes":null)";
    auto withBypass=[&](string_view value){return parseNetworkPrefs(base+",\"TailNovaBypassRoutes\":"+string(value)+"}");};
    require(!parseNetworkPrefs(base+"}").bypassRoutes);
    require(withBypass("null").bypassRoutes==string{}&&withBypass("[]").bypassRoutes==string{});
    auto bypass=withBypass(R"(["192.0.2.1/32","198.51.100.0/24"])" );
    require(bypass.bypassRoutes=="192.0.2.1/32,198.51.100.0/24");
    require(normalizeBypassRoutes(" 198.51.100.0/24,192.0.2.1,192.0.2.1/32 ")==*bypass.bypassRoutes);
    require(normalizeBypassRoutes(" ").empty());
    for(auto bad:{"0.0.0.0/0","::/32","192.0.2.1/24","192.0.2.1:80","example.com","192.0.2.1,","192.0.2.1 --shields-up=true","192.0.2.1/33"})
        rejects([&]{normalizeBypassRoutes(bad);});
    string many="192.0.2.1";for(int i=0;i<16;++i)many+=",192.0.2.2";
    rejects([&]{normalizeBypassRoutes(many);});
    rejects([&]{withBypass(R"(["192.0.2.1,192.0.2.2"])" );});
    rejects([&]{withBypass("false");});
    require(!model.bypassEditable());
    rejects([&]{networkSetArgument(net,NetworkSetting::BypassRoutes,"192.0.2.1");});
    net.prefs=bypass;
    require(networkSetArgument(net,NetworkSetting::BypassRoutes,"192.0.2.1")=="--tailnova-bypass-routes=192.0.2.1/32");
    require(networkSetArgument(net,NetworkSetting::BypassRoutes,"")=="--tailnova-bypass-routes=");
    model=ui::Devices::from(net);require(model.bypassEditable()&&model.bypassLabel().find(TN_TEXT("2"))!=NativeString::npos);
    auto onlyV6=parseStatus(R"({"BackendState":"Running","Self":{"ID":"v6","UserID":42,"Online":true,"TailscaleIPs":["fd7a:115c:a1e0::6"]}})");
    require(onlyV6.hasAccount&&!onlyV6.online&&onlyV6.pc.empty()&&onlyV6.ipv6=="fd7a:115c:a1e0::6");
}

inline void testDesktopUi() {
    constexpr ui::Control order[]={ui::Control::Account,ui::Control::Folder,
        ui::Control::Autostart,ui::Control::AppUpdate,ui::Control::CoreUpdate,ui::Control::Shortcut};
    static_assert(std::size(ui::settings)==std::size(order));
    for(size_t k=0;k<std::size(order);++k)require(ui::settings[k].control==order[k]);
    for(auto page:{ui::Page::Settings,ui::Page::Network}){
        std::set<ui::Control> seen;int last=ui::sectionTop;
        require(ui::sectionTop==12);
        for(bool compact:{false,true})
            require(ui::rowTop(page,ui::groups(page).front().controls.front(),compact)==ui::sectionTop+ui::groupTitleHeight);
        for(const auto& group:ui::groups(page)){
            require(!group.controls.empty()&&*group.title.get());
            for(auto control:group.controls){
                require(seen.insert(control).second&&control!=ui::Control::Drive&&ui::rowFor(control).control==control);
                auto y=ui::rowTop(page,control,false);require(y>=last);
                last=y+ui::rowFor(control).height;
                require(ui::rowTop(page,control,true)+ui::rowHeight(ui::rowFor(control),true)<=ui::sectionHeight(page,true));
            }
        }
        require(seen.size()==size_t(page==ui::Page::Settings?4:ui::networkCount)&&last<ui::sectionHeight(page,false));
        if(page==ui::Page::Settings)require(!seen.contains(ui::Control::Folder)&&!seen.contains(ui::Control::Shortcut));
    }
    // The warning is actionable and purely advisory; the command is a literal
    // instruction for the user, not something the software executes.
    auto conflict=ui::conflictMessage();
    require(conflict.starts_with(ui::conflictWarning.get()));
    // Exact, individually copyable commands: never copy prose or combine them.
    for(auto text:{ui::conflictAdvice.zh,ui::conflictAdvice.en}){
        NativeView advice(text),stop(ui::stopOfficialCommand),start(ui::startCoreCommand);
        require(!stop.empty()&&!start.empty()&&stop!=start);
        require(stop.find(TN_TEXT("\n"))==NativeView::npos&&start.find(TN_TEXT("\n"))==NativeView::npos);
        require(advice.find(stop)!=NativeView::npos&&advice.find(start)!=NativeView::npos&&advice.find(stop)<advice.find(start));
    }
    require(NativeView(ui::coreStartAdvice.zh).find(ui::startCoreCommand)!=NativeView::npos);
    require(NativeView(ui::coreStartAdvice.en).find(ui::startCoreCommand)!=NativeView::npos);
    require(NativeView(ui::share::webdavAddress)==TN_TEXT("http://100.100.100.100:8080/"));
    require(*ui::copyStopCommand.get()&&*ui::copyStartCommand.get()&&*ui::share::webdavCopied.get()&&*ui::share::stopHint.get());
#ifdef _WIN32
    require(conflict.find(TN_TEXT("Stop-Service -Name Tailscale"))!=NativeString::npos);
    require(conflict.find(TN_TEXT("Start-Service -Name TailNovaCore"))!=NativeString::npos);
    require(NativeString(ui::coreStartAdvice.get()).find(TN_TEXT("Start-Service -Name TailNovaCore"))!=NativeString::npos);
#else
    require(conflict.find(TN_TEXT("sudo systemctl stop tailscaled.service"))!=NativeString::npos);
    require(conflict.find(TN_TEXT("sudo systemctl start tailnova-core.service"))!=NativeString::npos);
    require(NativeString(ui::coreStartAdvice.get()).find(TN_TEXT("sudo systemctl start tailnova-core.service"))!=NativeString::npos);
#endif
    auto fresh=ui::Devices::from(parseStatus(R"({"BackendState":"NeedsLogin","Version":"1.106.6-test-build"})"));
    require(fresh.coreVersion==TN_TEXT("1.106.6") && *ui::appVersion());

    // Fixture-only addresses. Self.UserID is the only valid lookup key, even
    // when a different profile appears first or before the Self object.
    string self=R"("BackendState":"Running","Self":{"ID":"me","UserID":42,"Online":true,"TailscaleIPs":["100.64.0.10"]})";
    string users=R"("User":{"99":{"LoginName":"someone@example.test"},"42":{"LoginName":"me@example.test"}})";
    for(auto json : {"{"+users+","+self+"}","{"+self+","+users+"}"}) {
        auto d=ui::Devices::from(parseStatus(json));
        require(d.signedIn && d.accountEmail==TN_TEXT("me@example.test") && NativeView(d.accountLabel())==d.accountEmail);
    }
    require(ui::Devices::from(parseStatus("{"+self+R"(,"User":{"99":{"LoginName":"someone@example.test"}}})")).accountEmail.empty());
    require(ui::Devices::from(parseStatus("{"+self+R"(,"User":{"42":{"LoginName":"non-email"}}})")).accountEmail.empty());
    require(ui::Devices::from(parseStatus("{"+users+R"(,"BackendState":"NeedsLogin"})")).accountEmail.empty());

    require(defaultShortcut.label() == "Ctrl+Shift+Space");
    require(Shortcut{Shortcut::Alt | Shortcut::Shift, "k"}.label() == "Alt+Shift+K");
    require(validPeerKey("123:node-a") && !validPeerKey("0:id") && !validPeerKey("123:bad:key"));
    require(validText("hello 🌐") && !validText(string("a\0b", 3)) && !validText("\xff"));
    require(!validPng(string(50, 'x')));
    NativeString app = title, files = TN_TEXT("--send-files"), path = TN_TEXT("中文.txt");
    NativeChar* args[] = {app.data(), files.data(), path.data()};
    require(command(1, args) == Command::Window && command(2, args) == Command::Unknown &&
            command(3, args) == Command::SendFiles);

    ui::Devices model;
    require(model.busy()&&!model.available()&&!model.onlineChoice(0));
    Network net;net.pc="100.64.0.1";net.hasAccount=true;
    net.peers.push_back({"123:b","100.64.0.2",TN_TEXT("Desktop")});
    net.peers.push_back({"123:c","100.64.0.3",TN_TEXT("Phone"),true});
    net.offlinePeers.push_back({"123:d","100.64.0.4",TN_TEXT("Offline laptop")});
    model=ui::Devices::from(net);
    require(!model.available()&&!model.count()&&model.totalCount()==3);
    net.online=true;model=ui::Devices::from(std::move(net));
    require(model.available()&&model.count()==2&&model.totalCount()==3);
    require(!model.device(-1)&&model.device(0)->online&&!model.device(2)->online);
    require(!model.onlineChoice(2)&&!model.onlineChoice(-1));
    require(*model.onlineChoice(0)=="123:b"&&NativeView(model.devices[0].label)==TN_TEXT("Desktop · 100.64.0.2"));
    PeerKeys checked;
    require(togglePeerKey(checked,"123:b",true)&&togglePeerKey(checked,"123:c",true)&&togglePeerKey(checked,"123:d",true));
    require(!togglePeerKey(checked,"123:b",true)&&!togglePeerKey(checked,"0:bad",true));
    require(containsPeerKey(checked,"123:d")&&model.onlineSelection(checked)==PeerKeys{"123:b","123:c"});
    require(parsePeerKeys(serializePeerKeys(checked))==checked);
    require(parsePeerKeys("123:b\n123:b\ninvalid\r\n123:d\n")==PeerKeys{"123:b","123:d"});
    require(togglePeerKey(checked,"123:c",false)&&!containsPeerKey(checked,"123:c"));
    require(model.onlineSelection(checked)==PeerKeys{"123:b"}); // offline remains selected and is never substituted
    PeerKeys full;
    for(size_t i=0;i<maxSelectedPeers;++i)require(togglePeerKey(full,"123:"+std::to_string(i),true));
    require(!togglePeerKey(full,"123:overflow",true)&&parsePeerKeys(serializePeerKeys(full))==full);

    string actions;
    for (auto& item : ui::tray)
        ui::activate(item.action, [&]{ actions += 'o'; }, [&]{ actions += 's'; }, [&]{ actions += 'f'; }, [&]{ actions += 'r'; }, [&]{ actions += 'p'; }, [&]{ actions += 'q'; });
    require(actions == "osfrpq");
}

inline void testSendProgress(){
    Payload p;p.paths={TN_TEXT("a b.txt"),TN_TEXT("folder.zip")};
    ProgressBook book;int wakes=0;book.onChange([&](bool,bool){++wakes;});
    auto task=book.add(p);require(book.listing().queued==1&&task->snapshot().items==2);
    task->preparing();task->target(TN_TEXT("Fixture device"));
    OutgoingMatch observer("peer",task);
    auto initial=parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"old","PeerID":"peer","Name":"a%20b.txt","DeclaredSize":1000,"Sent":1000,"Finished":true}]})");
    require(initial&&initial->size()==1);observer.observe(initial);
    auto stamp=parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"clock","PeerID":"peer","Name":"file","DeclaredSize":1,"Sent":0,"Started":"2026-12-24T10:00:00.000+08:00"}]})");
    require(stamp&&stamp->front().started);
    auto since=*stamp->front().started;
    observer.start(1,{{TN_TEXT("a b.txt"),{}},{TN_TEXT("folder.zip"),{}}},since);
    observer.observe(parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"not-in-baseline","PeerID":"peer","Name":"a%20b.txt","DeclaredSize":1000,"Sent":700,"Started":"2026-12-24T01:59:59.999Z"}]})"));
    require(!task->snapshot().measured);
    observer.observe(parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"old","PeerID":"peer","Name":"a%20b.txt","DeclaredSize":1000,"Sent":1000,"Finished":true},{"ID":"other","PeerID":"wrong","Name":"a%20b.txt","DeclaredSize":1000,"Sent":999}]})"));
    require(!task->snapshot().measured);
    observer.observe(parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"new","PeerID":"peer","Name":"a%20b.txt","Started":"2026-12-24T10:00:01.001+08:00","DeclaredSize":1000,"Sent":500}]})"));
    auto v=task->snapshot();require(v.measured&&v.sent==500&&v.total==1000&&v.fraction()==0.5&&v.confirmed==0);
    observer.observe(parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"new","PeerID":"peer","Name":"a%20b.txt","Started":"2026-12-24T10:00:01.001+08:00","DeclaredSize":1000,"Sent":400}]})"));
    require(task->snapshot().sent==500);
    observer.observe(parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"new","PeerID":"peer","Name":"a%20b.txt","Started":"2026-12-24T10:00:01.001+08:00","DeclaredSize":1000,"Sent":1000,"Finished":true}]})"));
    require(task->snapshot().phase==SendPhase::Confirming&&!task->snapshot().terminal());
    observer.observe(parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"new","PeerID":"peer","Name":"a%20b.txt","Started":"2026-12-24T10:00:01.001+08:00","DeclaredSize":1000,"Sent":1000,"Finished":true},{"ID":"folder","PeerID":"peer","Name":"folder.zip","Started":"2026-12-24T02:00:03Z","DeclaredSize":-1,"Sent":4096}]})"));
    v=task->snapshot();require(v.current==2&&v.sent==4096&&!v.total&&!v.fraction()&&v.file==TN_TEXT("folder.zip"));
    observer.finish(2);require(task->snapshot().confirmed==2&&!task->snapshot().terminal());
    task->complete();require(task->snapshot().terminal()&&task->snapshot().fraction()==1.&&wakes>4);
    auto other=book.add(p);OutgoingMatch ambiguous("peer",other);ambiguous.observe(std::nullopt);
    ambiguous.start(1,{{TN_TEXT("a b.txt"),{}}},since);
    ambiguous.observe(parseOutgoingFiles(R"({"OutgoingFiles":[{"ID":"first","PeerID":"peer","Name":"a%20b.txt","Started":"2026-12-24T02:00:01Z","DeclaredSize":1000,"Sent":100},{"ID":"second","PeerID":"peer","Name":"a%20b.txt","Started":"2026-12-24T02:00:01Z","DeclaredSize":1000,"Sent":800}]})"));
    require(!other->snapshot().measured);other->fail(TN_TEXT("fixture failure"));
    require(other->snapshot().phase==SendPhase::Failed&&book.listing().failed);
    // HTTP headers and JSON notifications fragmented over the native pipe.
    string wire="HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n\r\n{\"Version\":\"fixture\"}\n{\"OutgoingFiles\":[]}\n";
    size_t offset=0,events=0;
    readOutgoingWatch([&](char* data,size_t size){
        auto n=std::min({size_t(7),size,wire.size()-offset});memcpy(data,wire.data()+offset,n);offset+=n;return n;
    },[&](auto records){++events;if(events==1)require(!records);else require(records&&records->empty());});
    require(events==2);

    // Real rate samples are monotonic, per file and independent of the total.
    auto speed=book.add(p);
    require(speed->preparing());
    speed->file(1,TN_TEXT("a b.txt"),{});
    auto now=SendProgress::Clock::now();
    speed->bytes(1,512,{},false,now-std::chrono::seconds(2));
    require(!speed->snapshot().speed);
    speed->bytes(1,2560,{},false,now-std::chrono::seconds(1));
    require(speed->snapshot().speed==2048&&sendSpeed(speed->snapshot())==TN_TEXT("2.0 KiB/s"));
    speed->bytes(1,2560,{},false,now);
    require(speed->snapshot().speed==0&&!speed->snapshot().fraction());
    speed->file(2,TN_TEXT("folder.zip"),{});
    require(!speed->snapshot().speed&&!speed->snapshot().measured);
    speed->bytes(2,100,{},false,now-std::chrono::seconds(5));
    speed->bytes(2,200,{},false,now-std::chrono::seconds(4));
    require(!speed->snapshot().speed); // stale measurements are not shown

    // Saturate at 2^64 before converting to uint64_t, including targets where
    // long double has the same precision as double (Windows ARM64).
    auto high=book.add(p);require(high->preparing());high->file(1,TN_TEXT("large.bin"),{});
    high->bytes(1,0,{},false,now-std::chrono::seconds(1));
    high->bytes(1,uint64_t(1)<<63,{},false,now);
    require(high->snapshot().speed==(uint64_t(1)<<63));
    auto saturated=book.add(p);require(saturated->preparing());saturated->file(1,TN_TEXT("large.bin"),{});
    saturated->bytes(1,0,{},false,now-std::chrono::milliseconds(200));
    saturated->bytes(1,UINT64_MAX,{},false,now);
    require(saturated->snapshot().speed==UINT64_MAX);

    // Cancel affects exactly the selected ID, including a task waiting in line.
    auto queued=book.add(p),next=book.add(p);
    Jobs jobs; rejects([&]{jobs.push(Job{p,{}});});
    jobs.push(Job{p,{{"peer",queued}}});jobs.push(Job{p,{{"peer",next}}});
    book.cancel(queued->snapshot().id);
    require(queued->snapshot().phase==SendPhase::Cancelled&&!queued->preparing());
    require(!Job{p,{{"peer",queued}}}.deliver()); // must not touch the network
    Job job;require(jobs.pop(job)&&job.recipients.size()==1&&job.recipients.front().progress==next);jobs.finish();require(jobs.empty());
    book.cancel(speed->snapshot().id);
    require(speed->snapshot().phase==SendPhase::Cancelling&&speed->cancelRequested()&&!next->cancelRequested());
    rejects([&]{speed->checkCancelled();});
    speed->bytes(2,900,{},false); // late watcher events must not undo cancellation
    require(speed->snapshot().phase==SendPhase::Cancelling);
    speed->fail({});require(speed->snapshot().phase==SendPhase::Cancelled&&!speed->snapshot().cancellable());
    book.cancel(speed->snapshot().id);require(speed->snapshot().terminal());
    next->complete();book.cancel(next->snapshot().id);
    require(next->snapshot().phase==SendPhase::Complete&&!next->cancelRequested());

    // Failure creating a later progress row must resolve all earlier rows.
    auto first=book.add(p);
    rejects([&]{makeRecipientJob(p,{"123:a","123:b"},[&](const Payload&,Recipient& r){
        if(r.key=="123:b")throw Error{};
        r.progress=first;
    });});
    require(first->snapshot().phase==SendPhase::Failed);

    // One batch reserves a single payload's bytes but one slot per target.
    auto cancelled=book.add(p),failed=book.add(p),sent=book.add(p);
    Job batch;batch.item=p;batch.recipients={{"123:a",cancelled},{"123:b",failed},{"123:c",sent}};
    require(batch.recipientCount()==3&&!batch.allCancelled());
    cancelled->requestCancel();
    jobs.push(std::move(batch));require(jobs.pop(batch)&&batch.recipientCount()==3);
    vector<string> visited;
    rejects([&]{batch.deliverRecipients([&](const string& key,const std::shared_ptr<SendProgress>& task){
        if(!task->preparing())return false;
        visited.push_back(key);
        if(key=="123:b"){task->fail(TN_TEXT("offline"));throw Error{};}
        task->complete();return true;
    });});
    require(visited==vector<string>{"123:b","123:c"}&&sent->snapshot().phase==SendPhase::Complete&&
        failed->snapshot().phase==SendPhase::Failed&&cancelled->snapshot().phase==SendPhase::Cancelled);
    jobs.finish();
    Job limit;limit.item=p;
    for(size_t i=0;i<maxSelectedPeers;++i)limit.recipients.push_back({"123:"+std::to_string(i),{}});
    jobs.push(std::move(limit));rejects([&]{jobs.push(Job{p,{{"123:extra",{}}}});});jobs.clear();
    auto a=book.add(p),b=book.add(p);Job both;both.item=p;both.recipients={{"123:a",a},{"123:b",b}};
    a->requestCancel();b->requestCancel();require(both.allCancelled()&&!both.deliver()); // no network
}

} // namespace tn::test
