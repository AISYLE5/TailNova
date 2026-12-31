// SPDX-License-Identifier: BSD-3-Clause
#include "../../../desktop/common/files.hpp"
#include "../../../desktop/common/workspace.hpp"
#include "../../../desktop/common/clipboard.hpp"
#include "queue.hpp"
#include "upgrade-watch.hpp"
#include "../common/desktop-status.hpp"
#include "../common/desktop-ui.hpp"
#include "../../../desktop/common/status-events.hpp"
#include "transport.hpp"
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <filesystem>
#include <glib/gstdio.h>
#include <mutex>
#include <sys/stat.h>
#include <sys/wait.h>
#include <iomanip>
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

int testGuiHandoff(bool second){
    // Real GApplication singleton on a private session bus, without requiring
    // a display. The old owner must be released before exec enters a new image.
    constexpr auto name="org.aisyle.TailNova.UpgradeFixture";
    auto* app=g_application_new(name,G_APPLICATION_HANDLES_COMMAND_LINE);
    bool primary=false;
    g_signal_connect(app,"startup",G_CALLBACK(+[](GApplication* a,gpointer){g_application_hold(a);}),nullptr);
    g_signal_connect(app,"command-line",G_CALLBACK(+[](GApplication* a,GApplicationCommandLine* cmd,gpointer data)->gint {
        *static_cast<bool*>(data)=!g_application_command_line_get_is_remote(cmd)&&g_application_get_dbus_connection(a);
        g_application_release(a);g_application_quit(a);return 0;
    }),&primary);
    char* argv[]={const_cast<char*>("TailNova-upgrade-probe"),nullptr};
    auto result=g_application_run(app,1,argv);g_object_unref(app);
    require(!result&&primary);
    auto* bus=g_bus_get_sync(G_BUS_TYPE_SESSION,nullptr,nullptr);require(bus);
    auto* reply=g_dbus_connection_call_sync(bus,"org.freedesktop.DBus","/org/freedesktop/DBus",
        "org.freedesktop.DBus","NameHasOwner",g_variant_new("(s)",name),G_VARIANT_TYPE("(b)"),
        G_DBUS_CALL_FLAGS_NONE,2000,nullptr,nullptr);
    gboolean owned=TRUE;if(reply){g_variant_get(reply,"(b)",&owned);g_variant_unref(reply);}
    g_object_unref(bus);require(!owned);
    if(second){puts("PASS GUI GApplication singleton release and re-exec");return 0;}
    Fd executable(::open("/proc/self/exe",O_PATH|O_CLOEXEC));require(bool(executable));
    char* next[]={argv[0],const_cast<char*>("--gui-upgrade-handoff-next"),nullptr};
    ::fexecve(executable.get(),next,environ);return 1;
}

