// SPDX-License-Identifier: BSD-3-Clause
namespace {
struct IPBlock{
 int family=AF_INET,bits=32;
 std::array<unsigned char,16> bytes{};
 explicit IPBlock(string_view input){
  auto err=tr(TN_TEXT("请输入有效的 IPv4/IPv6 地址或网段。"),TN_TEXT("Enter a valid IPv4/IPv6 address or subnet."));
  input=trim(input);auto slash=input.find('/');string ip(input.substr(0,slash));
  if(ip.find(':')!=ip.npos){family=AF_INET6;bits=128;}
  require(ip.find('\0')==ip.npos&&inet_pton(family,ip.c_str(),bytes.data())==1,err);
  int width=bits;
  if(slash!=input.npos){auto first=input.data()+slash+1,last=input.data()+input.size();auto r=std::from_chars(first,last,bits);
   require(r.ec==std::errc{}&&r.ptr==last&&bits>0&&bits<=width,err);}
  if(family==AF_INET6)require(!(std::all_of(bytes.begin(),bytes.begin()+10,[](auto b){return b==0;})&&bytes[10]==255&&bytes[11]==255),err);
 }
 string network(bool strict)const{
  auto b=bytes;
  for(int i=bits;i<(family==AF_INET?32:128);++i)b[i/8]&=~(1u<<(7-i%8));
  require(!strict||b==bytes,tr(TN_TEXT("请使用网段的起始地址。"),TN_TEXT("Use the network address.")));
  char text[INET6_ADDRSTRLEN]{};require(inet_ntop(family,b.data(),text,sizeof text)!=nullptr);
  return string(text)+"/"+std::to_string(bits);
 }
};
string jsonQuoted(string_view text){
 string out="\"";constexpr char hex[]="0123456789abcdef";
 for(unsigned char c:text){
  if(c=='"'||c=='\\'){out+='\\';out+=char(c);}
  else if(c<32||c=='<'||c=='>'||c=='&'){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}
  else out+=char(c);
 }
 out+='"';return out;
}
using PortRange=std::pair<unsigned,unsigned>;
vector<PortRange> portRanges(string text){
 text=string(trim(text));if(text=="*")return {{0,0}};
 for(size_t i=text.find("，");i!=text.npos;i=text.find("，"))text.replace(i,3,",");
 vector<PortRange> ranges;
 auto port=[](string_view t){t=trim(t);unsigned n=0;auto e=t.data()+t.size();auto r=std::from_chars(t.data(),e,n);
  require(!t.empty()&&t.front()!='0'&&r.ec==std::errc{}&&r.ptr==e&&n>0&&n<=65535,
  tr(TN_TEXT("端口应为 1–65535 或有效的范围。"),TN_TEXT("Enter ports from 1–65535 or valid ranges.")));return n;};
 string_view v=text;
 for(;;){
  auto comma=v.find(',');auto token=v.substr(0,comma);auto hyphen=token.find('-');auto a=port(token.substr(0,hyphen)),b=hyphen==token.npos?a:port(token.substr(hyphen+1));
  require(a<=b&&ranges.size()<32);ranges.emplace_back(a,b);
  if(comma==v.npos)break;
  v.remove_prefix(comma+1);
 }
 std::sort(ranges.begin(),ranges.end());
 vector<PortRange> merged;
 for(auto r:ranges){if(!merged.empty()&&r.first<=merged.back().second+1)merged.back().second=std::max(r.second,merged.back().second);else merged.push_back(r);}
 return merged;
}
string canonicalPorts(string text){
 auto ranges=portRanges(text);if(ranges.size()==1&&!ranges.front().first)return "*";
 string out;for(auto [a,b]:ranges){if(!out.empty())out+=',';out+=std::to_string(a);if(a!=b)out+="-"+std::to_string(b);}
 return out;
}
vector<BypassLink> bypassLinks(){
 vector<BypassLink> result;
 auto add=[&](string name,const sockaddr* a,int bits){
  if(!a||bits<=0||name.starts_with("tailscale")||name.starts_with("Tailscale")||name.starts_with("tailnova")||name.starts_with("TailNova"))return;
  char ip[INET6_ADDRSTRLEN]{};const void* raw=nullptr;
  if(a->sa_family==AF_INET&&bits<=32)raw=&reinterpret_cast<const sockaddr_in*>(a)->sin_addr;
  if(a->sa_family==AF_INET6&&bits<=128)raw=&reinterpret_cast<const sockaddr_in6*>(a)->sin6_addr;
  if(!raw||!inet_ntop(a->sa_family,raw,ip,sizeof ip))return;
  try{IPBlock b(string(ip)+"/"+std::to_string(bits));result.push_back({name,ip,b.network(false)});}catch(const Error&){}
 };
#ifdef _WIN32
 ULONG size=16384;vector<unsigned char> buffer(size);
 for(int i=0;i<3;++i){auto list=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
  auto rc=GetAdaptersAddresses(AF_UNSPEC,GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_SKIP_DNS_SERVER,nullptr,list,&size);
  if(rc==ERROR_BUFFER_OVERFLOW){buffer.resize(size);continue;}
  if(rc==NO_ERROR)for(auto a=list;a;a=a->Next){if(a->IfType==IF_TYPE_SOFTWARE_LOOPBACK||a->OperStatus!=IfOperStatusUp||!a->FriendlyName)continue;
   for(auto p=a->FirstUnicastAddress;p;p=p->Next)add(utf8(a->FriendlyName),p->Address.lpSockaddr,p->OnLinkPrefixLength);}
  break;}
#else
 ifaddrs* list=nullptr;if(!getifaddrs(&list)){Finally done{[&]{freeifaddrs(list);}};
  for(auto p=list;p;p=p->ifa_next)if(p->ifa_addr&&p->ifa_netmask&&(p->ifa_flags&IFF_UP)&&!(p->ifa_flags&IFF_LOOPBACK)&&validUtf8(p->ifa_name)){
   int bits=0;
   if(p->ifa_addr->sa_family==AF_INET)bits=__builtin_popcount(reinterpret_cast<sockaddr_in*>(p->ifa_netmask)->sin_addr.s_addr);
   if(p->ifa_addr->sa_family==AF_INET6)for(auto b:reinterpret_cast<sockaddr_in6*>(p->ifa_netmask)->sin6_addr.s6_addr)bits+=__builtin_popcount(b);
   add(p->ifa_name,p->ifa_addr,bits);
  }
 }
#endif
 return result;
}
}
string bypassNetwork(string_view value){return IPBlock(value).network(false);}
string BypassRule::encode()const{
 auto d=IPBlock(destination).network(true);auto local=scope.empty()?string{}:IPBlock(scope).network(true);
 auto validText=[](string_view s){return validUtf8(s)&&std::none_of(s.begin(),s.end(),[](unsigned char c){return c<32||c==127;});};
 auto n=string(trim(name)),dev=string(trim(device));
 require(validText(n)&&std::count_if(n.begin(),n.end(),[](unsigned char c){return(c&192)!=128;})<=32,
 tr(TN_TEXT("名称最多 32 个字符。"),TN_TEXT("Use up to 32 characters.")));
 require(!dev.empty()&&dev.size()<=128&&validText(dev),tr(TN_TEXT("请输入出口接口或 system。"),TN_TEXT("Enter an interface or system.")));
#ifndef _WIN32
 require(dev.size()<=15&&dev.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")==string::npos);
#else
 require(protocol=="all",tr(TN_TEXT("Windows 仅支持目标地址匹配。"),TN_TEXT("Windows supports address matching only.")));
#endif
 require(protocol=="all"||protocol=="tcp"||protocol=="udp"||protocol=="both"||protocol=="icmp");
 auto port=canonicalPorts(ports);
 require((protocol!="all"&&protocol!="icmp")||port=="*");
 require(when=="core"||when=="exit");
 return "{\"name\":"+jsonQuoted(n)+",\"enabled\":"+(enabled?"true":"false")+",\"destination\":"+jsonQuoted(d)+",\"interface\":"+jsonQuoted(dev)+",\"localNetwork\":"+jsonQuoted(local)+",\"protocol\":"+jsonQuoted(protocol)+",\"ports\":"+jsonQuoted(port)+",\"when\":"+jsonQuoted(when)+"}";
}
vector<BypassRule> bypassRules(string_view encoded){
 vector<BypassRule> out;encoded=trim(encoded);if(encoded.empty()||encoded=="null")return out;
 Reader r{encoded};require(r.take('['));if(!r.take(']')){do{
  BypassRule row;unsigned count=0;std::set<string> keys;
  r.object([&](const string& key){++count;require(keys.insert(key).second);
   if(key=="name")row.name=r.str();else if(key=="enabled")row.enabled=jsonBool(r);else if(key=="destination")row.destination=r.str();else if(key=="interface")row.device=r.str();else if(key=="localNetwork")row.scope=r.str();else if(key=="protocol")row.protocol=r.str();else if(key=="ports")row.ports=r.str();else if(key=="when")row.when=r.str();else require(false);
  });
  require(count==8&&out.size()<32);row.encode();out.push_back(std::move(row));
 }while(r.take(','));require(r.take(']'));}
 require(r.s.find_first_not_of(" \t\r\n",r.p)==string::npos);return out;
}
string encodeBypass(const vector<BypassRule>& rules){
 require(rules.size()<=32);string out="[";size_t selectors=0;
 for(auto& row:rules){if(out.size()>1)out+=',';out+=row.encode();selectors+=portRanges(row.ports).size()*(row.protocol=="both"?2:1);}
 out+=']';require(out.size()<=7800&&selectors<=64);return out;
}
string normalizeBypassRoutes(string_view value){return encodeBypass(bypassRules(value));}
NativeString BypassRule::title()const{return nativeString(name.empty()?destination:name);}
NativeString BypassRule::traffic()const{
 auto s=nativeString(name.empty()?"":destination+" · ");
 s+=protocol=="all"?tr(TN_TEXT("全部流量"),TN_TEXT("All traffic")):protocol=="both"?TN_TEXT("TCP + UDP"):protocol=="tcp"?TN_TEXT("TCP"):protocol=="udp"?TN_TEXT("UDP"):TN_TEXT("ICMP");
 if(ports!="*")s+=TN_TEXT(" ")+nativeString(ports);
 if(!scope.empty())s+=TN_TEXT(" · ")+nativeString(scope);
 s+=when=="exit"?tr(TN_TEXT(" · 使用出口节点时"),TN_TEXT(" · Exit node only")):tr(TN_TEXT(" · 核心运行时"),TN_TEXT(" · While core runs"));
 return s;
}
NativeString BypassRule::state(string_view code)const{
 if(!enabled)return tr(TN_TEXT("已关闭"),TN_TEXT("Off"));
 if(code=="active")return tr(TN_TEXT("已生效"),TN_TEXT("Active"));
 if(code=="stopped")return tr(TN_TEXT("核心未运行"),TN_TEXT("Core stopped"));
 if(code=="exit")return tr(TN_TEXT("等待出口节点"),TN_TEXT("Waiting for exit node"));
 if(code=="interface")return tr(TN_TEXT("等待接口"),TN_TEXT("Waiting for interface"));
 if(code=="network")return tr(TN_TEXT("等待网络"),TN_TEXT("Waiting for network"));
 if(code=="route")return tr(TN_TEXT("等待可用路由"),TN_TEXT("Waiting for usable route"));
 if(code=="protected")return tr(TN_TEXT("与受保护路由冲突"),TN_TEXT("Protected route conflict"));
 if(code=="managed")return tr(TN_TEXT("管理员策略限制"),TN_TEXT("Managed by policy"));
 if(code=="error")return tr(TN_TEXT("应用失败"),TN_TEXT("Apply failed"));
 return tr(TN_TEXT("核心尚未确认"),TN_TEXT("Not confirmed by core"));
}
