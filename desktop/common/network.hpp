// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "base.hpp"
#ifdef _WIN32
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

namespace tn {
constexpr int tailnovaProtocol = 1;
constexpr size_t textLimit = 256 * 1024;
constexpr size_t imageLimit = 64 * 1024 * 1024;
constexpr size_t headerLimit = 8192;
constexpr size_t bodyLimit = 32 * 1024 * 1024;
constexpr unsigned short clipPort = 43821;
enum class ClipReceipt { Rejected, Written, Accepted };


struct Peer {
    string key, ip;
    NativeString name;
    bool android = false;
    bool file=false,text=false;
    int taildropTarget=0;
    string textReason;
};

struct ExitPeer {
    string id, ipv4, ipv6;
    NativeString name;
    bool online=false;
    string address() const { return ipv4.empty()?ipv6:ipv4; }
    bool operator==(const ExitPeer&)const=default;
};

enum class NetworkSetting { ExitNode, ExitLAN, BypassRoutes, AcceptDNS, AdvertiseRoutes, AdvertiseExit, AcceptRoutes, ShieldsUp, SSH, WebClient };
struct BypassLink {string name,address,network;bool operator==(const BypassLink&)const=default;};
struct NetworkPrefs {
    vector<BypassLink> links;
    bool acceptRoutes=false, shieldsUp=false, acceptDNS=false, exitLAN=false, advertiseExit=false, runSSH=false, runWebClient=false;
    string exitID, exitIP, autoExit, routes;
    std::optional<string> bypassRoutes; // absent = unsupported core; empty = supported, no rules
    bool operator==(const NetworkPrefs&)const=default;
    bool usingExit() const { return !exitID.empty() || !exitIP.empty() || !autoExit.empty(); }
    bool enabled(NetworkSetting s) const {
        switch(s){
        case NetworkSetting::ExitLAN:return exitLAN;
        case NetworkSetting::AcceptDNS:return acceptDNS;
        case NetworkSetting::AdvertiseExit:return advertiseExit;
        case NetworkSetting::AcceptRoutes:return acceptRoutes;
        case NetworkSetting::ShieldsUp:return shieldsUp;
        case NetworkSetting::SSH:return runSSH;
        case NetworkSetting::WebClient:return runWebClient;
        default:return false;
        }
    }
};

struct Network {
    string pc, identity, ipv6,session;
    int protocol=0;
    vector<string> bypassStates;
    string bypassSnapshot;
    vector<ExitPeer> exitNodes;
    std::optional<NetworkPrefs> prefs;
    bool online = false,textReady=false;
    vector<Peer> peers; // online display peers; authorization is capability-specific
    vector<Peer> offlinePeers; // display only; never used for transport authorization
    string backend;
    bool hasAccount=false;
    string coreVersion, accountEmail;
    bool driveCapsKnown=false, driveAccess=false, driveShare=false;
    bool sshSupported=false, webClientSupported=false;

    const Peer* unique(const string& value, string Peer::*field) const {
        const Peer* found = nullptr;
        for (const auto& peer : peers) {
            if (peer.*field != value) continue;
            if (found) return nullptr;
            found = &peer;
        }
        return found;
    }
    const Peer* byAddress(const string& ip) const { auto p=unique(ip,&Peer::ip);return textReady&&p&&p->text?p:nullptr; }
    const Peer* find(const string& key) const { auto p=unique(key,&Peer::key);return textReady&&p&&p->text?p:nullptr; }
    const Peer* findFile(const string& key) const { auto p=unique(key,&Peer::key);return online&&p&&p->file?p:nullptr; }
    // For failure reporting only. Neither endpoint selection nor trust checks
    // use this display-only lookup.
    const Peer* offlineDisplayPeer(const string& key) const {
        const Peer* match=nullptr;
        for(const auto& peer:offlinePeers)if(peer.key==key){
            if(match)return nullptr;
            match=&peer;
        }
        return match;
    }
};

struct Adapter {
    string ip;
    uint32_t index = 0;
    bool operator==(const Adapter&) const = default;
};

constexpr bool tailnetAddress(uint32_t host) { return (host >> 22) == 0x191; } // 100.64.0.0/10
inline bool connected(const Network& net, const Adapter& local) {
    return net.textReady && local.index && local.ip == net.pc;
}
inline bool parseIp(const string& ip, in_addr& result) {
    return ip.size() <= 15 && ip.find('\0') == string::npos && inet_pton(AF_INET, ip.c_str(), &result) == 1;
}
inline bool validIp(const string& ip) {
    in_addr result{};
    return parseIp(ip, result);
}
bool validPeerKey(string_view key);
inline bool validHexID(string_view s,size_t length){return s.size()==length&&s.find_first_not_of("0123456789abcdef")==s.npos;}
inline bool validSession(string_view s){return validHexID(s,32);}
inline bool validInboxID(string_view s){return validHexID(s,64);}
// Persist only validated stable owner/node IDs, never addresses or display names.
using PeerKeys=vector<string>;
// The saved device switches are independent of how a send is initiated.
enum class SendMode { ChooseEachTime, Checked };
inline constexpr size_t maxSelectedPeers=32;
inline constexpr size_t maxFileItems=2048,maxPathBytes=2*1024*1024;
bool containsPeerKey(const PeerKeys&,string_view key);
bool togglePeerKey(PeerKeys&,const string& key,bool checked);
PeerKeys parsePeerKeys(string_view text);
string serializePeerKeys(const PeerKeys& keys);
Network parseStatus(string_view json);
NetworkPrefs parseNetworkPrefs(string_view json);
vector<BypassLink> localBypassLinks();
string localRequest(string_view request, Deadline until);
string localRequest(string_view request,Deadline until,unsigned expected);
Network localStatus(Deadline until,bool peers=true,bool prefs=false);
Network peerStatus(const string& selector,bool byIP,Deadline until);
string normalizeSubnetRoutes(string_view value);
string normalizeBypassRoutes(string_view value);
string networkSetArgument(const Network& net, NetworkSetting setting, const string& value);
Network editNetwork(const string& identity,NetworkSetting setting,const string& value,const std::optional<string>& expected,const string& session);
void runBoundLogout(const string& account,const string& session);
void runBoundPreference(const string& account,const string& session,const string& key,const string& value);
string preferenceBody(const string& account,const string& session,const string& key,const string& value);
void runNetworkSet(const string& identity,const string& flag);
Network status(Deadline until = 0,bool peers=true,bool prefs=false);
inline Network identityStatus(Deadline until=0){return status(until,false,false);}
Adapter tailAdapter();
class SendProgress;
bool sendText(const string& key, const string& text,SendProgress* progress=nullptr,const string& identity={},const string& session={});
struct Payload {
    PathList paths;
    string text, png;
#ifdef _WIN32
    std::shared_ptr<void> bitmap;
    size_t pixels = 0;
    bool validatedImage=false;
#endif
    bool isText() const {
#ifdef _WIN32
        if(bitmap)return false;
#endif
        return !text.empty()&&paths.empty()&&png.empty();
    }
    bool validPaths()const{
        if(paths.size()>maxFileItems)return false;
        size_t size=0;for(auto& path:paths){if(path.empty()||path.size()>(maxPathBytes-size)/sizeof(NativeString::value_type))return false;size+=path.size()*sizeof(NativeString::value_type);}
        return true;
    }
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
} // namespace tn
