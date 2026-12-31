// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include "progress.hpp"
#include "files.hpp"
#include "drive.hpp"
#include "status-events.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <array>
#include <set>
#include <sstream>
#include "bypass.hpp"
#ifdef _WIN32
#include <iphlpapi.h>
#else
#include <ifaddrs.h>
#include <net/if.h>
#endif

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

bool validIpv6(const string& ip) {
    in6_addr addr{};
    return ip.size()<=45 && ip.find('\0')==string::npos && inet_pton(AF_INET6,ip.c_str(),&addr)==1;
}
void readAddresses(Reader& r,string& ipv4,string& ipv6) {
    require(r.take('['), TN_TEXT("Tailscale 状态数据无效。"));
    if (r.take(']')) return;
    do {
        auto addr = r.str();
        if (ipv4.empty() && validIp(addr)) ipv4=addr;
        else if (ipv6.empty() && validIpv6(addr)) ipv6=addr;
    } while (r.take(','));
    require(r.take(']'), TN_TEXT("Tailscale 状态数据无效。"));
}

bool equalAscii(string_view a, string_view b) {
    auto lower = [](char ch) { return ch >= 'A' && ch <= 'Z' ? char(ch + 32) : ch; };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [&](char x, char y) { return lower(x) == lower(y); });
}

struct Node {
    string id, user, os, ip, ipv6, name;
    bool online = false, tagged = false, exitOption=false,file=false,text=false;
    int taildropTarget=0;string textReason;

    bool capsKnown=false, driveAccess=false, driveShare=false;
    explicit Node(Reader& r, bool self=false) {
        r.object([&](const string& key) {
            if (key == "ID") id = r.str();
            else if (key == "HostName") name = r.str();
            else if (key == "OS") os = r.str();
            else if (key == "Online") online = r.primitive() == "true";
            else if (key == "ExitNodeOption") exitOption = r.primitive() == "true";
            else if (key == "TailNovaFile") file=r.primitive()=="true";
            else if (key == "TailNovaText") text=r.primitive()=="true";
            else if (key == "TailNovaTextReason") textReason=r.str();
            else if (key == "TaildropTarget") {
                auto value=r.primitive();int n=0;auto parsed=std::from_chars(value.data(),value.data()+value.size(),n);
                if(parsed.ec==std::errc{}&&parsed.ptr==value.data()+value.size()&&n>=0&&n<=9)taildropTarget=n;
            }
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
                readAddresses(r,ip,ipv6);
            } else {
                r.skip();
            }
        });
    }
};
} // namespace

namespace {
vector<WaitingFile> readWaitingFiles(Reader& r){
    vector<WaitingFile> out;std::set<string> names;
    require(r.take('['));
    if(!r.take(']')){
        do{
            WaitingFile item;bool name=false,size=false,id=false;
            r.object([&](const string& key){
                if(key=="Name"){require(!name);name=true;item.name=r.str();}
                else if(key=="ID"){require(!id);id=true;item.id=r.str();require(validInboxID(item.id));}
                else if(key=="Size"){
                    require(!size);size=true;item.size=httpNumber(r.primitive());
                    require(item.size<=uint64_t(INT64_MAX));
                }else r.skip();
            });
            require(name&&size&&id&&names.insert(item.name).second&&out.size()<1024&&
                (out.empty()||out.back().id<item.id));
            out.push_back(std::move(item));
        }while(r.take(','));
        require(r.take(']'));
    }
    return out;
}
}
InboxPage parseInboxPage(string_view json){
    require(!json.empty()&&json.size()<=bodyLimit&&validUtf8(json));
    Reader r{json};InboxPage page;bool revision=false,items=false,next=false,incomplete=false;
    r.object([&](const string& key){
        if(key=="Revision"){require(!revision);revision=true;page.revision=httpNumber(r.primitive());}
        else if(key=="Items"){
            require(!items);items=true;page.items=readWaitingFiles(r);
        }else if(key=="Next"){require(!next);next=true;page.next=r.str();}
        else if(key=="Incomplete"){require(!incomplete);incomplete=true;auto value=r.primitive();require(value=="true"||value=="false");page.incomplete=value=="true";}
        else r.skip();
    });
    require(revision&&items&&next&&incomplete&&json.find_first_not_of(" \t\r\n",r.p)==json.npos);
    require(page.next.empty()||(!page.items.empty()&&page.next==page.items.back().id));
    return page;
}

