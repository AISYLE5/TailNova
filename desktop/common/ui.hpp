// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"

namespace tn::ui {
using Text = const NativeChar*;
struct Label {
    Text zh, en;
    Text get() const { return tr(zh, en); }
};

inline constexpr Label select{TN_TEXT("选择"), TN_TEXT("Select")};
inline constexpr Label setKey{TN_TEXT("设置"), TN_TEXT("Set")};
inline constexpr Label change{TN_TEXT("更改…"), TN_TEXT("Change…")};
inline constexpr Label chooseFolder{TN_TEXT("选择接收文件夹"), TN_TEXT("Choose the receive folder")};
inline constexpr Label send{TN_TEXT("发送剪贴板"), TN_TEXT("Send clipboard")};
inline constexpr Label ask{TN_TEXT("每次询问"), TN_TEXT("Ask every time")};
inline constexpr Label offline{TN_TEXT("已保存设备 · 离线"), TN_TEXT("Saved device · offline")};
inline constexpr Label noDevices{TN_TEXT("没有可用的在线设备。"), TN_TEXT("No online devices available.")};
inline constexpr Label autostartFailed{TN_TEXT("无法更新自动启动设置。"), TN_TEXT("Cannot update autostart.")};
inline constexpr Label transferFailed{
    TN_TEXT("发送失败。请检查设备、文件和 Taildrop，重试前请核对已收到的文件。"),
    TN_TEXT("Send failed. Check the device, files and Taildrop. Check what arrived before retrying.")};

// Logical units. The window may grow beyond the centered content column.
constexpr int defaultWidth = 560, compactBelow = 440, minWidth = 280, minHeight = 180, maxPageWidth = 760;
constexpr int compactInset = 12;
constexpr int inset = 24, gap = 12, headerHeight = 84;
enum class Control { Account, Backend, Device, Folder, Drive, Autostart, AppUpdate, CoreUpdate, Shortcut };
struct Row {
    Control control;
    Label label;
    int height;
};
constexpr Row settings[] = {
    {Control::Account, {TN_TEXT("账号"), TN_TEXT("Account")}, 62},
    {Control::Backend, {TN_TEXT("连接内核"), TN_TEXT("Connection backend")}, 66},
    {Control::Device, {TN_TEXT("默认发送设备"), TN_TEXT("Default sending device")}, 60},
    {Control::Folder, {TN_TEXT("接收文件夹"), TN_TEXT("Receive folder")}, 60},
    {Control::Drive, {TN_TEXT("共享文件夹"), TN_TEXT("Shared folders")}, 60},
    {Control::Autostart, {TN_TEXT("开机自启动"), TN_TEXT("Start at boot")}, 52},
    {Control::AppUpdate, {TN_TEXT("TailNova 版本"), TN_TEXT("TailNova version")}, 60},
    {Control::CoreUpdate, {TN_TEXT("Tailscale 内核"), TN_TEXT("Tailscale core")}, 60},
    {Control::Shortcut, {TN_TEXT("设置快捷键"), TN_TEXT("Set shortcut")}, 60},
};
constexpr int cardHeight(const auto& rows) {
    int height = 0;
    for (const auto& row : rows) height += row.height;
    return height;
}
constexpr int contentHeight = headerHeight + cardHeight(settings) + 16;

// GTK negotiates row heights with the theme. Direct2D uses logical pixels.
constexpr int rowHeight(const Row& row, bool compact) {
    return compact && row.control != Control::Autostart ? 96 : row.height;
}
constexpr int pageHeight(bool compact) {
    int h=headerHeight+16;
    for(const auto& row:settings) h+=rowHeight(row,compact);
    return h;
}
template<class View> void layout(View& view, bool compact=false) {
    view.header();
    int y = headerHeight;
    auto card = [&](const auto& rows) {
        int height=0;
        for(const auto& row:rows)height+=rowHeight(row,compact);
        view.card(y,height);
        for (auto row : rows) {
            row.height=rowHeight(row,compact);
            view.row(row, y);
            y += row.height;
        }
        y += gap;
    };
    card(settings);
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

Text appVersion();

enum class State { Loading, Connected, Offline, Failed };
struct Device {
    string key;
    NativeString label; // compact, single-line presentation
    NativeString name, address;
    bool mobile = false;
};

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
    NativeString coreVersion, accountEmail;
    Text accountLabel() const {
        if(signedIn)return accountEmail.empty()?tr(TN_TEXT("已登录"),TN_TEXT("Signed in")):accountEmail.c_str();
        return serviceReady?tr(TN_TEXT("未登录"),TN_TEXT("Not signed in")):tr(TN_TEXT("核心不可用"),TN_TEXT("Core unavailable"));
    }
    Text coreVersionLabel() const { return coreVersion.empty() ? tr(TN_TEXT("版本暂不可用"),TN_TEXT("Version unavailable")) : coreVersion.c_str(); }
    bool signedIn=false;
    bool serviceReady=false, official=false;
    bool busy() const { return state == State::Loading; }
    bool available() const { return state == State::Connected && !devices.empty(); }
    int count() const { return int(devices.size()); }
    const string* destination() const {
        return selected > 0 && selected <= count() ? &devices[selected - 1].key : nullptr;
    }
    int rows(bool sending) const { return sending ? count() : count() + 1 + (selected > count()); }
    Text label(int index, bool sending) const;
    const string* choice(int index, bool sending) const;
};
} // namespace tn::ui
