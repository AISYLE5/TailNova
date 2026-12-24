// SPDX-License-Identifier: BSD-3-Clause
#include "../../../desktop/common/files.hpp"
#include "../../../desktop/common/workspace.hpp"
#include "../../../desktop/common/clipboard.hpp"
#include "queue.hpp"
#include "../common/desktop-status.hpp"
#include "../../../desktop/common/status-events.hpp"
#include "transport.hpp"
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <glib/gstdio.h>
#include <mutex>
#include <sys/stat.h>
#include <thread>

using namespace tn;

namespace {
using namespace tn::test;

void testAccelerators() {
    require(parseAccelerator(defaultAccelerator) == "CTRL+SHIFT+space");
    require(acceleratorLabel(defaultAccelerator) == "Ctrl+Shift+Space");
    require(parseAccelerator("<Alt>F1") == "ALT+F1");
    require(parseAccelerator("") == "");
    require(parseAccelerator("<Hyper>a") == "");
    require(parseAccelerator("bad<") == "");
}

void testQueue() {
    std::mutex lock;
    std::condition_variable changed;
    bool release = false;
    vector<string> delivered;
    SendQueue queue(
        [&](const Job& job) {
            std::unique_lock guard(lock);
            changed.wait(guard, [&] { return release; });
            delivered.push_back(job.item.text);
            changed.notify_all();
        },
        [](const string&) {});
    queue.start();
    for (int i = 0; i < 32; ++i) {
        Job job;
        job.item.text = std::to_string(i);
        queue.push(std::move(job));
    }
    Job extra;
    extra.item.text = "overflow";
    rejects([&] { queue.push(extra); });
    Job fileExtra;fileExtra.item.paths={"overflow.dat"};
    rejects([&]{queue.push(fileExtra);}); // shared 32-job limit across lanes
    {
        std::lock_guard guard(lock);
        release = true;
    }
    changed.notify_all();
    {
        std::unique_lock guard(lock);
        require(changed.wait_for(guard, std::chrono::seconds(5), [&] { return delivered.size() == 32; }));
    }
    queue.stop();
    require(delivered.size() == 32);
    for (size_t i = 0; i < delivered.size(); ++i) require(delivered[i] == std::to_string(i));
    queue.stop();

    SendQueue memory([](const Job&) {}, [](const string&) {});
    memory.start();
    Job large;
    for (int i = 0; i < 5; ++i) large.item.text.append(30 * 1024 * 1024, 'x');
    rejects([&] { memory.push(std::move(large)); });
    memory.stop();

    bool fileStarted=false,textDone=false,releaseFile=false;
    SendQueue parallel([&](const Job& job){
        std::unique_lock guard(lock);
        if(!job.item.paths.empty()){fileStarted=true;changed.notify_all();changed.wait(guard,[&]{return releaseFile;});}
        else {textDone=true;changed.notify_all();}
    },[](const string&){});
    parallel.start();
    Job fileJob;fileJob.item.paths={"large.dat"};parallel.push(std::move(fileJob));
    {
        std::unique_lock guard(lock);
        require(changed.wait_for(guard,std::chrono::seconds(5),[&]{return fileStarted;}));
    }
    Job textJob;textJob.item.text="small";parallel.push(std::move(textJob));
    bool concurrent=false;
    {
        std::unique_lock guard(lock);
        concurrent=changed.wait_for(guard,std::chrono::seconds(5),[&]{return textDone;});
        releaseFile=true;
    }
    changed.notify_all();parallel.stop();require(concurrent);
    require(statusNotification(R"({"State":3})"));
    require(statusNotification(R"({"PeerChangedPatch":[{"Online":true}]})"));
    require(!statusNotification(R"({"OutgoingFiles":[{"name":"State"}],"msg":"Prefs"})"));
}

void testArchive(const string& fixture) {
    rejects([] { Folder folder("/"); });
    testAdaptiveArchive(fixture,[](const Folder& folder,const string& output){
        Fd file(::open(output.c_str(),O_CREAT|O_TRUNC|O_WRONLY|O_CLOEXEC,0600));
        require(bool(file));folder.writeTo(file.get());
        struct stat st{};require(::fstat(file.get(),&st)==0&&st.st_size>0);
    });

    string linkDir = fixture + "/link-case";
    require(g_mkdir(linkDir.c_str(), 0700) == 0 || errno == EEXIST);
    string linked = linkDir + "/file.txt";
    {
        std::ofstream(linked) << "content";
    }
    require(::symlink(linked.c_str(), (linkDir + "/link").c_str()) == 0);
    Fd sink(::open((fixture + "/link-case.zip").c_str(), O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0600));
    require(bool(sink));
    Folder linkedFolder(linkDir);
    rejects([&] { linkedFolder.writeTo(sink.get()); });
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fputs("usage: native-tests FIXTURE_DIR\n", stderr);
        return 2;
    }
    try {
        resetRuntime();
        static_assert(classifyUnit("loaded","active","enabled")==CoreUnit::Running);
        static_assert(classifyUnit("loaded","inactive","disabled")==CoreUnit::Stopped);
        static_assert(classifyUnit("not-found","inactive","")==CoreUnit::Blocked);
        static_assert(classifyUnit("masked","inactive","masked")==CoreUnit::Blocked);
        static_assert(classifyUnit("masked","active","masked")==CoreUnit::Unknown);
        static_assert(classifyUnit("masked","inactive","masked-runtime")==CoreUnit::Unknown);
        static_assert(classifyUnit("loaded","activating","enabled")==CoreUnit::Changing);
        static_assert(classifyUnit("loaded","deactivating","enabled")==CoreUnit::Changing);
        static_assert(classifyUnit("loaded","failed","enabled")==CoreUnit::Stopped);
        static_assert(classifyBackend(CoreUnit::Running,CoreUnit::Blocked)==Backend::Official);
        static_assert(classifyBackend(CoreUnit::Blocked,CoreUnit::Running)==Backend::Private);
        static_assert(classifyBackend(CoreUnit::Blocked,CoreUnit::Stopped)==Backend::Unavailable);
        static_assert(classifyBackend(CoreUnit::Running,CoreUnit::Stopped)==Backend::Unavailable);
        static_assert(classifyBackend(CoreUnit::Running,CoreUnit::Running)==Backend::Unavailable);
        testLocalStatus();
        testPeerStatus();
        testNetworkPreferences();
        testDesktopUi();
        testSendProgress();
        testAccelerators();
        puts("ok: status and accelerators");
        testQueue();
        puts("ok: queue");
        testArchive(argv[1]);
        puts("ok: archive");
        puts("PASS linux-native-unit");
        return 0;
    } catch (const std::exception& exc) {
        std::fprintf(stderr, "Failed: %s\n", exc.what());
        return 1;
    }
}