ReceiverNotification receiverNotification(string_view json){
    require(!json.empty()&&json.size()<=bodyLimit&&validUtf8(json));
    ReceiverNotification out;
    Reader r{json};
    r.object([&](const string& key){
        r.peek();const auto start=r.p;r.skip();
        const auto value=json.substr(start,r.p-start);
        if(value=="null"||value=="\"\"")return;
        const bool scopeChange=key=="State"||key=="SelfChange"||key=="Prefs"||key=="ErrMessage"||key=="TailNovaSessionChanged";
        out.session|=scopeChange||key=="SessionID";
        out.shares|=scopeChange||key=="DriveShares";
        out.status|=out.shares||key=="Health"||key=="TailNovaBypassChanged"||key=="TailNovaStatusChanged";
        // ipn.Running is 6 in the pinned core; other states must not start a file server.
        if(key=="State")out.running=value=="6";
        if(key=="DriveShares"){
            // null/omitted is not an update; [] explicitly withdraws all shares.
            Reader shares{value};require(shares.take('['));
            out.publishing=!shares.take(']');
        }
    });
    require(json.find_first_not_of(" \t\r\n",r.p)==string_view::npos);
    return out;
}
bool validShareName(string_view name) {
    return !name.empty() && name.size() <= 128 && name.front()!=' ' && name.back()!=' ' &&
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_() ")==string_view::npos;
}
vector<DriveShare> parseDriveShares(string_view json) {
    require(!json.empty() && json.size()<=bodyLimit && validUtf8(json));
    Reader r{json};
    vector<DriveShare> out;
    if(r.peek()=='n'){
        require(json.substr(r.p,4)=="null");
        r.p+=4;
    }else{
        require(r.take('['));
        std::set<string> names;
        if(!r.take(']')){
            do{
                DriveShare item;std::set<string> keys;
                r.object([&](const string& k){
                    require(keys.insert(k).second);
                    if(k=="name")item.name=r.str();
                    else if(k=="path")item.path=r.str();
                    else if(k=="who")item.who=r.str();
                    else r.skip();
                });
                require(validShareName(item.name)&&!item.path.empty()&&
                    item.path.find('\0')==string::npos&&item.who.find('\0')==string::npos&&
                    validUtf8(item.path)&&(item.who.empty()||validUtf8(item.who))&&
                    names.insert(item.name).second);
                out.push_back(std::move(item));
                require(out.size()<=100000);
            }while(r.take(','));
            require(r.take(']'));
        }
    }
    require(json.find_first_not_of(" \t\r\n",r.p)==string_view::npos);
    return out;
}
string driveJsonString(string_view value) {
    require((value.empty()||validUtf8(value)) && value.find('\0')==string_view::npos);
    string out="\"";constexpr char hex[]="0123456789abcdef";
    for(unsigned char c:value){
        if(c=='"'||c=='\\'){out+='\\';out+=char(c);}
        else if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}
        else out+=char(c);
    }
    out+='"';return out;
}

