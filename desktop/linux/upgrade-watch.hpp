// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <gio/gio.h>
#include <sys/stat.h>

namespace tn {
inline constexpr char installedGui[]="/usr/lib/tailnova/TailNova";
// Only the real installed executable is watched; tests can exercise the same
// inode/monitor implementation with their own temporary directory.
bool isInstalledGui(string_view executable);
Fd trustedGuiExecutable(const string& path,uid_t owner,struct stat* metadata=nullptr);

class GuiUpgradeWatch {
    GFile* target=nullptr;
    GFileMonitor* monitor=nullptr;
    guint pending=0;
    string path;
    uid_t owner=0;
    struct stat running{};
    std::function<void(Fd)> ready;
    void schedule();
    Fd replacement()const;
public:
    GuiUpgradeWatch()=default;
    GuiUpgradeWatch(const GuiUpgradeWatch&)=delete;
    GuiUpgradeWatch& operator=(const GuiUpgradeWatch&)=delete;
    ~GuiUpgradeWatch(){stop();}
    // All callbacks and lifecycle operations run on the GLib main thread.
    void startInstalled(std::function<void(Fd)> changed);
    bool start(const string& executable,uid_t trustedOwner,const struct stat& original,std::function<void(Fd)> changed);
    void stop();
};
}
