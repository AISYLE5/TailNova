// SPDX-License-Identifier: BSD-3-Clause
// Real loopback HTTP, Taildrop child-process and clipboard-listener tests with
// a mock Tailscale CLI implemented by this executable itself.
#include "receiver.hpp"
#include "transport.hpp"
#include "../../desktop/common/jobs.hpp"
#include <arpa/inet.h>
#include <csignal>
#include <cstdio>
#include <fstream>
#include <future>
#include <mutex>
#include <netinet/in.h>
#include <sys/stat.h>
#include <thread>

using namespace tn;

namespace {
string fixture;
const string phoneIp = "127.0.0.2";
const string localIp = "127.0.0.1";
const string phoneKey = "123:phone";

string readFile(const string& path, size_t limit = 16 * 1024 * 1024) {
    std::ifstream input(path, std::ios::binary);
    require(input.good(), "missing fixture file");
    string data((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    require(data.size() <= limit, "fixture file too large");
    return data;
}

bool waitFile(const string& path, int milliseconds) {
    int64_t until = nowMs() + milliseconds;
    while (nowMs() < until) {
        if (::access(path.c_str(), F_OK) == 0) return true;
        ::usleep(20000);
    }
    return ::access(path.c_str(), F_OK) == 0;
}

void setReceiveTimeout(int fd) {
    timeval timeout{5, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
}

string recvHeader(int fd) {
    string data;
    char byte;
    while (!data.ends_with("\r\n\r\n")) {
        ssize_t n = ::recv(fd, &byte, 1, 0);
        require(n == 1, "header read failed");
        data.push_back(byte);
        require(data.size() <= 1024, "header too large");
    }
    return data;
}

string recvExact(int fd, size_t size) {
    string data;
    char buffer[65536];
    while (data.size() < size) {
        ssize_t n = ::recv(fd, buffer, std::min(sizeof buffer, size - data.size()), 0);
        require(n > 0, "body read failed");
        data.append(buffer, size_t(n));
    }
    return data;
}

int mockCli(int argc, char** argv) {
    const char* dir = g_getenv("TN_NATIVE_DIR");
    if (!dir) return 2;
    string root = dir;
    string args;
    for (int i = 1; i < argc; ++i) args += string(argv[i]) + "\t";
    {
        std::ofstream log(root + "/cli.log", std::ios::app);
        log << args << "\n";
    }
    if (argc >= 4 && string(argv[1]) == "file" && string(argv[2]) == "get") {
        string target = argv[argc - 1];
        g_mkdir_with_parents(target.c_str(), 0700);
        std::ofstream(target + "/collected.txt") << "collected";
        for (int i = 3; i < argc; ++i) {
            if (string(argv[i]) == "--loop") {
                if (target.ends_with("-stubborn")) std::signal(SIGTERM, SIG_IGN);
                std::ofstream(target + "/collector.started") << "started";
                for (;;) ::pause();
            }
        }
        return 0;
    }
    if (argc >= 5 && string(argv[1]) == "file" && string(argv[2]) == "cp") {
        if (g_getenv("TN_TEST_DENY_FILE")) {
            std::fputs("Access denied: file access denied\n", stderr);
            return 1;
        }
        for(int i=3;i<argc;++i)if(string(argv[i]).ends_with("/cancel-input.bin")){
            std::ofstream(root+"/cancel-started")<<"ok";
            for(;;)::pause();
        }
        // More than a pipe buffer. The sender must drain output while writing stdin.
        string progress(256 * 1024, '.');
        if (std::fwrite(progress.data(), 1, progress.size(), stdout) != progress.size()) return 2;
        string name;
        vector<string> paths;
        for (int i = 3; i < argc; ++i) {
            string value = argv[i];
            if (value == "--update-interval") {
                ++i;
            } else if (value == "--name") {
                require(i + 1 < argc, "missing --name value");
                name = argv[++i];
            } else if (value == "-" || value.ends_with(":")) {
                // stdin marker or target
            } else {
                paths.push_back(value);
            }
        }
        struct stat st{};
        bool hasStdin = ::fstat(STDIN_FILENO, &st) == 0 && (S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode));
        if (hasStdin) {
            if (name.empty()) name = "stdin.bin";
            std::ofstream output(root + "/stream-" + name, std::ios::binary | std::ios::trunc);
            char buffer[65536];
            for (;;) {
                ssize_t n = ::read(STDIN_FILENO, buffer, sizeof buffer);
                if (n < 0 && errno == EINTR) continue;
                require(n >= 0, "stdin read failed");
                if (n == 0) break;
                output.write(buffer, n);
            }
        } else {
            for (const auto& path : paths)
                require(::access(path.c_str(), F_OK) == 0, "missing positional input file");
        }
        return 0;
    }
    return 2;
}

void testSendText() {
    resetRuntime();
    Fd server(::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP));
    require(bool(server));
    int reuse = 1;
    ::setsockopt(server.get(), SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(clipPort);
    require(inet_pton(AF_INET, phoneIp.c_str(), &address.sin_addr) == 1);
    require(::bind(server.get(), reinterpret_cast<sockaddr*>(&address), sizeof address) == 0);
    require(::listen(server.get(), 2) == 0);
    const string text = "Linux → 手机\r\n第二行";
    std::promise<void> served;
    std::exception_ptr failure;
    std::thread phone([&] {
        try {
            Fd client(::accept(server.get(), nullptr, nullptr));
            require(bool(client));
            setReceiveTimeout(client.get());
            require(recvHeader(client.get()) == clipHeader(phoneKey, phoneIp, text.size()));
            require(::send(client.get(), readyReply, strlen(readyReply), MSG_NOSIGNAL) == ssize_t(strlen(readyReply)));
            require(recvExact(client.get(), text.size()) == text);
            require(::send(client.get(), acceptedReply, strlen(acceptedReply), MSG_NOSIGNAL) ==
                    ssize_t(strlen(acceptedReply)));
            ::close(client.release());
        } catch (...) {
            failure = std::current_exception();
        }
        served.set_value();
    });
    require(sendText(phoneKey, text));
    require(served.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    phone.join();
    if (failure) std::rethrow_exception(failure);
    require(!sendText("123:missing", text));
    locked.store(true);
    resetRuntime(); // Startup may already have observed a locked session.
    bool rejected = false;
    try {
        (void)sendText(phoneKey, text);
    } catch (const Error&) {
        rejected = true;
    }
    locked.store(false);
    require(rejected);
}

bool driveUntil(std::function<bool()> done, int milliseconds) {
    int64_t until = nowMs() + milliseconds;
    while (nowMs() < until) {
        while (g_main_context_iteration(nullptr, FALSE)) {}
        if (done()) return true;
        ::usleep(10000);
    }
    while (g_main_context_iteration(nullptr, FALSE)) {}
    return done();
}

void clientSendText(string remote, string text, int expectedCode, std::atomic_bool& ok) {
    ok = false;
    Fd client(::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP));
    require(bool(client));
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = 0;
    require(inet_pton(AF_INET, remote.c_str(), &local.sin_addr) == 1);
    require(::bind(client.get(), reinterpret_cast<sockaddr*>(&local), sizeof local) == 0);
    sockaddr_in target{};
    target.sin_family = AF_INET;
    target.sin_port = htons(clipPort);
    require(inet_pton(AF_INET, localIp.c_str(), &target.sin_addr) == 1);
    if (::connect(client.get(), reinterpret_cast<sockaddr*>(&target), sizeof target) != 0) return;
    setReceiveTimeout(client.get());
    auto header = clipHeader("123:pc", localIp, text.size());
    require(::send(client.get(), header.data(), header.size(), MSG_NOSIGNAL) == ssize_t(header.size()));
    if (expectedCode == 0) {
        char byte = 0;
        ssize_t n = ::recv(client.get(), &byte, 1, 0);
        ok = n == 0 || n < 0;
        return;
    }
    string reply = recvHeader(client.get());
    if (expectedCode == 204) {
        require(reply == readyReply);
        require(::send(client.get(), text.data(), text.size(), MSG_NOSIGNAL) == ssize_t(text.size()));
        reply = recvHeader(client.get());
    }
    ok = expectedCode == 204 ? reply == writtenReply : false;
}

void testReceive() {
    resetRuntime();
    std::mutex lock;
    string received;
    std::promise<void> committed;
    ClipboardListener listener(
        [&](const string& text) {
            std::lock_guard guard(lock);
            received = text;
            committed.set_value();
            return true;
        },
        [](const string&) {});
    listener.start();
    const string text = "手机 → Linux\r\n第二行";
    std::atomic_bool firstOk = false;
    std::thread first([&] {
        try {
            clientSendText(phoneIp, text, 204, firstOk);
        } catch (...) {
        }
    });
    require(driveUntil([&] { return firstOk.load(); }, 5000));
    first.join();
    require(firstOk);
    require(committed.get_future().wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    require(received == text);
    // Let the GLib listener handle its after-client idle callback.
    driveUntil([] { return false; }, 150);

    std::atomic_bool rejectedOk = false;
    std::thread second([&] {
        try {
            clientSendText("127.0.0.3", text, 0, rejectedOk);
        } catch (...) {
        }
    });
    require(driveUntil([&] { return rejectedOk.load(); }, 3000));
    // For a rejected source the server closes before sending a response.
    second.join();
    driveUntil([] { return false; }, 150);
    listener.stop();
    require(received == text);
}

void testTransfers() {
    Payload item;
    item.paths = {fixture + "/test & 文本.txt", fixture + "/测试目录"};
    item.png = string("\x89PNG\r\n\x1a\n", 8) + string(64, 'p');
    ProgressBook progressBook;auto progress=progressBook.add(item);
    Job job{item,phoneKey,progress};job.deliver();
    require(progress->snapshot().phase==SendPhase::Complete&&progress->snapshot().confirmed==progress->snapshot().items);
    require(sendFiles(item, "123:desktop"));
    require(!sendFiles(item, "123:missing"));
    string log = readFile(fixture + "/cli.log");
    require(log.find("127.0.0.2:") != string::npos);
    require(log.find("127.0.0.4:") != string::npos);
    require(log.find("test & 文本.txt") != string::npos);
    auto archive = readFile(fixture + "/stream-测试目录.zip");
    require(archive.size() > 100 && archive.starts_with("PK\x03\x04"));
    string pngPath;
    GDir* dir = g_dir_open(fixture.c_str(), 0, nullptr);
    require(dir != nullptr);
    Finally closeDir{[&] { g_dir_close(dir); }};
    while (const char* name = g_dir_read_name(dir)) {
        string entry = name;
        if (entry.starts_with("stream-Clipboard-") && entry.ends_with(".png"))
            pngPath = fixture + "/" + entry;
    }
    require(!pngPath.empty() && readFile(pngPath) == item.png);

    // Cancel the actual in-flight CLI, not just its progress row.
    auto path=fixture+"/cancel-input.bin";std::ofstream(path)<<"fixture";
    Payload cancelItem;cancelItem.paths={path};
    auto cancel=progressBook.add(cancelItem);
    auto transfer=std::async(std::launch::async,[&]{return Job{cancelItem,"123:desktop",cancel}.deliver();});
    require(waitFile(fixture+"/cancel-started",5000));
    progressBook.cancel(cancel->snapshot().id);
    require(transfer.wait_for(std::chrono::seconds(3))==std::future_status::ready&&!transfer.get());
    require(cancel->snapshot().phase==SendPhase::Cancelled);

    // The CLI can close stdin before the writer finishes a large image.
    item.paths.clear();
    item.png.resize(2 * 1024 * 1024, 'p');
    g_setenv("TN_TEST_DENY_FILE", "1", TRUE);
    Finally clear{[] { g_unsetenv("TN_TEST_DENY_FILE"); }};
    bool denied = false;
    try {
        sendFiles(item, "123:desktop");
    } catch (const Error& error) {
        denied = error.why.find("Tailscale") != string::npos;
    }
    require(denied);
}
} // namespace

namespace tn {
// These fixtures must never read or change a real daemon's network preferences.
string localRequest(bool,string_view,Deadline){throw Error{};}
void watchOutgoing(bool,WatchCancel,const OutgoingConsumer&){throw Error{};}
void runNetworkSet(bool,const string&,const string&){throw Error{};}
Network localStatus(int64_t until) {
    require(until > nowMs());
    Network net;
    net.pc = localIp;
    net.identity = "123:pc";
    net.online = true;
    net.peers.push_back({phoneKey, phoneIp, "phone", true});
    net.peers.push_back({"123:desktop", "127.0.0.4", "desktop"});
    return net;
}

Adapter tailAdapter() { return {localIp, 1}; }

string cli() {
    char path[4096]{};
    ssize_t n = ::readlink("/proc/self/exe", path, sizeof path - 1);
    require(n > 0);
    return string(path, size_t(n));
}
} // namespace tn

int main(int argc, char** argv) {
    if (argc > 1 && argv[1] && string(argv[1]).starts_with("file")) return mockCli(argc, argv);
    if (argc != 2) {
        std::fputs("usage: native-integration FIXTURE_DIR\n", stderr);
        return 2;
    }
    fixture = argv[1];
    g_setenv("TN_NATIVE_DIR", fixture.c_str(), TRUE);
    resetRuntime();
    try {
        testSendText();
        puts("ok: clipboard send");
        testReceive();
        puts("ok: clipboard receive");
        testTransfers();
        puts("ok: taildrop archive and stdin transfers");
        for (const auto* suffix : {"loop", "stubborn"}) {
            auto directory = fixture + "/collected-" + suffix;
            string collectorError;
            FileCollector collector(directory, [&](const string& message) { collectorError = message; });
            collector.start();
            require(waitFile(directory + "/collector.started", 3000));
            require(readFile(directory + "/collected.txt") == "collected");
            int64_t begin = nowMs();
            collector.stop();
            require(nowMs() - begin < 3000 && collectorError.empty());
        }
        puts("ok: auto collection lifecycle");
        puts("PASS linux-native-integration");
        return 0;
    } catch (const std::exception& exc) {
        std::fprintf(stderr, "Failed: %s\n", exc.what());
        return 1;
    }
}
