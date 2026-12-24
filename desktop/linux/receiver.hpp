// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <glib-unix.h>
#include <mutex>
#include <thread>

namespace tn {
class ClipboardListener {
public:
    ClipboardListener(std::function<bool(const string&)> commit, std::function<void(const string&)> onError);
    ~ClipboardListener();
    void start();
    void rebind();
    void rebind(const Adapter& current);
    void pause();
    void stop();

    Adapter binding;

private:
    bool stopped_flag = false;
    void retryLater();
    void closeServer();
    void watchServer();
    void cancelRetry();
    gboolean onAccept(gint fd, GIOCondition condition);
    void serve(Fd connection, Adapter adapter, string remote);
    gboolean afterClient();

    std::function<bool(const string&)> commit;
    std::function<void(const string&)> onError;
    Fd server;
    guint watch = 0, retryId = 0;
    guint afterId = 0;
    bool serving = false;
    std::mutex stateLock;
    std::thread worker;
};

class NetlinkWatcher {
public:
    explicit NetlinkWatcher(std::function<void()> onChanged);
    ~NetlinkWatcher();
    void stop();

private:
    gboolean readable(gint fd, GIOCondition condition);
    static gboolean fired(gpointer data);
    std::function<void()> onChanged;
    Fd sock;
    guint source = 0, timer = 0;
};
} // namespace tn
