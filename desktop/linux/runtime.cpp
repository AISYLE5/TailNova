// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <algorithm>
#include <atomic>
#include <sys/eventfd.h>

namespace tn {
std::atomic_bool locked{false};

namespace {
std::atomic_bool stopFlag{false};
} // namespace

Fd makeEvent() {
    Fd event(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
    require(bool(event), tr("无法创建停止事件。", "Cannot create stop event."));
    return event;
}

void signalEvent(int fd) {
    uint64_t one = 1;
    while (::write(fd, &one, sizeof one) < 0 && errno == EINTR) {}
}

int stopFd() {
    static const Fd event = makeEvent();
    return event.get();
}

bool stopped() { return stopFlag.load(std::memory_order_acquire); }
bool unlocked() { return !stopped() && !locked.load(std::memory_order_acquire); }

void waitFd(int fd, short events, int64_t until,int cancel) {
    auto failure = tr("操作已取消或超时。", "Cancelled or timed out.");
    for (;;) {
        require(!stopped(), failure);
        int timeout = -1;
        if (until) {
            int64_t left = until - nowMs();
            require(left > 0, failure);
            timeout = int(std::min<int64_t>(left, 60 * 60 * 1000));
        }
        pollfd fds[3] = {{fd, events, 0}, {stopFd(), POLLIN, 0},{cancel,POLLIN,0}};
        int result = ::poll(fds, 3, timeout);
        if (result < 0) {
            if (errno == EINTR) continue;
            throw Error{failure};
        }
        if(result==0)continue; // Recheck the absolute deadline after a capped poll.
        require(!stopped() && !fds[1].revents && !fds[2].revents, failure);
        if (fds[0].revents & (events | POLLERR | POLLHUP | POLLNVAL)) return;
    }
}

void requestStop() {
    stopFlag.store(true, std::memory_order_release);
    signalEvent(stopFd());
}

void resetRuntime() {
    stopFlag.store(false, std::memory_order_release);
    uint64_t value;
    while (::read(stopFd(), &value, sizeof value) < 0 && errno == EINTR) {}
}
} // namespace tn