namespace {
// Go serializes OutgoingFile.Started as RFC3339Nano. Both processes use the
// same host clock; a transfer started before our CLI request is not ours.
std::optional<int64_t> outgoingStarted(string_view s){
    using namespace std::chrono;
    if(s.size()<20||s[4]!='-'||s[7]!='-'||s[10]!='T'||s[13]!=':'||s[16]!=':')return {};
    auto digits=[&](size_t from,size_t n)->int{
        if(from+n>s.size())return -1;
        int v=0;for(size_t i=from;i<from+n;++i){if(s[i]<'0'||s[i]>'9')return -1;v=v*10+s[i]-'0';}return v;
    };
    int y=digits(0,4),m=digits(5,2),d=digits(8,2),h=digits(11,2),min=digits(14,2),sec=digits(17,2);
    if(y<1||m<1||d<1||h<0||h>23||min<0||min>59||sec<0||sec>59)return {};
    year_month_day date{year{y},month{unsigned(m)},day{unsigned(d)}};if(!date.ok())return {};
    size_t at=19;int ms=0,count=0;
    if(at<s.size()&&s[at]=='.'){
        ++at;
        while(at<s.size()&&s[at]>='0'&&s[at]<='9'){
            if(count<3)ms=ms*10+s[at]-'0';
            ++count;++at;
        }
        if(count==0||count>9)return {};
        while(count<3){ms*=10;++count;}
    }
    int offset=0;
    if(at+1==s.size()&&s[at]=='Z'){}
    else if(at+6==s.size()&&(s[at]=='+'||s[at]=='-')&&s[at+3]==':'){
        int oh=digits(at+1,2),om=digits(at+4,2);if(oh<0||oh>23||om<0||om>59)return {};
        offset=(oh*60+om)*(s[at]=='+'?1:-1);
    }else return {};
    return duration_cast<milliseconds>(sys_days(date).time_since_epoch()+hours(h)+minutes(min-offset)+seconds(sec)).count()+ms;
}
}
std::optional<vector<OutgoingTransfer>> parseOutgoingFiles(string_view json){
    require(!json.empty()&&json.size()<=bodyLimit&&validUtf8(json));
    Reader r{json};std::optional<vector<OutgoingTransfer>> result;
    auto integer=[&]()->int64_t{
        auto p=r.primitive();int64_t value=0;
        auto parsed=std::from_chars(p.data(),p.data()+p.size(),value);
        require(parsed.ec==std::errc{}&&parsed.ptr==p.data()+p.size());
        return value;
    };
    r.object([&](const string& key){
        if(key!="OutgoingFiles"){r.skip();return;}
        if(r.peek()!='['){r.skip();result=vector<OutgoingTransfer>{};return;}
        result=vector<OutgoingTransfer>{};r.take('[');
        if(r.take(']'))return;
        do{
            if(r.peek()!='{'){r.skip();continue;}
            OutgoingTransfer file;bool hasSent=false;
            r.object([&](const string& field){
                if(field=="ID"&&r.peek()=='"')file.id=r.str();
                else if(field=="PeerID"&&r.peek()=='"')file.peer=r.str();
                else if(field=="Name"&&r.peek()=='"')file.name=r.str();
                else if(field=="Started"&&r.peek()=='"')file.started=outgoingStarted(r.str());
                else if(field=="Sent"){
                    auto n=integer();if(n>=0){file.sent=uint64_t(n);hasSent=true;}
                }else if(field=="DeclaredSize"){auto n=integer();if(n>=0)file.total=uint64_t(n);}
                else if(field=="Finished")file.finished=r.primitive()=="true";
                else r.skip();
            });
            if(hasSent&&validNodeId(file.id)&&validNodeId(file.peer)&&!file.name.empty()&&
                file.name.size()<=65535&&file.name.find('\0')==string::npos)result->push_back(std::move(file));
        }while(r.take(','));
        require(r.take(']'));
    });
    require(json.find_first_not_of(" \t\r\n",r.p)==string_view::npos);
    return result;
}

bool validPeerKey(string_view key) {
    auto colon = key.find(':');
    return colon != string_view::npos && validUser(key.substr(0, colon)) && validNodeId(key.substr(colon + 1));
}

