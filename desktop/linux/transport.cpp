// SPDX-License-Identifier: BSD-3-Clause
#include "../common/files.hpp"
#include "process.hpp"
#include "transport.hpp"
#include <csignal>
#include <pthread.h>
#include <glib/gstdio.h>

namespace tn {
Stream::Stream(SocketId socket, Deadline deadline) : fd(socket), until(deadline) {}

void Stream::wait(short events) { waitFd(fd, events, until); }

void sendConnected(const Adapter& local, const Peer& peer, const string& text, Deadline until) {
    Fd client(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_TCP));
    require(bool(client));
    bindSocket(client.get(), local, 0);
    Stream(client.get(), until).sendClipboard(peer, text);
}

void randomBytes(unsigned char (&bytes)[16]) {
    for (auto& byte : bytes) byte = uint8_t(g_random_int());
}

void runFileCp(const PathList& command, TransferInput input) {
    TransferOutput output;
    string diagnostic;
    std::exception_ptr writeError;
    Fd cancel = input ? makeEvent() : Fd{};
    std::thread writer;
    Finally join{[&] { if (writer.joinable()) writer.join(); }};
    auto child = spawn(cli(), command, bool(input), false);
    if (input) {
        writer = std::thread([&, pipe = std::move(child.input)]() mutable {
            try {
                // A CLI that exits early must fail this transfer, not terminate the GUI.
                sigset_t blocked;
                sigemptyset(&blocked);
                sigaddset(&blocked, SIGPIPE);
                require(pthread_sigmask(SIG_BLOCK, &blocked, nullptr) == 0);
                input.writeTo(pipe.get());
            } catch (...) {
                writeError = std::current_exception();
                signalEvent(cancel.get());
            }
            pipe.close();
        });
    }
    int code = child.wait(cancel.get(), nowMs() + transferTimeoutMs, [&](string_view chunk) {
        if (diagnostic.size() < 256) diagnostic.append(chunk.substr(0, 256 - diagnostic.size()));
        output.consume(chunk);
    });
    if (writer.joinable()) writer.join();
    if (code && diagnostic.find("file access denied") != string::npos)
        throw Error{tr("当前用户没有 Taildrop 文件权限，请检查 Tailscale 操作员设置。",
                       "Taildrop access denied. Check the Tailscale operator setting.")};
    if (writeError) std::rethrow_exception(writeError);
    require(code == 0 && !output.failed);
}

FileCollector::FileCollector(string directory, std::function<void(const string&)> onError)
    : directory(std::move(directory)), onError(std::move(onError)) {}

FileCollector::~FileCollector() { stop(); }

void FileCollector::start() {
    if (worker.joinable()) return;
    cancel = makeEvent();
    worker = std::thread([this] { run(); });
}

void FileCollector::stop() {
    if (!worker.joinable()) return;
    signalEvent(cancel.get());
    worker.join();
    cancel.close();
}

void FileCollector::run() {
    pollfd events[] = {{cancel.get(), POLLIN, 0}, {stopFd(), POLLIN, 0}};
    auto stopping = [&](int timeout) {
        int result;
        do { result = ::poll(events, 2, timeout); } while (result < 0 && errno == EINTR);
        return result != 0;
    };
    while (!stopping(0)) {
        try {
            require(g_mkdir_with_parents(directory.c_str(), 0700) == 0,
                    tr("无法创建收件目录。", "Cannot create the receive folder."));
            auto child = spawn(cli(), collectCommand(directory), false, true);
            child.wait(cancel.get());
            if (!stopping(0) && onError)
                onError(tr("Taildrop 自动收件进程已退出，将自动重试。", "Taildrop auto-receive exited; retrying."));
        } catch (const std::exception& exc) {
            if (!stopping(0) && onError) onError(exc.what());
        }
        if (stopping(collectorRetryMs)) return;
    }
}
} // namespace tn
