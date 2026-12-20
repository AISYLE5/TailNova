// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <process.h>
#include <algorithm>
#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <utility>

namespace tb {
using std::string;
using std::wstring;
using std::vector;
using Microsoft::WRL::ComPtr;
using PathList = vector<wstring>;
constexpr size_t textLimit = 256*1024, imageLimit = 64*1024*1024;
constexpr auto title = L"TailBridge";
constexpr auto guardName = L"Local\\TailBridge.Clipboard";
constexpr auto stopName = L"Local\\TailBridge.Clipboard.Stop";
constexpr auto shortcutName = L"TailBridge.Clipboard.Shortcut";
constexpr auto fieldName = L"TailBridge.Clipboard.ShortcutField";
constexpr DWORD defaultKey = ('C' << 16) | MOD_CONTROL | MOD_SHIFT;
inline bool chinese = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
inline const wchar_t* tr(const wchar_t* zh, const wchar_t* en) { return chinese ? zh : en; }
struct Error { const wchar_t* why; };
inline void require(bool ok, const wchar_t* why = nullptr) { if (!ok) throw Error{why}; }
inline void check(HRESULT hr) { require(SUCCEEDED(hr)); }
template<class F> struct Finally { F fn; ~Finally() { fn(); } };
template<class F> Finally(F) -> Finally<F>;
struct Handle {
    HANDLE h=nullptr;
    Handle()=default;
    explicit Handle(HANDLE h) : h(h == INVALID_HANDLE_VALUE ? nullptr : h) {}
    Handle(const Handle&) = delete;
    Handle(Handle&& other) noexcept : h(std::exchange(other.h,nullptr)) {}
    Handle& operator=(Handle&& other) noexcept {
        close(); h=std::exchange(other.h,nullptr); return *this;
    }
    operator HANDLE() const { return h; }
    void close() { if (h) CloseHandle(std::exchange(h,nullptr)); }
    ~Handle() { close(); }
};
template<class F> Handle worker(F fn) {
    auto data = std::make_unique<F>(std::move(fn));
    auto run = [](void* p) -> unsigned {
        std::unique_ptr<F> f(static_cast<F*>(p));
        try { (*f)(); } catch (...) { return 1; }
        return 0;
    };
    Handle h(reinterpret_cast<HANDLE>(_beginthreadex(nullptr,0,run,data.get(),0,nullptr)));
    require(h.h);
    data.release();
    return h;
}

inline string utf8(const wstring& s) {
    if (s.empty()) return {};
    int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0,nullptr,nullptr);
    string out(n,0);
    require(n && WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s.data(),int(s.size()),out.data(),n,nullptr,nullptr)==n);
    return out;
}
inline wstring wide(const string& s) {
    if (s.empty()) return {};
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0);
    wstring out(n,0);
    require(n && MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),out.data(),n)==n);
    return out;
}
inline bool validIp(const string& s) {
    IN_ADDR ip{};
    return s.size()<=15 && s.find('\0')==string::npos && InetPtonA(AF_INET,s.c_str(),&ip)==1;
}
inline wstring known(REFKNOWNFOLDERID id) {
    PWSTR p=nullptr;
    check(SHGetKnownFolderPath(id,0,nullptr,&p));
    Finally free{[&]{CoTaskMemFree(p);}};
    return p;
}
inline void writeAll(HANDLE h, const void* data, size_t size) {
    auto p=static_cast<const char*>(data);
    while (size) {
        DWORD n=0;
        require(WriteFile(h,p,DWORD(std::min<size_t>(size,65536)),&n,nullptr) && n);
        p+=n; size-=n;
    }
}
inline bool validKey(DWORD code) {
    auto k=HIWORD(code), m=LOWORD(code);
    return !code || (m<=7 && (m&3) && ((k>='0'&&k<='9') || (k>='A'&&k<='Z') || (k>=VK_F1&&k<=VK_F11)));
}
struct Peer { string key, ip; wstring name; };
struct Network {
    string pc,identity;
    bool online=false;
    const Peer* byAddress(const string& ip) const {
        const Peer* found=nullptr;
        for (const auto& peer:phones) if (peer.ip==ip) {
            if (found) return nullptr;
            found=&peer;
        }
        return found;
    }
    vector<Peer> phones;
    const Peer* find(const string& key) const {
        for (auto& p:phones) if (p.key==key) return &p;
        return nullptr;
    }
};
struct Payload {
    PathList paths;
    string text, png;
    std::shared_ptr<void> bitmap;
    size_t pixels=0;
    bool previewClipboard=false;
    bool defaultUnavailable=false;
    size_t bytes() const {
        size_t n=text.size()+png.size()+pixels*4;
        for (auto& p:paths) n+=sizeof(wstring)+2*p.size();
        return n;
    }
};
extern std::atomic_bool locked;
extern HANDLE stopping;
inline bool stopped() { return stopping && WaitForSingleObject(stopping,0)==WAIT_OBJECT_0; }
bool unlocked();
Network parseStatus(const string&);
Network decodeLocalStatus(string);
Network localStatus(ULONGLONG until);
Network status(ULONGLONG until=0);
bool sendText(const string& key,const string& text);
bool sendFiles(const Payload&,const string&);
wstring cli();
struct Adapter { string ip; ULONG index=0; };
Adapter tailAdapter();
constexpr unsigned short clipPort=43821;
using ClipboardSink=void(*)(HWND,const wstring&);
struct Listener {
    Handle changes{CreateEventW(nullptr,FALSE,TRUE,nullptr)};
    Handle incoming{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    Handle client;
    HANDLE subscription=nullptr;
    SOCKET server=INVALID_SOCKET;
    Adapter local;
    ULONGLONG retry=0;
    Listener();
    ~Listener();
    DWORD timeout() const;
    HANDLE ready() const { return client?client.h:incoming.h; }
    void dispatch(bool rebind,HWND owner,ClipboardSink sink);
};
void tray();
bool locate(RECT&);
bool matchesIcon(wstring);
DWORD dispatchDrop(IDataObject*,const RECT&,const RECT&,POINT,DWORD);
void enqueue(Payload);
void notify(const wchar_t*);
wstring clipboardLabel(const Payload&);
using ClipboardObject=HRESULT (WINAPI*)(IDataObject**);
bool requestClipboard(HWND owner);
void encodeImage(Payload&);
Payload extract(IDataObject*);
void putClipboard(HWND,const wstring&);
string defaultPeer();
void setPeer(const string&);
DWORD hotkey();
bool saveKey(DWORD);
bool installed();
void install(bool);
void collectFiles(bool watch);
string dialog(const Payload* item=nullptr);
int receive();
int run(int,wchar_t**);
}
