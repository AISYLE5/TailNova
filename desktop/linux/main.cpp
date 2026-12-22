// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <cstdio>

namespace tn {
int runApplication(int argc, char** argv);
}

int main(int argc, char** argv) {
    if (argc > 1) {
        std::string_view first = argv[1];
        if (tn::command(argc, argv) == tn::Command::Check) {
            try {
                auto net = tn::status();
                auto adapter = tn::tailAdapter();
                bool ok = tn::connected(net, adapter);
                std::printf("Tailscale: %s\n", net.online ? "online" : "offline");
                std::printf("Tailscale IP: %s\n", net.pc.empty() ? "-" : net.pc.c_str());
                std::printf("Interface: %s\n", adapter.index ? adapter.ip.c_str() : "unavailable");
                std::printf("Sendable devices: %zu\n", net.peers.size());
                return ok ? 0 : 1;
            } catch (const std::exception& exc) {
                std::fprintf(stderr, "TailNova check failed: %s\n", exc.what());
                return 1;
            }
        }
        if (first == "--version") {
            std::puts("TailNova " TN_VERSION);
            return 0;
        }
        if (first == "--help" || first == "-h") {
            std::puts("TailNova - Tailscale clipboard and Taildrop companion\n"
                      "Usage: tailnova [--background | --send-clipboard | --send-files PATH... | --quit | --check | --version]");
            return 0;
        }
    }
    return tn::runApplication(argc, argv);
}
