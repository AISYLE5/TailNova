// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/protocol.hpp"
#include <glib-unix.h>
#include <mutex>
#include <thread>
#include <map>
#include <memory>

namespace tn {
class ClipboardListener {
public:
    ClipboardListener(ClipboardCommit commit, std::function<void(const string&)> onError);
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
    struct Client { Fd socket;string remote;std::thread worker;guint after=0; };
    void serve(uint64_t id,const std::shared_ptr<Client>& client,Adapter adapter);
    gboolean afterClient(uint64_t id);
    void interruptClients();

    ClipboardCommit commit;
    std::function<void(const string&)> onError;
    Fd server;
    guint watch = 0, retryId = 0;
    std::mutex stateLock;
    std::map<uint64_t,std::shared_ptr<Client>> clients;
    uint64_t nextClient=0;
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
