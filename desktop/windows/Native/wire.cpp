// SPDX-License-Identifier: BSD-3-Clause
#include "wire.hpp"
#include <wincrypt.h>
namespace tb {
Clock now() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return ((Clock(ft.dwHighDateTime)<<32)+ft.dwLowDateTime)/10000-11644473600000LL;
}
bool fresh(Clock time,Clock last,Clock reference) {
    return time>last && time>=reference-120000 && time<=reference+15000;
}
static PUCHAR bytes(const string& s) { return (PUCHAR)s.data(); }
string randomBytes(int n) {
    string buf(n,0);
    require(!BCryptGenRandom(nullptr,bytes(buf),n,BCRYPT_USE_SYSTEM_PREFERRED_RNG));
    return buf;
}
string newId() {
    string result;
    for (unsigned char c:randomBytes(16)) {
        constexpr auto hex="0123456789abcdef";
        result+=hex[c>>4]; result+=hex[c&15];
    }
    return result;
}
string base64(const string& value) {
    DWORD size=4*((value.size()+2)/3)+1;
    string encoded(size,0);
    require(CryptBinaryToStringA(bytes(value),value.size(),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,encoded.data(),&size));
    encoded.resize(size);
    return encoded;
}
static string decode(const string& s) {
    DWORD n=s.size();
    string out(n,0);
    require(n && n%4==0 && CryptStringToBinaryA(s.data(),n,CRYPT_STRING_BASE64,bytes(out),&n,nullptr,nullptr));
    out.resize(n);
    require(base64(out)==s);
    return out;
}
struct Algorithm {
    BCRYPT_ALG_HANDLE h=nullptr;
    Algorithm(LPCWSTR name) { require(!BCryptOpenAlgorithmProvider(&h,name,nullptr,0)); }
    ~Algorithm() { BCryptCloseAlgorithmProvider(h,0); }
};
Rsa::Rsa() {
    Algorithm rsa(BCRYPT_RSA_ALGORITHM);
    require(!BCryptGenerateKeyPair(rsa.h,&key.h,2048,0) && !BCryptFinalizeKeyPair(key.h,0));
}
string Rsa::modulus() const {
    BYTE blob[sizeof(BCRYPT_RSAKEY_BLOB)+3+256];
    ULONG n=0;
    require(!BCryptExportKey(key.h,nullptr,BCRYPT_RSAPUBLIC_BLOB,blob,sizeof blob,&n,0) && n==sizeof blob);
    return string((char*)blob+n-256,256);
}
static string oaep(BCRYPT_KEY_HANDLE key,bool encrypt,const string& data) {
    BCRYPT_OAEP_PADDING_INFO info{BCRYPT_SHA256_ALGORITHM,nullptr,0};
    string out(256,0);
    ULONG n=0;
    require(!(encrypt?BCryptEncrypt:BCryptDecrypt)(key,bytes(data),data.size(),&info,nullptr,0,
        bytes(out),out.size(),&n,BCRYPT_PAD_OAEP) && n==(encrypt?256u:32u));
    out.resize(n);
    return out;
}
string Rsa::unwrap(string data) const { return oaep(key.h,false,data); }
string wrap(const string& modulus,const string& secret) {
    require(modulus.size()==256 && (modulus.front()&128) && (modulus.back()&1) && secret.size()==32);
    Algorithm rsa(BCRYPT_RSA_ALGORITHM);
    BCRYPT_RSAKEY_BLOB fields{BCRYPT_RSAPUBLIC_MAGIC,2048,3,256,0,0};
    string blob=string((char*)&fields,sizeof fields)+string("\1\0\1",3)+modulus;
    Key key;
    require(!BCryptImportKeyPair(rsa.h,nullptr,BCRYPT_RSAPUBLIC_BLOB,&key.h,bytes(blob),blob.size(),0));
    return oaep(key.h,true,secret);
}
string header(const string& id,const string& from,const string& to) {
    return "TBCLIP2|"+id+"|"+std::to_string(now())+"|"+from+"|"+to+"|";
}
// Only the Android-compatible TBCLIP2 framing lives here. CNG owns all crypto.
static void gcm(bool encrypt,const string& aad,const string& secret,string& body,string& plain) {
    require(secret.size()==32 && body.size()==plain.size()+28);
    Algorithm aes(BCRYPT_AES_ALGORITHM);
    require(!BCryptSetProperty(aes.h,BCRYPT_CHAINING_MODE,(PUCHAR)BCRYPT_CHAIN_MODE_GCM,sizeof(BCRYPT_CHAIN_MODE_GCM),0));
    Key key;
    require(!BCryptGenerateSymmetricKey(aes.h,&key.h,nullptr,0,bytes(secret),32,0));
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce=bytes(body); info.cbNonce=12;
    info.pbAuthData=bytes(aad); info.cbAuthData=aad.size();
    info.pbTag=bytes(body)+12+plain.size(); info.cbTag=16;
    ULONG n=plain.size(),written=0;
    auto data=bytes(body)+12;
    require(!(encrypt?BCryptEncrypt:BCryptDecrypt)(key.h,encrypt?bytes(plain):data,n,&info,nullptr,0,
        encrypt?data:bytes(plain),n,&written,0) && written==n);
}
string seal(const string& hdr,const string& secret,const string& text) {
    require(!text.empty() && text.size()<=textLimit && text.find('\0')==string::npos);
    wide(text);
    string body=randomBytes(12), plain=text;
    body.resize(plain.size()+28);
    gcm(true,hdr,secret,body,plain);
    return hdr+base64(body);
}
static bool isId(const string& s) {
    return s.size()==32 && s.find_first_not_of("0123456789abcdef")==string::npos;
}
Packet::Packet(const string& raw,const string& expected) {
    require(raw.size()<=350000);
    size_t i=0;
    auto field=[&] {
        size_t j=raw.find('|',i);
        require(j!=string::npos);
        auto s=raw.substr(i,j-i); i=j+1; return s;
    };
    require(field()=="TBCLIP2");
    id=field();
    require(isId(id) && id==expected);
    auto stamp=field();
    require(stamp.size()==13 && stamp.find_first_not_of("0123456789")==string::npos);
    time=atoll(stamp.c_str());
    from=field(); to=field();
    require(validIp(from) && validIp(to));
    header=raw.substr(0,i);
    if (raw.compare(i,4,"ASK:")==0) { kind=Ask; i+=4; }
    else if (raw.compare(i,4,"KEY:")==0) {
        kind=Reply;
        dataId=raw.substr(i+4,32);
        require(isId(dataId) && i+36<raw.size() && raw[i+36]==':');
        i+=37;
    } else kind=Data;
    content=decode(raw.substr(i));
    if (kind==Data) require(content.size()>28 && content.size()<=textLimit+28);
    else require(raw.size()<=512 && content.size()==256 && fresh(time,0,now()));
}
string Packet::open(const string& secret) const {
    require(kind==Data);
    string body=content, plain(body.size()-28,0);
    gcm(false,header,secret,body,plain);
    require(plain.find('\0')==string::npos);
    wide(plain);
    return plain;
}
}
