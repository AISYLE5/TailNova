// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/protocol.hpp"

namespace tn {
struct Socket {
    SOCKET fd;
    explicit Socket(SOCKET s):fd(s) { require(fd!=INVALID_SOCKET); }
    Socket(const Socket&)=delete;
    ~Socket() { if (fd!=INVALID_SOCKET) closesocket(fd); }
};

void collectFiles(HANDLE rebind=nullptr);
} // namespace tn
