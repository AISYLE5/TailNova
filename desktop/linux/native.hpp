// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <glib.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

#include "../common/network.hpp"
#include "backend.hpp"

namespace tn {
inline const string defaultAccelerator = [] {
    string result;
    if (defaultShortcut.modifiers & Shortcut::Ctrl) result += "<Control>";
    if (defaultShortcut.modifiers & Shortcut::Alt) result += "<Alt>";
    if (defaultShortcut.modifiers & Shortcut::Shift) result += "<Shift>";
    return result + string(defaultShortcut.key);
}();

inline bool chinese = [] {
    const char* lang = g_getenv("LC_ALL");
    if (!lang || !*lang) lang = g_getenv("LC_MESSAGES");
    if (!lang || !*lang) lang = g_getenv("LANG");
    return lang && g_ascii_strncasecmp(lang, "zh", 2) == 0;
}();

struct Error : std::exception {
    string why;
    explicit Error(string message = {}) : why(std::move(message)) {}
    bool hasMessage() const { return !why.empty(); }
    const char* what() const noexcept override { return why.c_str(); }
};

inline void require(bool ok, string_view why = {}) {
    if (!ok) throw Error{string(why)};
}

struct Fd {
    int value = -1;
    Fd() = default;
    explicit Fd(int fd) : value(fd) {}
    Fd(const Fd&) = delete;
    Fd(Fd&& other) noexcept : value(std::exchange(other.value, -1)) {}
    Fd& operator=(Fd&& other) noexcept {
        close();
        value = std::exchange(other.value, -1);
        return *this;
    }
    ~Fd() { close(); }
    int get() const { return value; }
    explicit operator bool() const { return value >= 0; }
    void close() {
        if (value >= 0) ::close(std::exchange(value, -1));
    }
    int release() { return std::exchange(value, -1); }
};

inline int64_t nowMs() { return g_get_monotonic_time() / 1000; }

bool stopped();
void requestStop();
void resetRuntime();
Fd makeEvent();
void signalEvent(int fd);
int stopFd();
void waitFd(int fd, short events, int64_t until = 0,int cancel=-1);

inline const string& utf8(const string& s) { return s; }
inline const string& nativeString(const string& s) { return s; }
inline bool validUtf8(string_view s) { return g_utf8_validate(s.data(), gssize(s.size()), nullptr); }

using ClipboardCallback = std::function<void(Payload, string)>;
void putClipboard(const string& text);
uint64_t clipboardOffer();
void captureClipboard(ClipboardCallback callback,uint64_t expectedOffer=0,const void* owner=nullptr);
void cancelClipboardCapture(const void* owner);

// Command-line configuration (platform.cpp).
struct Settings {
    PeerKeys selectedPeers;
    string selectionIdentity;
    SendMode sendMode=SendMode::ChooseEachTime;
    string receiveDir;
    string hotkey = defaultAccelerator;
};
Settings loadSettings();
PeerKeys loadAccountSelection(const string& identity);
void saveSettings(const Settings& settings);
string defaultReceiveDir();
string parseAccelerator(const string& accelerator); // NS-style -> XDG trigger "CTRL+SHIFT+space"
string acceleratorLabel(const string& accelerator);

// Application hooks shared by UI and background services (app.cpp).
void showWindow();
void sendClipboardFromUi();
void sendFilesFromUi();
void openReceiveFolderFromUi();
void toggleSendProgress();
void showMessage(const string& body, const string& heading = title, bool error = false);
void quitApplication();

} // namespace tn
