// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <algorithm>
#include <iterator>
#include "fixture.hpp"
#include "../../../desktop/common/workspace.hpp"
#include "../../../desktop/common/clipboard.hpp"
#include "../../../desktop/common/network.hpp"

namespace tn::test {
inline void testNetworkControls() {
    using C = ui::Control;
    ui::Devices state;
    require(!state.canChange(C::AcceptDNS));
    state.signedIn = true;
    state.identity = "42:pc";
    state.prefs = NetworkPrefs{};
    require(!state.canChange(C::ExitLAN) && state.canChange(C::ExitNode) && state.canChange(C::AdvertiseExit));
    require(!state.canChange(C::BypassRoutes));
    require(!state.canChange(C::SSH)&&!state.canChange(C::WebClient));
    state.sshSupported=true;state.webClientSupported=true;
    require(state.canChange(C::SSH)&&state.canChange(C::WebClient));
    state.prefs->bypassRoutes = "";
    require(state.canChange(C::BypassRoutes));
    state.prefs->exitID = "peer";
    require(state.canChange(C::ExitLAN) && !state.canChange(C::AdvertiseExit));
    state.prefs->exitID.clear();
    state.prefs->advertiseExit = true;
    require(!state.canChange(C::ExitNode) && state.canChange(C::AdvertiseExit));
    ui::NetworkFeedback edit;
    edit.begin(NetworkSetting::AcceptDNS, state.identity);
    auto pending = edit.detail(state, C::AcceptDNS);
    require(edit.matches(state, C::AcceptDNS) && !edit.matches(state, C::ShieldsUp));
    edit.complete(false);
    require(edit.failed && edit.detail(state, C::AcceptDNS) != pending && !state.prefs->acceptDNS);
    state.identity = "43:other";
    require(!edit.matches(state, C::AcceptDNS) &&
            edit.detail(state, C::AcceptDNS) == state.networkHint(C::AcceptDNS));
    edit.complete(true);
    require(!edit.target && !edit.failed);
    edit.begin(NetworkSetting::AcceptDNS, state.identity);
    edit.complete(false, TN_TEXT("fixture failure"));
    require(edit.detail(state, C::AcceptDNS) == TN_TEXT("fixture failure"));
    edit.begin(NetworkSetting::ShieldsUp, state.identity);
    require(!edit.failed && edit.reason.empty() && !edit.matches(state, C::AcceptDNS));
}

inline void testRecoveryAdvice() {
#ifdef _WIN32
    constexpr NativeView stop = TN_TEXT("Stop-Service -Name Tailscale"),
                         start = TN_TEXT("Start-Service -Name TailNovaCore");
#else
    constexpr NativeView stop = TN_TEXT("sudo systemctl stop tailscaled.service"),
                         start = TN_TEXT("sudo systemctl start tailnova-core.service");
#endif
    require(stop == ui::stopOfficialCommand && start == ui::startCoreCommand);
    auto conflict = ui::conflictMessage();
    require(conflict.starts_with(ui::conflictWarning.get()) && conflict.find(start) != NativeView::npos &&
            conflict.find(stop) < conflict.find(start));
    for (NativeView advice : {ui::conflictAdvice.zh, ui::conflictAdvice.en})
        require(advice.find(start) != NativeView::npos && advice.find(stop) < advice.find(start));
    for (NativeView advice : {ui::coreStartAdvice.zh, ui::coreStartAdvice.en})
        require(advice.find(start) != NativeView::npos && advice.find(stop) == NativeView::npos);
    require(NativeView(ui::share::webdavAddress) == TN_TEXT("http://100.100.100.100:8080/"));
    for (auto label : {ui::copyStopCommand, ui::copyStartCommand, ui::share::webdavCopied, ui::share::stopHint})
        require(*label.zh && *label.en);
}
inline void testAccountDisplay() {
    auto fresh = ui::Devices::from(parseStatus(R"({"TailNovaProtocol":1,"BackendState":"NeedsLogin","Version":"1.106.6-test-build"})"));
    require(fresh.coreVersion == TN_TEXT("1.106.6") && *ui::appVersion());

    // Fixture-only addresses. Self.UserID is the only valid lookup key, even
    // when a different profile appears first or before the Self object.
    string self =
        R"("TailNovaProtocol":1,"BackendState":"Running","Self":{"ID":"me","UserID":42,"Online":true,"TailscaleIPs":["100.64.0.10"]})";
    string users = R"("User":{"99":{"LoginName":"someone@example.test"},"42":{"LoginName":"me@example.test"}})";
    for (auto json : {"{" + users + "," + self + "}", "{" + self + "," + users + "}"}) {
        auto d = ui::Devices::from(parseStatus(json));
        require(d.signedIn && d.accountEmail == TN_TEXT("me@example.test") &&
                NativeView(d.accountLabel()) == d.accountEmail);
    }
    require(ui::Devices::from(parseStatus("{" + self + R"(,"User":{"99":{"LoginName":"someone@example.test"}}})"))
                .accountEmail.empty());
    require(ui::Devices::from(parseStatus("{" + self + R"(,"User":{"42":{"LoginName":"non-email"}}})"))
                .accountEmail.empty());
    require(ui::Devices::from(parseStatus("{" + users + R"(,"TailNovaProtocol":1,"BackendState":"NeedsLogin"})")).accountEmail.empty());
}
inline void testDesktopActions() {
    require(defaultShortcut.label() == "Ctrl+Shift+Space");
    require(Shortcut{Shortcut::Alt | Shortcut::Shift, "k"}.label() == "Alt+Shift+K");
    require(validPeerKey("123:node-a") && !validPeerKey("0:id") && !validPeerKey("123:bad:key"));
    require(validText("hello 🌐") && !validText(string("a\0b", 3)) && !validText("\xff"));
    require(!validPng(string(50, 'x')));
    NativeString app = title, files = TN_TEXT("--send-files"), path = TN_TEXT("中文.txt");
    NativeChar *args[] = {app.data(), files.data(), path.data()};
    require(command(1, args) == Command::Window && command(2, args) == Command::Unknown &&
            command(3, args) == Command::SendFiles);
    string actions;
    for (auto &item : ui::tray)
        ui::activate(
            item.action, [&] { actions += 'o'; }, [&] { actions += 's'; }, [&] { actions += 'f'; },
            [&] { actions += 'r'; }, [&] { actions += 'p'; }, [&] { actions += 'q'; });
    require(actions == "osfrpq");
}
inline void testRecipientSelection() {
    ui::Devices model;
    require(model.busy() && !model.available() && !model.onlineChoice(0,true));
    Network net;
    net.pc = "100.64.0.1";
    net.hasAccount = true;net.identity="123:self";net.protocol=tailnovaProtocol;net.session=string(32,'a');
    net.peers.push_back({"123:b", "100.64.0.2", TN_TEXT("Desktop"),false,true,true});
    net.peers.push_back({"123:c", "100.64.0.3", TN_TEXT("Phone"), true,true,true});
    net.offlinePeers.push_back({"123:d", "100.64.0.4", TN_TEXT("Offline laptop"),false,true,true});
    model = ui::Devices::from(net);
    require(!model.available() && !model.count() && model.totalCount() == 3);
    net.online = true;
    model = ui::Devices::from(std::move(net));
    require(model.available() && model.count() == 2 && model.totalCount() == 3);
    require(!model.device(-1) && model.device(0)->online && !model.device(2)->online);
    require(!model.onlineChoice(2,true) && !model.onlineChoice(-1,true));
    auto choice=model.onlineChoice(0,true);
    require(choice&&*choice == "123:b" &&
            NativeView(model.devices[0].label) == TN_TEXT("Desktop · 100.64.0.2"));
    PeerKeys checked;
    require(togglePeerKey(checked, "123:b", true) && togglePeerKey(checked, "123:c", true) &&
            togglePeerKey(checked, "123:d", true));
    require(!togglePeerKey(checked, "123:b", true) && !togglePeerKey(checked, "0:bad", true));
    require(containsPeerKey(checked, "123:d") && model.onlineSelection(checked) == PeerKeys{"123:b", "123:c"});
    require(parsePeerKeys(serializePeerKeys(checked)) == checked);
    require(parsePeerKeys("123:b\n123:b\ninvalid\r\n123:d\n") == PeerKeys{"123:b", "123:d"});
    require(togglePeerKey(checked, "123:c", false) && !containsPeerKey(checked, "123:c"));
    require(model.onlineSelection(checked) ==
            PeerKeys{"123:b"}); // offline remains selected and is never substituted
    PeerKeys full;
    for (size_t i = 0; i < maxSelectedPeers; ++i)
        require(togglePeerKey(full, "123:" + std::to_string(i), true));
    require(!togglePeerKey(full, "123:overflow", true) && parsePeerKeys(serializePeerKeys(full)) == full);
}
inline void testPeerCapabilityLabels(){
    auto original=chinese;
    Finally restore{[&]{chinese=original;}};
    ui::Device device;
    device.online=true;device.file=true;
    device.label=TN_TEXT("Fixture · 100.64.0.2");
    const std::pair<const char*,ui::Label> textReasons[]={
        {"unsupported-protocol",{TN_TEXT("对端核心协议不兼容"),TN_TEXT("peer core protocol mismatch")}},
        {"identity",{TN_TEXT("身份不可用"),TN_TEXT("identity unavailable")}},
        {"stopped",{TN_TEXT("核心未运行"),TN_TEXT("core not running")}},
        {"offline",{TN_TEXT("离线"),TN_TEXT("offline")}},
        {"tagged",{TN_TEXT("标签设备"),TN_TEXT("tagged device")}},
        {"other-account",{TN_TEXT("不同账号"),TN_TEXT("different account")}},
        {"unsupported-os",{TN_TEXT("系统不支持"),TN_TEXT("unsupported OS")}},
        {"no-ipv4",{TN_TEXT("无可用 IPv4 地址"),TN_TEXT("no usable IPv4 address")}},
        {"ready",{TN_TEXT("不可用"),TN_TEXT("unavailable")}},
        {"unknown",{TN_TEXT("不可用"),TN_TEXT("unavailable")}},
    };
    const ui::Label fileReasons[]={
        {TN_TEXT("不可用"),TN_TEXT("unavailable")},
        {TN_TEXT("不可用"),TN_TEXT("unavailable")},
        {TN_TEXT("网络状态不可用"),TN_TEXT("network state unavailable")},
        {TN_TEXT("核心未运行"),TN_TEXT("core not running")},
        {TN_TEXT("策略不允许"),TN_TEXT("policy disallows transfer")},
        {TN_TEXT("离线"),TN_TEXT("offline")},
        {TN_TEXT("身份不可用"),TN_TEXT("identity unavailable")},
        {TN_TEXT("系统不支持"),TN_TEXT("unsupported OS")},
        {TN_TEXT("接收接口不可用"),TN_TEXT("peer API unavailable")},
        {TN_TEXT("不同账号"),TN_TEXT("different account")},
    };
    for(bool zh:{true,false}){
        chinese=zh;device.online=device.file=true;device.text=false;
        for(const auto& [reason,label]:textReasons){
            device.textReason=reason;
            require(device.capabilityLabel()==NativeString(tr(TN_TEXT("仅文件 · 文本："),TN_TEXT("Files only · Text: ")))+label.get());
            require(device.fullLabel()==device.label+TN_TEXT(" · ")+device.capabilityLabel());
        }
        device.file=false;device.text=true;
        for(int i=0;i<int(std::size(fileReasons));++i){
            device.taildropTarget=i;
            require(device.capabilityLabel()==NativeString(tr(TN_TEXT("仅文本 · 文件："),TN_TEXT("Text only · Files: ")))+fileReasons[i].get());
        }
        device.text=false;device.taildropTarget=4;device.textReason="unsupported-protocol";
        require(NativeString(device.presence())==tr(TN_TEXT("在线 · 不可接收"),TN_TEXT("Online · Cannot receive")));
        require(device.capabilityLabel()==tr(TN_TEXT("不可接收 · 文件：策略不允许 · 文本：对端核心协议不兼容"),
                                             TN_TEXT("Cannot receive · Files: policy disallows transfer · Text: peer core protocol mismatch")));
        device.file=device.text=true;
        require(NativeString(device.presence())==ui::onlineLabel.get());
        require(device.capabilityLabel()==tr(TN_TEXT("文件 · 文本"),TN_TEXT("Files · text")));
        device.online=false;
        require(NativeString(device.presence())==ui::offlineLabel.get());
        require(device.capabilityLabel()==ui::offlineLabel.get());
    }
}
inline void testDesktopUi() {
    testNetworkControls();
    testRecoveryAdvice();
    testAccountDisplay();
    testDesktopActions();
    testRecipientSelection();
    testPeerCapabilityLabels();
}
} // namespace tn::test
