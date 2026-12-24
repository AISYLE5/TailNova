// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "base.hpp"
#ifdef _WIN32
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

namespace tn {
constexpr size_t textLimit = 256 * 1024;
constexpr size_t imageLimit = 64 * 1024 * 1024;
constexpr size_t headerLimit = 8192;
constexpr size_t bodyLimit = 32 * 1024 * 1024;
constexpr unsigned short clipPort = 43821;
enum class ClipReceipt { Rejected, Written, Accepted };
inline constexpr char statusRequest[] =
    "GET /localapi/v0/status HTTP/1.0\r\nHost: local-tailscaled.sock\r\nConnection: close\r\n\r\n";

struct Peer {
    string key, ip;
    NativeString name;
    bool android = false;
};

struct ExitPeer {
    string id, ipv4, ipv6;
    NativeString name;
    bool online=false;
    string address() const { return ipv4.empty()?ipv6:ipv4; }
};

enum class NetworkSetting { ExitNode, ExitLAN, BypassRoutes, AcceptDNS, AdvertiseRoutes, AdvertiseExit, AcceptRoutes, ShieldsUp };
struct NetworkPrefs {
    bool acceptRoutes=false, shieldsUp=false, acceptDNS=false, exitLAN=false, advertiseExit=false;
    string exitID, exitIP, autoExit, routes;
    std::optional<string> bypassRoutes; // absent = unsupported core; empty = supported, no rules
    bool usingExit() const { return !exitID.empty() || !exitIP.empty() || !autoExit.empty(); }
    bool enabled(NetworkSetting s) const {
        switch(s){
        case NetworkSetting::ExitLAN:return exitLAN;
        case NetworkSetting::AcceptDNS:return acceptDNS;
        case NetworkSetting::AdvertiseExit:return advertiseExit;
        case NetworkSetting::AcceptRoutes:return acceptRoutes;
        case NetworkSetting::ShieldsUp:return shieldsUp;
        default:return false;
        }
    }
};

struct Network {
    string pc, identity, ipv6;
    vector<ExitPeer> exitNodes;
    std::optional<NetworkPrefs> prefs;
    bool online = false;
    vector<Peer> peers;
    string backend;
    bool hasAccount=false;
    bool official=false; // Backend selected for this status snapshot
    string coreVersion, accountEmail;
    bool driveCapsKnown=false, driveAccess=false, driveShare=false;

    const Peer* unique(const string& value, string Peer::*field) const {
        const Peer* found = nullptr;
        for (const auto& peer : peers) {
            if (peer.*field != value) continue;
            if (found) return nullptr;
            found = &peer;
        }
        return found;
    }
    const Peer* byAddress(const string& ip) const { return unique(ip, &Peer::ip); }
    const Peer* find(const string& key) const { return unique(key, &Peer::key); }
};

struct Adapter {
    string ip;
    uint32_t index = 0;
    bool operator==(const Adapter&) const = default;
};

constexpr bool tailnetAddress(uint32_t host) { return (host >> 22) == 0x191; } // 100.64.0.0/10
inline bool connected(const Network& net, const Adapter& local) {
    return net.online && local.index && local.ip == net.pc;
}
inline bool parseIp(const string& ip, in_addr& result) {
    return ip.size() <= 15 && ip.find('\0') == string::npos && inet_pton(AF_INET, ip.c_str(), &result) == 1;
}
inline bool validIp(const string& ip) {
    in_addr result{};
    return parseIp(ip, result);
}
bool validPeerKey(string_view key);
Network parseStatus(string_view json);
string decodeLocalBody(string response);
Network decodeLocalStatus(string response);
NetworkPrefs parseNetworkPrefs(string_view json);
NetworkPrefs localNetworkPrefs(bool official, Deadline until);
string localRequest(bool official, string_view request, Deadline until);
string localRequest(bool official,string_view request,Deadline until,unsigned expected);
Network localStatus(Deadline until);
string normalizeSubnetRoutes(string_view value);
string normalizeBypassRoutes(string_view value);
string networkSetArgument(const Network& net, NetworkSetting setting, const string& value);
Network editNetwork(bool official,const string& identity,NetworkSetting setting,const string& value);
void runNetworkSet(bool official,const string& identity,const string& flag);
Network status(Deadline until = 0);
Adapter tailAdapter();
class SendProgress;
bool sendText(const string& key, const string& text,SendProgress* progress=nullptr);
struct Payload {
    PathList paths;
    string text, png;
#ifdef _WIN32
    std::shared_ptr<void> bitmap;
    size_t pixels = 0;
#endif
    size_t bytes() const {
        size_t total = text.size() + png.size();
#ifdef _WIN32
        total += pixels * 4;
#endif
        for (const auto& path : paths)
            total += sizeof(NativeString) + sizeof(NativeString::value_type) * path.size();
        return total;
    }
};
bool sendFiles(const Payload&, const string& key,std::shared_ptr<SendProgress> progress={});
} // namespace tn