void testGuiUpgrade(const string& fixture){
    const auto directory=fixture+"/gui-upgrade",path=directory+"/TailNova";
    const auto temporary=path+".dpkg-new",backup=path+".dpkg-old";
    require(g_mkdir(directory.c_str(),0700)==0);
    Finally cleanup{[&]{std::error_code ec;std::filesystem::remove_all(directory,ec);}};
    require(isInstalledGui(installedGui)&&isInstalledGui(string(installedGui)+" (deleted)"));
    require(!isInstalledGui(path)&&!isInstalledGui(string(installedGui)+".dpkg-new"));
    std::filesystem::copy_file("/bin/true",path);
    require(::chmod(path.c_str(),0755)==0);
    struct stat original{};
    require(bool(trustedGuiExecutable(path,getuid(),&original)));
    GuiUpgradeWatch watch;Fd replacement;int replacements=0;
    auto replaced=[&](Fd next){++replacements;replacement=std::move(next);};
    require(watch.start(path,getuid(),original,replaced));
    // Drive the actual GLib local file monitor, not its callback directly.
    auto settle=[&](int millis,bool untilReplacement=false){
        auto end=nowMs()+millis;
        do{
            while(g_main_context_iteration(nullptr,FALSE)){}
            if(untilReplacement&&replacement)return;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }while(nowMs()<end);
    };
    std::filesystem::copy_file("/bin/true",temporary);
    require(::chmod(temporary.c_str(),0755)==0);
    settle(1100);require(!replacement); // .dpkg-new alone must not restart
    require(::rename(path.c_str(),backup.c_str())==0&&::rename(temporary.c_str(),path.c_str())==0);
    require(::rename(path.c_str(),temporary.c_str())==0&&::rename(backup.c_str(),path.c_str())==0);
    settle(1100);require(!replacement); // rolled back to the original inode
    require(::rename(path.c_str(),backup.c_str())==0);
    settle(1100);require(!replacement); // temporarily absent
    require(::symlink(temporary.c_str(),path.c_str())==0&&!trustedGuiExecutable(path,getuid()));
    require(::unlink(path.c_str())==0);
    require(::chmod(temporary.c_str(),0777)==0&&!trustedGuiExecutable(temporary,getuid()));
    require(::chmod(temporary.c_str(),04755)==0&&!trustedGuiExecutable(temporary,getuid()));
    require(::chmod(temporary.c_str(),0755)==0);
    require(::chmod(directory.c_str(),0777)==0&&!trustedGuiExecutable(temporary,getuid()));
    require(::chmod(directory.c_str(),0700)==0);
    require(::rename(temporary.c_str(),path.c_str())==0);
    settle(4000,true);
    struct stat next{},installed{};
    require(replacements==1&&replacement&&::fstat(replacement.get(),&next)==0&&::stat(path.c_str(),&installed)==0&&
        next.st_dev==installed.st_dev&&next.st_ino==installed.st_ino&&next.st_ino!=original.st_ino);
    require(::unlink(path.c_str())==0); // the pinned, verified inode survives replacement
    auto child=::fork();require(child>=0);
    if(!child){
        char* args[]={const_cast<char*>("TailNova-upgrade-probe"),nullptr};
        ::fexecve(replacement.get(),args,environ);::_exit(111);
    }
    int status=0;require(::waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);
    // A regular quit cancels an already-pending initial replacement check.
    std::filesystem::copy_file("/bin/true",path);require(::chmod(path.c_str(),0755)==0);
    require(watch.start(path,getuid(),original,replaced));watch.stop();
    settle(1100);require(replacements==1);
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
    rejects([&]{queue.push({});});
    for (int i = 0; i < 32; ++i) {
        Job job;job.recipients={{"123:peer",{}}};
        job.item.text = std::to_string(i);
        queue.push(std::move(job));
    }
    Job extra;extra.recipients={{"123:peer",{}}};
    extra.item.text = "overflow";
    rejects([&] { queue.push(extra); });
    Job fileExtra;fileExtra.item.paths={"overflow.dat"};fileExtra.recipients={{"123:peer",{}}};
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

    ProgressBook book;
    Job stale;stale.item.paths={"queued.dat"};
    auto task=book.add(stale.item);
    stale.recipients={{"123:peer",task}};
    bool notified=false;
    SendQueue failing([](const Job& job){job.deliver();},[&](const string&){
        std::lock_guard guard(lock);notified=true;changed.notify_all();
    });
    failing.start();failing.push(std::move(stale));
    {
        std::unique_lock guard(lock);
        require(changed.wait_for(guard,std::chrono::seconds(5),[&]{return notified;}));
    }
    failing.stop();
    require(task->snapshot().phase==SendPhase::Failed&&book.listing().queued==0);

    SendQueue memory([](const Job&) {}, [](const string&) {});
    memory.start();
    Job large;large.recipients={{"123:peer",{}}};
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
    Job fileJob;fileJob.item.paths={"large.dat"};fileJob.recipients={{"123:peer",{}}};parallel.push(std::move(fileJob));
    {
        std::unique_lock guard(lock);
        require(changed.wait_for(guard,std::chrono::seconds(5),[&]{return fileStarted;}));
    }
    Job textJob;textJob.item.text="small";textJob.recipients={{"123:peer",{}}};parallel.push(std::move(textJob));
    bool concurrent=false;
    {
        std::unique_lock guard(lock);
        concurrent=changed.wait_for(guard,std::chrono::seconds(5),[&]{return textDone;});
        releaseFile=true;
    }
    changed.notify_all();parallel.stop();require(concurrent);
    require(receiverNotification(R"({"State":3})").status);
    require(receiverNotification(R"({"TailNovaStatusChanged":true})").status);
    require(!receiverNotification(R"({"OutgoingFiles":[{"name":"State"}],"msg":"Prefs"})").status);
}

