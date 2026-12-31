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
#include <functional>
#include <utility>

#include "../common/network.hpp"
#include "../common/status-events.hpp"

namespace tn {
enum class Backend { Private, Unavailable };
Backend activeBackend();
// Only live SCM states indicate a potential network conflict. A stopped
// service's configured startup mode is deliberately irrelevant.
constexpr bool officialServiceActive(DWORD state){
    switch(state){
    case SERVICE_START_PENDING: case SERVICE_STOP_PENDING: case SERVICE_RUNNING:
    case SERVICE_CONTINUE_PENDING: case SERVICE_PAUSE_PENDING: case SERVICE_PAUSED:
        return true;
    default:return false;
    }
}
bool officialServiceConflict();
std::pair<string,string> receiverScope();
Backend cachedBackend();
void maintainCoreSession(HANDLE rebind,std::atomic_bool& attached,HANDLE fileChanged,HANDLE listenerChanged,
                         const std::function<void(bool)>& publishing);
void watchStatusEvents(HANDLE cancel,const std::function<void(StatusEvent,bool)>& notify);
using std::wstring;
using Microsoft::WRL::ComPtr;
constexpr auto guardName = L"Local\\TailNova.Clipboard";
constexpr auto stopName = L"Local\\TailNova.Clipboard.Stop";
constexpr auto shortcutName = L"TailNova.Clipboard.Shortcut";
constexpr auto fieldName = L"TailNova.Clipboard.ShortcutField";
static_assert(MOD_ALT == Shortcut::Alt && MOD_CONTROL == Shortcut::Ctrl && MOD_SHIFT == Shortcut::Shift);
static_assert(defaultShortcut.key == "space");
constexpr DWORD defaultKey = (VK_SPACE << 16) | defaultShortcut.modifiers;
inline bool chinese = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
struct Error {
    const wchar_t* why = nullptr;
    bool hasMessage() const { return why && *why; }
};
inline void require(bool ok, const wchar_t* why = nullptr) { if (!ok) throw Error{why}; }
inline void check(HRESULT hr) { require(SUCCEEDED(hr)); }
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
    return !code || (m<=7 && (m&3) && ((k>='0'&&k<='9') || (k>='A'&&k<='Z') || k==VK_SPACE || (k>=VK_F1&&k<=VK_F11)));
}
extern HANDLE stopping;
inline bool stopped() { return stopping && WaitForSingleObject(stopping,0)==WAIT_OBJECT_0; }
inline Deadline nowMs() { return GetTickCount64(); }
inline wstring nativeString(const string& s) { return wide(s); }
inline bool validUtf8(string_view s) {
    return s.empty()||MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0)>0;
}
void notify(const wchar_t*);
using ClipboardObject=HRESULT (WINAPI*)(IDataObject**);
void encodeImage(Payload&);
void putClipboard(HWND,const wstring&);
PeerKeys selectedPeers(const string& identity);
void setSelectedPeers(const string& identity,const PeerKeys&);
SendMode sendMode();
void setSendMode(SendMode);
DWORD hotkey();
bool saveKey(DWORD);
string receiveDir();
void setReceiveDir(const string& dir);
void ensureReceiver();
void dialog();
bool sessionAvailable();
bool sessionActive();
wstring executablePath();
bool activateGui();
constexpr UINT setupQuitMessage=WM_APP+93;
constexpr UINT backendChangedMessage=WM_APP+94;
constexpr UINT conflictChangedMessage=WM_APP+95;
constexpr UINT receiveDirChangedMessage=WM_APP+95;
void requestSettingsExit();
void quitDesktop();
void stopReceiver();
enum class SetupNext { Done, OpenApp, Failed };
enum class SetupAction { Open, Pin };
SetupNext afterSetup(bool broker,SetupAction action,const wstring& token);
}
