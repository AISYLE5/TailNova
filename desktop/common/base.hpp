// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <atomic>
#include <cstdint>
#include <optional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace tn {
using std::string;
using std::string_view;
using std::vector;
#ifdef _WIN32
using NativeString = std::wstring;
using Deadline = unsigned long long;
#define TN_TEXT(s) L##s
#else
using NativeString = string;
using Deadline = int64_t;
#define TN_TEXT(s) s
#endif
using PathList = vector<NativeString>;

using NativeChar = NativeString::value_type;
using NativeView = std::basic_string_view<NativeChar>;
int runApplication(int argc, NativeChar** argv);
constexpr auto title = TN_TEXT("TailNova");
extern std::atomic_bool locked;
bool unlocked();
NativeString cli();
bool autostartEnabled();
void setAutostart(bool enabled);
extern bool chinese;
inline const NativeChar* tr(const NativeChar* zh, const NativeChar* en) { return chinese ? zh : en; }

template<class F> struct Finally {
    F fn;
    ~Finally() { fn(); }
};

struct Shortcut {
    enum Modifier : unsigned { Alt = 1, Ctrl = 2, Shift = 4, Super = 8 };
    unsigned modifiers;
    string_view key;

    string label() const {
        string result;
        if (modifiers & Ctrl) result += "Ctrl+";
        if (modifiers & Alt) result += "Alt+";
        if (modifiers & Shift) result += "Shift+";
        if (modifiers & Super) result += "Super+";
        if (key == "space") result += "Space";
        else if (key.size() == 1 && key[0] >= 'a' && key[0] <= 'z') result += char(key[0] - 32);
        else result += key;
        return result;
    }
};
constexpr Shortcut defaultShortcut{Shortcut::Ctrl | Shortcut::Shift, "space"};

enum class Command { Window, Background, SendClipboard, SendFiles, Quit, Check, Unknown };
inline Command command(int argc, NativeChar** argv) {
    NativeView arg = argc > 1 ? argv[1] : TN_TEXT("--menu");
    if (arg == TN_TEXT("--menu")) return Command::Window;
    if (arg == TN_TEXT("--background")) return Command::Background;
    if (arg == TN_TEXT("--send-clipboard")) return Command::SendClipboard;
    if (arg == TN_TEXT("--send-files") && argc > 2) return Command::SendFiles;
    if (arg == TN_TEXT("--quit")) return Command::Quit;
    if (arg == TN_TEXT("--check")) return Command::Check;
    return Command::Unknown;
}
} // namespace tn