void testKilledReceive(const string& fixture){
    auto inbox=fixture+"/crash-inbox";require(g_mkdir_with_parents(inbox.c_str(),0700)==0);
    for(bool afterRename:{false,true}){
        auto journal=fixture+"/crash-record-"+std::to_string(afterRename);
        auto name=afterRename?"published":"partial";
        pid_t child=::fork();require(child>=0);
        if(child==0){
            try{
                Receipt task;task.id=string(64,'a');
                receiveFileTransaction(inbox,name,[&](const LocalSink& sink){
                    sink("received-content");
                    if(!afterRename)::_exit(0);
                },task,[&](const Receipt& r){
                    if(r.committed)::_exit(0); // publication succeeded, committed journal not persisted
                    std::ofstream out(journal,std::ios::trunc);
                    out<<std::quoted(r.directory)<<' '<<std::quoted(r.temp)<<' '<<std::quoted(r.target)<<' '<<
                        r.stamp.volume<<' '<<r.stamp.id<<' '<<r.stamp.size<<' '<<r.stamp.modified<<' '<<
                        r.stamp.changed<<' '<<r.directoryStamp.volume<<' '<<r.directoryStamp.id;
                    out.flush();require(bool(out));
                });
            }catch(...){}
            ::_exit(1);
        }
        int status=0;require(::waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);
        Receipt r;r.id=string(64,'a');r.directoryStamp.directory=true;
        std::ifstream in(journal);
        require(bool(in>>std::quoted(r.directory)>>std::quoted(r.temp)>>std::quoted(r.target)>>
            r.stamp.volume>>r.stamp.id>>r.stamp.size>>r.stamp.modified>>r.stamp.changed>>
            r.directoryStamp.volume>>r.directoryStamp.id));
        if(!afterRename)require(std::filesystem::exists(std::filesystem::path(inbox)/r.temp));
        require(recoverReceipt(r)==(afterRename?Recovery::Published:Recovery::Retry));
        require(!std::filesystem::exists(std::filesystem::path(inbox)/r.temp));
        require(std::filesystem::exists(std::filesystem::path(inbox)/name)==afterRename);
    }
    puts("ok: actual process kill recovery before and after durable publication");
}
void testArchive(const string& fixture) {
    testKilledReceive(fixture);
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
    // A change after directory discovery must never follow an intermediate link.
    auto root=fixture+"/race-case",outside=fixture+"/race-outside";
    require(g_mkdir_with_parents((root+"/sub").c_str(),0700)==0&&g_mkdir_with_parents(outside.c_str(),0700)==0);
    std::ofstream(root+"/sub/secret")<<"selected";
    std::ofstream(outside+"/secret")<<"OUTSIDE-SENSITIVE-CONTENT";
    Folder race(root);string output;bool swapped=false;
    rejects([&]{race.writeTo([&](string_view bytes){
        output+=bytes;
        if(!swapped){swapped=true;require(::rename((root+"/sub").c_str(),(root+"/prior").c_str())==0);
            require(::symlink(outside.c_str(),(root+"/sub").c_str())==0);}
    });});
    require(swapped&&output.find("OUTSIDE-SENSITIVE-CONTENT")==string::npos);
    auto collisions=fixture+"/zip-case";
    require(g_mkdir_with_parents(collisions.c_str(),0700)==0);
    std::ofstream(collisions+"/a")<<"one";std::ofstream(collisions+"/A")<<"two";
    Folder colliding(collisions);rejects([&]{colliding.writeTo([](string_view){});});
    // A multi-recipient batch must preserve one snapshot even as the source changes.
    auto input=fixture+"/shared-input";std::ofstream(input)<<"original";
    auto prepared=prepareFile(input,true,[]{});
    std::ofstream(input,std::ios::trunc)<<"changed!";
    seekInput(prepared.spool,0);unsigned char bytes[8]{};
    require(readEntry(prepared.spool,bytes,sizeof bytes)==8&&string_view(reinterpret_cast<char*>(bytes),8)=="original");

}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && !(argc==3 && string_view(argv[2])=="--archive-only")) {
        std::fputs("usage: native-tests FIXTURE_DIR\n", stderr);
        return 2;
    }
    try {
        if(argc==2&&string_view(argv[1])=="--gui-upgrade-handoff")return testGuiHandoff(false);
        if(argc==2&&string_view(argv[1])=="--gui-upgrade-handoff-next")return testGuiHandoff(true);
        resetRuntime();
        if(argc==3){testArchive(argv[1]);puts("PASS linux-native-archive");return 0;}
        static_assert(officialConflict("active")&&officialConflict("activating"));
        static_assert(officialConflict("deactivating")&&officialConflict("reloading"));
        static_assert(officialConflict("refreshing")&&officialConflict("maintenance"));
        static_assert(!officialConflict("inactive")&&!officialConflict("failed"));
        static_assert(!officialConflict("")&&!officialConflict("enabled")&&!officialConflict("active-extra"));
        static_assert(!officialConflict("ActiveState=active")&&!officialConflict("inactive\nUnitFileState=enabled"));
        testLocalStatus();
        testPeerStatus();
        testNetworkPreferences();
        testDesktopUi();
        testSendProgress();
        testInteractiveScope();
        testAccelerators();
        testGuiUpgrade(argv[1]);
        puts("ok: installed executable replacement, rollback, safe handoff and quit cancellation");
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