bool containsPeerKey(const PeerKeys& keys,string_view key) {
    return std::find(keys.begin(),keys.end(),key)!=keys.end();
}
bool togglePeerKey(PeerKeys& keys,const string& key,bool checked) {
    if(!validPeerKey(key))return false;
    auto it=std::find(keys.begin(),keys.end(),key);
    if(checked){
        if(it!=keys.end()||keys.size()>=maxSelectedPeers)return false;
        keys.push_back(key);return true;
    }
    if(it==keys.end())return false;
    keys.erase(it);return true;
}
PeerKeys parsePeerKeys(string_view text) {
    PeerKeys keys;
    // A corrupt/foreign value must not allocate an arbitrary list.
    if(text.size()>32768)return keys;
    while(!text.empty()&&keys.size()<maxSelectedPeers){
        auto end=text.find('\n');auto item=text.substr(0,end);
        if(!item.empty()&&item.back()=='\r')item.remove_suffix(1);
        togglePeerKey(keys,string(item),true);
        if(end==string_view::npos)break;
        text.remove_prefix(end+1);
    }
    return keys;
}
string serializePeerKeys(const PeerKeys& keys){
    PeerKeys valid;
    for(const auto& key:keys)togglePeerKey(valid,key,true);
    string value;
    for(const auto& key:valid){if(!value.empty())value+='\n';value+=key;}
    return value;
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
        } else if(field=="TailNovaProtocol"){
            require(net.protocol==0&&r.primitive()==std::to_string(tailnovaProtocol),
                tr(TN_TEXT("核心协议不兼容。"),TN_TEXT("Core protocol mismatch.")));
            net.protocol=tailnovaProtocol;
        } else if(field=="TailNovaSession"&&r.peek()=='"'){net.session=r.str();require(validSession(net.session));
        } else if(field=="TailNovaNetworkCapabilities"&&r.peek()=='{'){
            r.object([&](const string& key){
                if(key=="ssh")net.sshSupported=r.primitive()=="true";
                else if(key=="webclient")net.webClientSupported=r.primitive()=="true";
                else r.skip();
            });
        } else if(field=="TailNovaBypassStates"&&r.peek()=='['){
            r.take('[');
            if(!r.take(']')){
                do{require(net.bypassStates.size()<32);net.bypassStates.push_back(r.str());}while(r.take(','));
                require(r.take(']'));
            }
        } else if(field=="TailNovaBypassSnapshot"){net.bypassSnapshot=r.str();
        } else if (field == "BackendState") {
            net.backend = r.str();
            running = net.backend == "Running";
        } else if (field == "HaveNodeKey") {
            haveNodeKey = r.primitive() == "true";
        } else if (field == "Self" && r.peek() == '{') {
            Node me(r, true);
            if (!validNodeId(me.id) || me.user.empty() || (me.ip.empty()&&me.ipv6.empty())) return;
            net.online=me.online;net.textReady=me.online&&!me.tagged&&!me.ip.empty();
            net.pc = me.ip;
            net.ipv6 = me.ipv6;
            net.driveCapsKnown=me.capsKnown; net.driveAccess=me.driveAccess; net.driveShare=me.driveShare;
            owner = me.user;
            selfTagged = me.tagged;
            net.identity = owner + ":" + me.id;
        } else if (field == "User" && r.peek()=='{') {
            // The profile map can precede Self. Inspect only our own LoginName
            // after the owning ID is known; do not retain other account profiles.
            auto start=r.p; r.skip(); profiles=s.substr(start,r.p-start);
        } else if (field=="Prefs"&&r.peek()=='{'){
            auto start=r.p;r.skip();net.prefs=parseNetworkPrefs(r.s.substr(start,r.p-start));
        } else if (field == "Peer" && r.peek() == '{') {
            r.object([&](const string&) { peers.emplace_back(r); });
        } else {
            r.skip();
        }
    });
    require(s.find_first_not_of(" \t\r\n", r.p) == string::npos, TN_TEXT("Tailscale 状态数据无效。"));
    require(net.protocol==tailnovaProtocol,tr(TN_TEXT("核心协议不兼容。"),TN_TEXT("Core protocol mismatch.")));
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
        net.online=net.textReady=false;
        return net;
    }
    require((!net.pc.empty()||!net.ipv6.empty()) && !owner.empty(),
            TN_TEXT("Tailscale 状态数据无效。"));
    net.hasAccount=running;
    net.online = net.online && running;
    net.textReady=net.textReady&&net.online;
    for (auto& p : peers) {
        // Exit nodes may belong to another user, be tagged, or run a different OS.
        // Keep this list independent of the much narrower clipboard trust boundary.
        if(p.exitOption && validNodeId(p.id) && (!p.ip.empty()||!p.ipv6.empty()) &&
           p.id!=net.identity.substr(net.identity.find(':')+1) &&
           (p.ip.empty()||p.ip!=net.pc) && (p.ipv6.empty()||p.ipv6!=net.ipv6))
            net.exitNodes.push_back({p.id,p.ip,p.ipv6,nativeString(p.name.empty()?p.id:p.name),p.online});
        bool android=equalAscii(p.os,"android");
        if(p.user.empty()||!validNodeId(p.id)||p.id==net.identity.substr(net.identity.find(':')+1)||
           (!p.ip.empty()&&p.ip==net.pc)||(!p.ipv6.empty()&&p.ipv6==net.ipv6))continue;
        bool supported=android||equalAscii(p.os,"windows")||equalAscii(p.os,"linux");
        in_addr address{};
        bool text=net.textReady&&p.online&&p.text&&supported&&!p.tagged&&!selfTagged&&p.user==owner&&
            parseIp(p.ip,address)&&tailnetAddress(ntohl(address.s_addr));
        Peer peer{p.user+":"+p.id,p.ip.empty()?p.ipv6:p.ip,nativeString(p.name.empty()?p.id:p.name),android,
            p.online&&p.file,text,p.taildropTarget,p.textReason};
        (p.online?net.peers:net.offlinePeers).push_back(std::move(peer));
    }
    std::sort(net.exitNodes.begin(),net.exitNodes.end(),[](const ExitPeer& a,const ExitPeer& b){
        if(a.online!=b.online)return a.online>b.online;
        return a.name!=b.name?a.name<b.name:a.id<b.id;
    });
    auto peerOrder=[](const Peer& a, const Peer& b) {
#ifdef _WIN32
        int cmp = _wcsicmp(a.name.c_str(), b.name.c_str());
#else
        int cmp = g_ascii_strcasecmp(a.name.c_str(), b.name.c_str());
#endif
        return cmp != 0 ? cmp < 0 : a.key < b.key;
    };
    std::sort(net.peers.begin(),net.peers.end(),peerOrder);
    std::sort(net.offlinePeers.begin(),net.offlinePeers.end(),peerOrder);
    return net;
}

