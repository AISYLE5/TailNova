// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <algorithm>
#include <charconv>

namespace tn {
namespace {
void appendUtf8(string& out, uint32_t cp) {
    if (cp <= 0x7f) {
        out.push_back(char(cp));
    } else if (cp <= 0x7ff) {
        out.push_back(char(0xc0 | (cp >> 6)));
        out.push_back(char(0x80 | (cp & 0x3f)));
    } else if (cp <= 0xffff) {
        out.push_back(char(0xe0 | (cp >> 12)));
        out.push_back(char(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back(char(0x80 | (cp & 0x3f)));
    } else {
        out.push_back(char(0xf0 | (cp >> 18)));
        out.push_back(char(0x80 | ((cp >> 12) & 0x3f)));
        out.push_back(char(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back(char(0x80 | (cp & 0x3f)));
    }
}

uint32_t hex4(string_view s, size_t pos) {
    require(pos + 4 <= s.size());
    uint32_t value = 0;
    for (size_t i = pos; i < pos + 4; ++i) {
        char ch = s[i];
        uint32_t digit;
        if (ch >= '0' && ch <= '9') digit = uint32_t(ch - '0');
        else if (ch >= 'a' && ch <= 'f') digit = uint32_t(ch - 'a' + 10);
        else if (ch >= 'A' && ch <= 'F') digit = uint32_t(ch - 'A' + 10);
        else throw Error{TN_TEXT("Tailscale 状态数据无效。")};
        value = value * 16 + digit;
    }
    return value;
}

// Walk only the fields TailNova needs. UserID stays decimal text so large IDs
// are never rounded through a floating-point JSON number.
struct Reader {
    string_view s;
    size_t p = 0;

    char peek() {
        p = s.find_first_not_of(" \t\r\n", p);
        require(p != string::npos, TN_TEXT("Tailscale 状态数据无效。"));
        return s[p];
    }

    bool take(char ch) {
        if (peek() != ch) return false;
        ++p;
        return true;
    }

    string str() {
        require(take('"'), TN_TEXT("Tailscale 状态数据无效。"));
        string value;
        while (true) {
            auto end = s.find_first_of("\\\"", p);
            require(end != string::npos, TN_TEXT("Tailscale 状态数据无效。"));
            value.append(s, p, end - p);
            p = end + 1;
            if (s[end] == '"') break;
            require(p < s.size(), TN_TEXT("Tailscale 状态数据无效。"));
            char esc = s[p++];
            if (esc == 'u') {
                require(p + 4 <= s.size(), TN_TEXT("Tailscale 状态数据无效。"));
                uint32_t cp = hex4(s, p);
                p += 4;
                if (cp >= 0xd800 && cp <= 0xdbff) {
                    require(p + 6 <= s.size() && s[p] == '\\' && s[p + 1] == 'u', TN_TEXT("Tailscale 状态数据无效。"));
                    uint32_t low = hex4(s, p + 2);
                    require(low >= 0xdc00 && low <= 0xdfff, TN_TEXT("Tailscale 状态数据无效。"));
                    p += 6;
                    cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                } else {
                    require(!(cp >= 0xdc00 && cp <= 0xdfff), TN_TEXT("Tailscale 状态数据无效。"));
                }
                appendUtf8(value, cp);
            } else {
                auto index = string_view("\"\\/bfnrt").find(esc);
                require(index != string_view::npos, TN_TEXT("Tailscale 状态数据无效。"));
                static constexpr char decoded[] = "\"\\/\b\f\n\r\t";
                value.push_back(decoded[index]);
            }
        }
        return value;
    }

    string primitive() {
        peek();
        size_t begin = p;
        p = s.find_first_of(",]} \t\n\r", p);
        require(p != string::npos && p > begin, TN_TEXT("Tailscale 状态数据无效。"));
        return string(s.substr(begin, p - begin));
    }

    template <class F>
    void object(F read) {
        require(take('{'), TN_TEXT("Tailscale 状态数据无效。"));
        if (take('}')) return;
        do {
            string name = str();
            require(take(':'), TN_TEXT("Tailscale 状态数据无效。"));
            read(name);
        } while (take(','));
        require(take('}'), TN_TEXT("Tailscale 状态数据无效。"));
    }

    void skip(int depth = 0) {
        require(depth < 64, TN_TEXT("Tailscale 状态数据无效。"));
        if (peek() == '{') {
            object([&](const string&) { skip(depth + 1); });
        } else if (take('[')) {
            if (take(']')) return;
            do {
                skip(depth + 1);
            } while (take(','));
            require(take(']'), TN_TEXT("Tailscale 状态数据无效。"));
        } else if (peek() == '"') {
            str();
        } else {
            primitive();
        }
    }
};

bool validUser(string_view id) {
    return !id.empty() && id.size() <= 20 && id.front() != '0' &&
           id.find_first_not_of("0123456789") == string_view::npos;
}

bool validNodeId(string_view id) {
    if (id.empty() || id.size() > 96) return false;
    return id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") ==
           string::npos;
}

string firstIpv4(Reader& r) {
    string ip;
    require(r.take('['), TN_TEXT("Tailscale 状态数据无效。"));
    if (r.take(']')) return ip;
    do {
        auto addr = r.str();
        if (ip.empty() && validIp(addr)) ip = addr;
    } while (r.take(','));
    require(r.take(']'), TN_TEXT("Tailscale 状态数据无效。"));
    return ip;
}

bool equalAscii(string_view a, string_view b) {
    auto lower = [](char ch) { return ch >= 'A' && ch <= 'Z' ? char(ch + 32) : ch; };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [&](char x, char y) { return lower(x) == lower(y); });
}

struct Node {
    string id, user, os, ip, name;
    bool online = false, tagged = false;

    bool capsKnown=false, driveAccess=false, driveShare=false;
    explicit Node(Reader& r, bool self=false) {
        r.object([&](const string& key) {
            if (key == "ID") id = r.str();
            else if (key == "HostName") name = r.str();
            else if (key == "OS") os = r.str();
            else if (key == "Online") online = r.primitive() == "true";
            else if (self && key == "CapMap" && r.peek()=='{') {
                capsKnown=true;
                r.object([&](const string& cap) {
                    if (cap=="drive:access") driveAccess=true;
                    if (cap=="drive:share") driveShare=true;
                    r.skip();
                });
            } else if (key == "Tags" && r.peek() == '[') {
                r.take('[');
                if (!r.take(']')) {
                    tagged = true;
                    do {
                        r.skip();
                    } while (r.take(','));
                    require(r.take(']'), TN_TEXT("Tailscale 状态数据无效。"));
                }
            } else if (key == "UserID") {
                user = r.primitive();
                if (!validUser(user)) user.clear();
            } else if (key == "TailscaleIPs" && r.peek() == '[') {
                ip = firstIpv4(r);
            } else {
                r.skip();
            }
        });
    }
};
} // namespace

bool validPeerKey(string_view key) {
    auto colon = key.find(':');
    return colon != string_view::npos && validUser(key.substr(0, colon)) && validNodeId(key.substr(colon + 1));
}

Network parseStatus(string_view s) {
    require(!s.empty() && validUtf8(s));
    Reader r{s};
    string owner;
    string_view profiles;
    bool selfTagged=false;
    Network net;
    bool running = false, haveNodeKey = false;
    vector<Node> peers;
    r.object([&](const string& field) {
        if (field == "Version" && r.peek()=='"') {
            auto version=r.str();
            // LocalAPI may append its build fingerprint. Display only the numeric
            // release; never show the bundled seed as if it were the running core.
            auto n=version.find_first_not_of("0123456789.");
            auto prefix=version.substr(0,n);
            if(!prefix.empty() && prefix.size()<=32 && prefix.front()!='.' && prefix.back()!='.' &&
               prefix.find("..")==string::npos && std::count(prefix.begin(),prefix.end(),'.')==2)
                net.coreVersion=prefix;
        } else if (field == "BackendState") {
            net.backend = r.str();
            running = net.backend == "Running";
        } else if (field == "HaveNodeKey") {
            haveNodeKey = r.primitive() == "true";
        } else if (field == "Self" && r.peek() == '{') {
            Node me(r, true);
            if (!validNodeId(me.id) || me.user.empty() || me.ip.empty()) return;
            net.online = me.online && !me.tagged;
            net.pc = me.ip;
            net.driveCapsKnown=me.capsKnown; net.driveAccess=me.driveAccess; net.driveShare=me.driveShare;
            owner = me.user;
            selfTagged = me.tagged;
            net.identity = owner + ":" + me.id;
        } else if (field == "User" && r.peek()=='{') {
            // The profile map can precede Self. Inspect only our own LoginName
            // after the owning ID is known; do not retain other account profiles.
            auto start=r.p; r.skip(); profiles=s.substr(start,r.p-start);
        } else if (field == "Peer" && r.peek() == '{') {
            r.object([&](const string&) { peers.emplace_back(r); });
        } else {
            r.skip();
        }
    });
    require(s.find_first_not_of(" \t\r\n", r.p) == string::npos, TN_TEXT("Tailscale 状态数据无效。"));
    if(!selfTagged && !owner.empty() && !profiles.empty() && net.backend!="NeedsLogin"){
        Reader users{profiles};
        users.object([&](const string& id){
            if(id!=owner || users.peek()!='{'){users.skip();return;}
            users.object([&](const string& field){
                if(field!="LoginName" || users.peek()!='"'){users.skip();return;}
                auto value=users.str();
                auto at=value.find('@');
                if(value.size()<=320 && at!=string::npos && at>0 && at+1<value.size() &&
                   value.find('@',at+1)==string::npos &&
                   std::none_of(value.begin(),value.end(),[](unsigned char c){return c<=32 || c==127;}))
                    net.accountEmail=std::move(value);
            });
        });
    }
    // A healthy, freshly installed core has no Self ID or address yet.
    if (!running && (net.backend=="NeedsLogin" || net.backend=="NoState" ||
        net.backend=="Starting" || net.backend=="NeedsMachineAuth" || net.backend=="Stopped")) {
        net.hasAccount=net.backend=="NeedsMachineAuth" || (net.backend!="NeedsLogin" && haveNodeKey && !owner.empty());
        net.online=false;
        return net;
    }
    require(!net.pc.empty() && !owner.empty(),
            TN_TEXT("Tailscale 状态数据无效。"));
    net.hasAccount=running;
    net.online = net.online && running;
    for (auto& p : peers) {
        bool android = equalAscii(p.os, "android");
        if (!android && !equalAscii(p.os, "windows") && !equalAscii(p.os, "linux")) continue;
        if (p.user != owner || p.tagged || !p.online ||
            p.ip.empty() || p.ip == net.pc || !validNodeId(p.id) || owner + ":" + p.id == net.identity)
            continue;
        net.peers.push_back({owner + ":" + p.id, p.ip, nativeString(p.name.empty() ? p.id : p.name), android});
    }
    std::sort(net.peers.begin(), net.peers.end(), [](const Peer& a, const Peer& b) {
#ifdef _WIN32
        int cmp = _wcsicmp(a.name.c_str(), b.name.c_str());
#else
        int cmp = g_ascii_strcasecmp(a.name.c_str(), b.name.c_str());
#endif
        return cmp != 0 ? cmp < 0 : a.key < b.key;
    });
    return net;
}

Network decodeLocalStatus(string response) {
    require(response.size() <= bodyLimit + headerLimit + 4, TN_TEXT("Tailscale 状态回复过长。"));
    auto end = response.find("\r\n\r\n");
    require(end != string::npos && end <= headerLimit, TN_TEXT("Tailscale 状态回复无效。"));
    require(response.starts_with("HTTP/1.0 200 OK\r\n") || response.starts_with("HTTP/1.1 200 OK\r\n"),
            TN_TEXT("Tailscale LocalAPI 未返回成功状态。"));
    auto body = string_view(response).substr(end + 4);
    require(!body.empty() && body.size() <= bodyLimit, TN_TEXT("Tailscale 状态回复为空。"));
    bool length = false;
    for (size_t pos = response.find("\r\n") + 2; pos < end;) {
        auto next = response.find("\r\n", pos);
        require(next != string::npos && next <= end, TN_TEXT("Tailscale 状态回复头无效。"));
        auto colon = response.find(':', pos);
        require(colon > pos && colon < next, TN_TEXT("Tailscale 状态回复头无效。"));
        auto name = response.substr(pos, colon - pos);
        require(name.find_first_of(" \t\r\n\0", 0, 5) == string::npos, TN_TEXT("Tailscale 状态回复头无效。"));
        require(!equalAscii(name, "Transfer-Encoding"), TN_TEXT("不支持分块编码的状态回复。"));
        if (equalAscii(name, "Content-Length")) {
            require(!length, TN_TEXT("Tailscale 状态回复包含重复长度。"));
            length = true;
            auto p = response.data() + colon + 1;
            auto last = response.data() + next;
            while (p < last && (*p == ' ' || *p == '\t')) ++p;
            size_t n = 0;
            auto result = std::from_chars(p, last, n);
            require(result.ec == std::errc{} && result.ptr == last && n == body.size(),
                    TN_TEXT("Tailscale 状态回复不完整。"));
        }
        pos = next + 2;
    }
    return parseStatus(body);
}

Network status(Deadline until) {
    auto now = nowMs();
    if (!until) until = now + 5000;
    require(!stopped() && now < until);
    return localStatus(until);
}
} // namespace tn
