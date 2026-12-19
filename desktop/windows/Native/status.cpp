// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"

namespace tb {
namespace {
// Walk only the fields needed by the picker. In particular, retain UserID as
// decimal digits, without the precision loss of a floating-point JSON number.
struct Reader {
    const string& s;
    size_t p=0;
    char peek() {
        p=s.find_first_not_of(" \t\r\n",p);
        require(p!=string::npos);
        return s[p];
    }
    bool take(char ch) {
        if (peek()!=ch) return false;
        ++p; return true;
    }
    string str() {
        require(take('"'));
        wstring value;
        while (true) {
            auto end=s.find_first_of("\\\"",p);
            require(end!=string::npos);
            value+=wide(s.substr(p,end-p));
            p=end+1;
            if (s[end]=='"') break;
            require(p<s.size());
            char esc=s[p++];
            if (esc=='u') {
                require(p+4<=s.size() && s.substr(p,4).find_first_not_of("0123456789abcdefABCDEF")==string::npos);
                value+=wchar_t(strtoul(s.substr(p,4).c_str(),nullptr,16));
                p+=4;
            } else {
                auto i=std::string_view("\"\\/bfnrt").find(esc);
                require(i!=string::npos); value+=L"\"\\/\b\f\n\r\t"[i];
            }
        }
        return utf8(value);
    }
    string primitive() {
        peek();
        size_t begin=p;
        p=s.find_first_of(",]} \t\n\r",p);
        require(p!=string::npos && p>begin);
        return s.substr(begin,p-begin);
    }
    template<class F> void object(F read) {
        require(take('{'));
        if (take('}')) return;
        do {
            string name=str(); require(take(':')); read(name);
        } while (take(','));
        require(take('}'));
    }
    void skip(int depth=0) {
        require(depth<64);
        if (peek()=='{') object([&](const string&){skip(depth+1);});
        else if (take('[')) {
            if (take(']')) return;
            do { skip(depth+1); } while (take(','));
            require(take(']'));
        } else if (peek()=='"') str();
        else primitive();
    }
};
bool validNodeId(const string& id) {
    return !id.empty() && id.size()<=96 &&
        id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")==string::npos;
}

struct Node {
    string id,user,os,ip;
    wstring name;
    bool online=false,tagged=false;
    explicit Node(Reader& r) {
        r.object([&](const string& key) {
            if (key=="ID") id=r.str();
            else if (key=="HostName") name=wide(r.str());
            else if (key=="OS") os=r.str();
            else if (key=="Online") online=r.primitive()=="true";
            else if (key=="Tags" && r.peek()=='[') {
                r.take('[');
                if (!r.take(']')) {
                    tagged=true;
                    do { r.skip(); } while (r.take(','));
                    require(r.take(']'));
                }
            }
            else if (key=="UserID") {
                user=r.primitive();
                if (user.size()>20 || user.front()=='0' || user.find_first_not_of("0123456789")!=string::npos) user.clear();
            } else if (key=="TailscaleIPs" && r.take('[')) {
                if (r.take(']')) return;
                do {
                    auto addr=r.str();
                    if (ip.empty() && validIp(addr)) ip=addr;
                } while (r.take(','));
                require(r.take(']'));
            } else r.skip();
        });
    }
};
}
Network parseStatus(const string& s) {
    Reader r{s};
    string owner;
    Network net;
    bool running=false;
    vector<Node> peers;
    r.object([&](const string& field) {
        if (field=="BackendState") running=r.str()=="Running";
        else if (field=="Self") {
            Node me(r);
            require(validNodeId(me.id));
            net.online=me.online && !me.tagged;
            net.pc=me.ip; owner=me.user; net.identity=owner+":"+me.id;
        } else if (field=="Peer" && r.peek()=='{') {
            r.object([&](const string&){peers.emplace_back(r);});
        } else r.skip();
    });
    require(s.find_first_not_of(" \t\r\n",r.p)==string::npos && !net.pc.empty() && !owner.empty());
    net.online=net.online && running;
    for (auto& p:peers) {
        if (p.user==owner && !p.tagged && p.online && p.os=="android" && !p.ip.empty() && p.ip!=net.pc &&
            validNodeId(p.id) && owner+":"+p.id!=net.identity)
            net.phones.push_back({owner+":"+p.id,p.ip,p.name.empty()?wide(p.id):p.name});
    }
    std::sort(net.phones.begin(),net.phones.end(),[](auto& a,auto& b){return _wcsicmp(a.name.c_str(),b.name.c_str())<0;});
    return net;
}
}