namespace {
string_view trim(string_view s){
    const auto a=s.find_first_not_of(" \t\r\n");
    if(a==string_view::npos)return {};
    return s.substr(a,s.find_last_not_of(" \t\r\n")-a+1);
}
string subnetPrefix(string_view token){
    auto fail=tr(TN_TEXT("请输入有效的 IPv4/IPv6 CIDR 子网；默认路由使用出口节点开关。"),
                 TN_TEXT("Enter valid IPv4/IPv6 CIDR subnets; use the exit-node switch for default routes."));
    token=trim(token);
    auto slash=token.find('/');
    require(slash!=string_view::npos&&slash>0&&slash+1<token.size(),fail);
    string ip(token.substr(0,slash));
    require(ip.size()<=45&&ip.find('\0')==string::npos,fail);
    unsigned bits=0;
    auto start=token.data()+slash+1,last=token.data()+token.size();
    auto parsed=std::from_chars(start,last,bits);
    require(parsed.ec==std::errc{}&&parsed.ptr==last&&bits>0,fail);
    std::array<unsigned char,16> address{};
    int family=ip.find(':')==string::npos?AF_INET:AF_INET6;
    unsigned size=family==AF_INET?32:128;
    require(bits<=size&&inet_pton(family,ip.c_str(),address.data())==1,fail);
    for(unsigned i=bits;i<size;++i)require(!(address[i/8]&(0x80u>>(i%8))),fail);
    char text[INET6_ADDRSTRLEN]{};
    require(inet_ntop(family,address.data(),text,sizeof text)!=nullptr,fail);
    return string(text)+"/"+std::to_string(bits);
}
bool jsonBool(Reader& r){
    auto p=r.primitive();
    require(p=="true"||p=="false",TN_TEXT("Tailscale 配置数据无效。"));
    return p=="true";
}
}
string normalizeSubnetRoutes(string_view value) {
    require(value.size()<=16384,tr(TN_TEXT("子网路由列表过长。"),TN_TEXT("Subnet route list is too long.")));
    value=trim(value);
    if(value.empty())return {};
    std::set<string> routes;
    for(;;){
        auto comma=value.find(',');
        routes.insert(subnetPrefix(value.substr(0,comma)));
        if(comma==string_view::npos)break;
        value.remove_prefix(comma+1);
    }
    string joined;
    for(auto& route:routes){if(!joined.empty())joined+=',';joined+=route;}
    return joined;
}
#include "bypass.inc"
NetworkPrefs parseNetworkPrefs(string_view json){
    require(!json.empty()&&validUtf8(json));
    Reader r{json};NetworkPrefs prefs;unsigned flags=0;bool v4=false,v6=false;
    r.object([&](const string& name){
        if(name=="RouteAll"){prefs.acceptRoutes=jsonBool(r);flags|=1;}
        else if(name=="ShieldsUp"){prefs.shieldsUp=jsonBool(r);flags|=2;}
        else if(name=="RunSSH")prefs.runSSH=jsonBool(r);
        else if(name=="RunWebClient")prefs.runWebClient=jsonBool(r);
        else if(name=="CorpDNS"){prefs.acceptDNS=jsonBool(r);flags|=4;}
        else if(name=="ExitNodeAllowLANAccess"){prefs.exitLAN=jsonBool(r);flags|=8;}
        else if(name=="ExitNodeID"){prefs.exitID=r.str();require(prefs.exitID.empty()||validNodeId(prefs.exitID));}
        else if(name=="ExitNodeIP"){prefs.exitIP=r.str();require(prefs.exitIP.empty()||validIp(prefs.exitIP)||validIpv6(prefs.exitIP));}
        else if(name=="AutoExitNode"){prefs.autoExit=r.str();}
        else if(name=="TailNovaBypassRules"){
            require(!prefs.bypassRoutes);
            if(r.peek()!='['){require(r.primitive()=="null");prefs.bypassRoutes="[]";return;}
            auto start=r.p;r.skip();
            prefs.bypassRoutes=normalizeBypassRoutes(r.s.substr(start,r.p-start));
        }
        else if(name=="AdvertiseRoutes"){
            flags|=16;
            if(r.peek()!='['){require(r.primitive()=="null");return;}
            r.take('[');if(r.take(']'))return;
            do{
                auto p=r.str();
                if(p=="0.0.0.0/0")v4=true;
                else if(p=="::/0")v6=true;
                else {if(!prefs.routes.empty())prefs.routes+=',';prefs.routes+=p;}
            }while(r.take(','));
            require(r.take(']'));
        } else r.skip();
    });
    require(flags==31&&r.s.find_first_not_of(" \t\r\n",r.p)==string::npos,
            TN_TEXT("Tailscale 配置数据无效。"));
    prefs.routes=normalizeSubnetRoutes(prefs.routes);
    prefs.advertiseExit=v4&&v6;
    return prefs;
}

