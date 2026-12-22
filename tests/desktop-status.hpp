// SPDX-License-Identifier: BSD-3-Clause
void testLocalStatus() {
    TransferOutput output;
    output.consume("no failure FA");
    require(!output.failed);
    output.consume("iLeD");
    require(output.failed);
    const string body =
        R"({"BackendState":"Running","Self":{"ID":"pc","UserID":123,"Online":true,"TailscaleIPs":["100.64.0.1"]}})";
    const string header = "HTTP/1.0 200 OK\r\n";
    require(decodeLocalStatus(header + "\r\n" + body).identity == "123:pc");
    require(decodeLocalStatus("HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) +
                              "\r\n\r\n" + body).online);
    rejects([&] { decodeLocalStatus("HTTP/1.0 403 Forbidden\r\n\r\n" + body); });
    rejects([&] { decodeLocalStatus(header + "Transfer-Encoding: chunked\r\n\r\n" + body); });
    rejects([&] { decodeLocalStatus(header + "Content-Length: 4\r\n\r\n" + body); });
    rejects([&] { decodeLocalStatus(header + "Content-Length: " + std::to_string(body.size()) +
                                    "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body); });
    rejects([&] { decodeLocalStatus(header + "\r\n" + body.substr(0, body.size() - 1)); });
    rejects([&] { decodeLocalStatus(header + string(8192, 'a') + "\r\n\r\n" + body); });
    rejects([&] { decodeLocalStatus(header + "\r\n"); });
    rejects([] { status(nowMs() - 1); });
}

void testPeerStatus() {
    const string json = R"({
        "BackendState":"Running",
        "Self":{"ID":"pc","Online":true,"UserID":9007199254740993,"TailscaleIPs":["100.64.0.1"]},
        "Peer":{
            "a":{"ID":"a","HostName":"test\u673a","UserID":9007199254740993,"OS":"android","Online":true,"TailscaleIPs":["::1","100.64.0.2"]},
            "b":{"ID":"b","UserID":9007199254740992,"OS":"android","Online":true,"TailscaleIPs":["100.64.0.3"]},
            "c":{"ID":"c","UserID":9007199254740993,"OS":"android","Online":false,"TailscaleIPs":["100.64.0.4"]},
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
    rejects([] { parseStatus(R"({"Self":{"UserID":123,"TailscaleIPs":["100.64.0.1"]}})"); });
    rejects([] { parseStatus(R"({"BackendState":"Running","Self":{"ID":"pc","UserID":"123","Online":true,"TailscaleIPs":["100.64.0.1"]}})"); });
}

void testDesktopUi() {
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
    require(model.busy() && !model.available() && !model.choice(0, false));
    Network net;
    net.pc = "100.64.0.1";
    net.peers.push_back({"123:b", "100.64.0.2", TN_TEXT("Desktop")});
    model = ui::Devices::from(net);
    require(!model.available() && !model.count());
    net.online = true;
    model = ui::Devices::from(std::move(net));
    int prompts = 0, submissions = 0;
    auto send = [&] {
        model.sendClipboard([&](const string& key) { require(key == "123:b"); ++submissions; },
                            [&] { ++prompts; });
    };
    model.select("123:missing");
    send();
    require(prompts == 1 && !submissions);
    require(model.available() && !model.destination() && model.selected == 2);
    require(model.rows(false) == 3 && model.rows(true) == 1 && model.count() == 1);
    require(!model.choice(2, false) && !model.choice(1, true) && !model.choice(-1, true));
    require(*model.choice(0, true) == "123:b" && model.selected == 2);
    require(NativeView(model.label(0, true)) == TN_TEXT("Desktop · 100.64.0.2"));
    model.select(*model.choice(1, false));
    require(model.destination() && model.selected == 1 && model.rows(false) == 2);
    send();
    require(prompts == 1 && submissions == 1);
    model.select(*model.choice(0, false));
    send();
    require(prompts == 2 && submissions == 1);
    require(!model.selected && !model.destination());

    string actions;
    for (auto& item : ui::tray)
        ui::activate(item.action, [&]{ actions += 'o'; }, [&]{ actions += 's'; }, [&]{ actions += 'q'; });
    require(actions == "osq");
}
