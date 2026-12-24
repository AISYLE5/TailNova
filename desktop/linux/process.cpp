// SPDX-License-Identifier: BSD-3-Clause
#include "process.hpp"
#include <csignal>
#include <spawn.h>
#include <sys/syscall.h>
#include <sys/wait.h>

extern char** environ;

namespace tn {
namespace {
int spawnedStatus(int status) {
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 1;
}

int openPidfd(pid_t pid) {
#ifdef SYS_pidfd_open
    return int(::syscall(SYS_pidfd_open, pid, 0));
#else
    (void)pid;
    errno = ENOSYS;
    return -1;
#endif
}

} // namespace

ChildProcess spawn(const string& exe, const vector<string>& args, bool inputPipe, bool discardOutput) {
    require(!stopped(), tr("操作已取消。", "Cancelled."));
    Fd inputRead, inputWrite, outputRead, outputWrite;
    auto makePipe = [](Fd& read, Fd& write) {
        int ends[2];
        require(!::pipe2(ends, O_CLOEXEC), tr("无法创建进程管道。", "Cannot create a pipe."));
        read = Fd(ends[0]);
        write = Fd(ends[1]);
    };
    if (inputPipe) makePipe(inputRead, inputWrite);
    if (!discardOutput) makePipe(outputRead, outputWrite);

    posix_spawn_file_actions_t actions;
    auto check = [](int rc) {
        require(!rc, tr("无法准备子进程。", "Cannot prepare the child process."));
    };
    check(posix_spawn_file_actions_init(&actions));
    Finally destroy{[&] { posix_spawn_file_actions_destroy(&actions); }};
    // CLOEXEC closes the original pipe ends after the standard streams are set up.
    if (inputPipe) check(posix_spawn_file_actions_adddup2(&actions, inputRead.get(), STDIN_FILENO));
    else check(posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0));
    if (discardOutput) check(posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0));
    else check(posix_spawn_file_actions_adddup2(&actions, outputWrite.get(), STDOUT_FILENO));
    check(posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO, STDERR_FILENO));

    // posix_spawnp does not modify the argument strings.
    vector<char*> argv;
    argv.reserve(args.size() + 2);
    argv.push_back(const_cast<char*>(exe.c_str()));
    for (const auto& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);
    pid_t pid = -1;
    int error = ::posix_spawnp(&pid, exe.c_str(), &actions, nullptr, argv.data(), environ);
    if (error) throw Error{tr("无法启动 Tailscale CLI：", "Cannot start the Tailscale CLI: ") + string(strerror(error))};
    return {std::move(inputWrite), std::move(outputRead), pid};
}

// Only the waiting thread signals and reaps this child. Its PID cannot be
// reused between the cancellation request and the signal.
ChildProcess::~ChildProcess() {
    if (pid <= 0) return;
    ::kill(pid, SIGKILL);
    while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
}

int ChildProcess::wait(int cancel, int64_t until, std::function<void(string_view)> consume,int transferCancel) {
    Fd handle(openPidfd(pid));
    auto failure = tr("无法等待子进程退出。", "Cannot wait for the child process.");
    bool cancelling = false;
    int code = -1;
    while (pid > 0 || output) {
        auto now = nowMs();
        if (until && now >= until) {
            if (cancelling) throw Error{tr("操作已取消。", "Cancelled.")};
            throw Error{tr("Taildrop 传输超时。", "Taildrop timed out.")};
        }
        int timeout = until ? int(until - now) : -1;
        // Older kernels lack pidfd_open. Check waitpid only on that path.
        if (pid > 0 && !handle && (timeout < 0 || timeout > 250)) timeout = 250;
        pollfd fds[] = {{handle.get(), POLLIN, 0}, {output.get(), POLLIN, 0},
                        {cancelling ? -1 : stopFd(), POLLIN, 0}, {cancelling ? -1 : cancel, POLLIN, 0},
                        {cancelling ? -1 : transferCancel, POLLIN, 0}};
        int result = ::poll(fds, 5, timeout);
        if (result < 0 && errno == EINTR) continue;
        require(result >= 0, failure);
        if (fds[1].revents) {
            char buffer[8192];
            auto n = ::read(output.get(), buffer, sizeof buffer);
            if (n > 0) consume({buffer, size_t(n)});
            else if (!n) output.close();
            else require(errno == EINTR, failure);
        }
        if (pid > 0 && (!handle || fds[0].revents)) {
            int status = 0;
            auto done = ::waitpid(pid, &status, WNOHANG);
            if (done == pid) {
                pid = -1;
                handle.close();
                code = spawnedStatus(status);
            } else if (done < 0 && errno != EINTR) {
                if (errno == ECHILD) pid = -1;
                throw Error{failure};
            }
        }
        if ((fds[2].revents || fds[3].revents || fds[4].revents)&&(pid>0||output)) {
            if (pid > 0) ::kill(pid, SIGTERM);
            cancelling = true;
            until = nowMs() + 2000;
        }
    }
    return cancelling && !code ? -1 : code;
}
} // namespace tn