vector<BypassLink> localBypassLinks(){return bypassLinks();}
string networkSetArgument(const Network& net,NetworkSetting setting,const string& value){
    if(setting==NetworkSetting::ExitNode){
        if(value.empty())return "--exit-node=";
        const ExitPeer* chosen=nullptr;
        for(auto& node:net.exitNodes)if(node.id==value){require(!chosen);chosen=&node;}
        require(chosen&&(validIp(chosen->address())||validIpv6(chosen->address())),tr(TN_TEXT("出口节点已不可用，请刷新重试。"),TN_TEXT("Exit node unavailable. Refresh and try again.")));
        return "--exit-node="+chosen->address();
    }
    if(setting==NetworkSetting::BypassRoutes){
        require(net.prefs&&net.prefs->bypassRoutes,tr(TN_TEXT("当前内核不支持绕行规则。"),TN_TEXT("Bypass rules are not supported by this core.")));
        return "--tailnova-bypass-rules="+normalizeBypassRoutes(value);
    }
    if(setting==NetworkSetting::AdvertiseRoutes)return "--advertise-routes="+normalizeSubnetRoutes(value);
    require(value=="true"||value=="false");
    const char* flag=nullptr;
    switch(setting){
    case NetworkSetting::ExitLAN:flag="--exit-node-allow-lan-access=";break;
    case NetworkSetting::AcceptDNS:flag="--accept-dns=";break;
    case NetworkSetting::AdvertiseExit:flag="--advertise-exit-node=";break;
    case NetworkSetting::AcceptRoutes:flag="--accept-routes=";break;
    case NetworkSetting::ShieldsUp:flag="--shields-up=";break;
    case NetworkSetting::SSH:require(net.sshSupported);flag="--ssh=";break;
    case NetworkSetting::WebClient:require(net.webClientSupported);flag="--webclient=";break;
    default:require(false);
    }
    return string(flag)+value;
}

