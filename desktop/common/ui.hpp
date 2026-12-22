// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"

namespace tn::ui {
using Text = const NativeChar*;
struct Label {
    Text zh, en;
    Text get() const { return tr(zh, en); }
};

inline constexpr Label refresh{TN_TEXT("刷新"), TN_TEXT("Refresh")};
inline constexpr Label change{TN_TEXT("更改…"), TN_TEXT("Change…")};
inline constexpr Label chooseFolder{TN_TEXT("选择收件文件夹"), TN_TEXT("Choose the receive folder")};
inline constexpr Label send{TN_TEXT("发送剪贴板"), TN_TEXT("Send clipboard")};
inline constexpr Label ask{TN_TEXT("每次询问"), TN_TEXT("Ask every time")};
inline constexpr Label offline{TN_TEXT("已保存设备 · 离线"), TN_TEXT("Saved device · offline")};
inline constexpr Label noDevices{TN_TEXT("没有可用的在线设备。"), TN_TEXT("No online devices available.")};
inline constexpr Label autostartFailed{TN_TEXT("无法更新自动启动设置。"), TN_TEXT("Cannot update autostart.")};
inline constexpr Label transferFailed{
    TN_TEXT("发送失败。请检查设备、文件和 Taildrop，重试前请核对已收到的文件。"),
    TN_TEXT("Send failed. Check the device, files and Taildrop. Check what arrived before retrying.")};

// Logical units. The window may grow beyond the centered content column.
constexpr int defaultWidth = 560, minWidth = 440, minHeight = 320, maxPageWidth = 760;
constexpr int inset = 24, gap = 12, headerHeight = 84;
enum class Control { Device, Folder, Autostart, Shortcut, Send };
struct Row {
    Control control;
    Label label;
    int height;
};
constexpr Row settings[] = {
    {Control::Device, {TN_TEXT("默认发送设备"), TN_TEXT("Default device")}, 72},
    {Control::Folder, {TN_TEXT("收件文件夹"), TN_TEXT("Receive folder")}, 60},
    {Control::Autostart, {TN_TEXT("开机自启动"), TN_TEXT("Start at boot")}, 52},
};
constexpr Row clipboard[] = {
    {Control::Shortcut, {TN_TEXT("剪贴板快捷键"), TN_TEXT("Clipboard shortcut")}, 124},
    {Control::Send, send, 66},
};
constexpr int cardHeight(const auto& rows) {
    int height = 0;
    for (const auto& row : rows) height += row.height;
    return height;
}
constexpr int contentHeight = headerHeight + cardHeight(settings) + gap + cardHeight(clipboard) + 16;

// GTK negotiates row heights with the theme. Direct2D uses logical pixels.
template<class View> void layout(View& view) {
    view.header();
    int y = headerHeight;
    auto card = [&](const auto& rows) {
        view.card(y, cardHeight(rows));
        for (const auto& row : rows) {
            view.row(row, y);
            y += row.height;
        }
        y += gap;
    };
    card(settings);
    card(clipboard);
}

enum TrayAction { Open = 1, Send, Separator, Quit };
struct MenuItem { TrayAction action; Label label; };
constexpr MenuItem tray[] = {
    {Open, {TN_TEXT("打开 TailNova"), TN_TEXT("Open TailNova")}},
    {Send, send},
    {Separator, {TN_TEXT(""), TN_TEXT("")}},
    {Quit, {TN_TEXT("退出 TailNova"), TN_TEXT("Quit TailNova")}},
};
template<class Show, class Capture, class Exit>
void activate(int id, Show show, Capture capture, Exit quit) {
    switch (id) {
    case Open: show(); break;
    case Send: capture(); break;
    case Quit: quit(); break;
    }
}

enum class State { Loading, Connected, Offline, Failed };
struct Device { string key; NativeString label; };

// Only real, online destinations live in devices. The settings picker adds
// "Ask every time" before them and, if needed, the saved offline row after.
struct Devices {
    State state = State::Loading;
    NativeString subtitle = tr(TN_TEXT("正在检查 Tailscale…"), TN_TEXT("Checking Tailscale…"));
    vector<Device> devices;
    int selected = 0;

    static Devices load();
    static Devices from(Network net);
    void select(const string& saved);
    Text unavailableReason() const {
        return state == State::Connected ? noDevices.get() : subtitle.c_str();
    }
    bool busy() const { return state == State::Loading; }
    bool available() const { return state == State::Connected && !devices.empty(); }
    int count() const { return int(devices.size()); }
    const string* destination() const {
        return selected > 0 && selected <= count() ? &devices[selected - 1].key : nullptr;
    }
    // A missing or offline default requires an explicit one-time selection.
    template<class Submit, class Pick>
    void sendClipboard(Submit submit, Pick pick) const {
        if (!available()) return;
        if (auto key = destination()) submit(*key);
        else pick();
    }
    int rows(bool sending) const { return sending ? count() : count() + 1 + (selected > count()); }
    Text label(int index, bool sending) const;
    const string* choice(int index, bool sending) const;
};
} // namespace tn::ui