string preferenceBody(const string& account,const string& session,const string& key,const string& value){
    require(validPeerKey(account)&&validSession(session));
    // All keys/values are validated by networkSetArgument before mutation; JSON-quote again for framing.
    auto quote=[](string_view s){string out(1,'"');for(char c:s){require((unsigned char)c>=32);if(c=='"'||c=='\\')out+='\\';out+=c;}return out+'"';};
    return "{\"account\":"+quote(account)+",\"session\":"+quote(session)+",\"key\":"+quote(key)+",\"value\":"+quote(value)+"}";
}
Network editNetwork(const string& identity,NetworkSetting setting,const string& value,const std::optional<string>& expected,const string& session){
    auto same=[&](const Network& n){require(n.hasAccount&&!identity.empty()&&n.identity==identity&&n.protocol==tailnovaProtocol&&validSession(session)&&n.session==session,
        tr(TN_TEXT("内核或账号已切换，请刷新重试。"),TN_TEXT("Backend or account changed. Refresh and try again.")));};
    auto before=status(0,setting==NetworkSetting::ExitNode,true);same(before);
    if(setting==NetworkSetting::BypassRoutes){
        require(expected&&before.prefs&&before.prefs->bypassRoutes==expected,
            tr(TN_TEXT("规则已更新，请刷新后重试。"),TN_TEXT("Rules changed. Refresh and try again.")));
    }
    auto flag=networkSetArgument(before,setting,value);
    string normalized;
    if(setting==NetworkSetting::BypassRoutes){
        normalized=flag.substr(flag.find('=')+1);
        flag="--tailnova-bypass-rules={\"expectedAccount\":\""+identity+"\",\"expectedSession\":\""+session+"\",\"expected\":"+*expected+",\"rules\":"+normalized+"}";
        runNetworkSet(identity,flag);
    }else{
        auto split=flag.find('=');require(split!=flag.npos);
        string key=flag.substr(2,split-2),selected=flag.substr(split+1);
        if(setting==NetworkSetting::ExitNode)selected=value; // stable node ID rather than address
        if(key=="ssh")key="run-ssh";else if(key=="webclient")key="run-webclient";
        normalized=selected;
        runBoundPreference(identity,session,key,selected);
    }
    auto after=status(0,true,true);same(after);
    require(after.prefs.has_value());
    const auto& p=*after.prefs;
    bool applied=false;
    if(setting==NetworkSetting::ExitNode){
        applied=value.empty()?!p.usingExit():(p.autoExit.empty()&&(p.exitID==value||
            (!p.exitIP.empty()&&flag=="--exit-node="+p.exitIP)));
    }else if(setting==NetworkSetting::BypassRoutes)applied=p.bypassRoutes&&*p.bypassRoutes==normalized;
    else if(setting==NetworkSetting::AdvertiseRoutes)applied=p.routes==normalized;
    else applied=p.enabled(setting)==(value=="true");
    require(applied,tr(TN_TEXT("内核尚未确认设置，请刷新重试。"),TN_TEXT("The core has not confirmed the setting. Refresh and try again.")));
    return after;
}

Network status(Deadline until,bool peers,bool prefs) {
    auto now = nowMs();
    if (!until) until = now + 5000;
    require(!stopped() && now < until);
    return localStatus(until,peers,prefs);
}
} // namespace tn
