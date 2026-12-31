// SPDX-License-Identifier: BSD-3-Clause
#include "../../../desktop/common/files.hpp"
#include "../../../desktop/common/workspace.hpp"
#include "../../../desktop/common/theme.hpp"
#include "../../../desktop/common/clipboard.hpp"
#include "queue.hpp"
#include "../common/desktop-status.hpp"
#include "../common/desktop-ui.hpp"
#include "../../../desktop/windows/backend-events.hpp"
#include "../../../desktop/windows/core-identity.hpp"
#include "../../../desktop/windows/send-request.hpp"
#include <cstdio>
#include <cstring>

namespace tn {
void verifyWorkspace();
void verifyPeerSelectionStorage();
void verifyProgressWindow();
void testTaildriveManager();
}

namespace {
using namespace tn;

wstring outputDir;

Handle createOutput(const wstring& name)
{
    Handle handle(CreateFileW((outputDir + L"\\" + name).c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_NEW, 0, nullptr));
    require(handle);
    return handle;
}

void writeText(const wstring& name, const string& text)
{
    auto handle = createOutput(name);
    writeAll(handle, text.data(), text.size());
}

using namespace tn::test;

void testKeys()
{
    require(validKey(defaultKey));
    require(validKey(0));
    require(validKey(MAKELONG(7, VK_F11)));
    require(!validKey(MAKELONG(4, 'A')));
    require(!validKey(MAKELONG(1, VK_F12)));

}

void testSendScopes(){
    testInteractiveScope();
    SendScope current{"42:pc",string(32,'a')};
    ReceiverScopeState empty{true,false},ready{true,true};
    auto recovery=receiverNotification(R"({"Health":{}})");
    auto peer=receiverNotification(R"({"TailNovaStatusChanged":true})");
    auto transition=receiverNotification(R"({"TailNovaSessionChanged":true})");
    require(empty.refresh(false,recovery)&&empty.refresh(false,peer)&&ready.refresh(false,transition));
    require(!ready.refresh(false,recovery)&&!ready.refresh(false,peer)&&ready.refresh(true,{}));
    require(!empty.refresh(false,receiverNotification(R"({"OutgoingFiles":[]})")));
    const string nonce(32,'d');
    auto framed=scopedRequestPrefix(current,nonce);framed+=L"clipboard";framed+=L'\0';framed+=L"123";framed+=L'\0';
    std::wstring_view wire(framed);
    auto read=readScopedRequest(wire);
    require(read.scope==current&&read.id==nonce&&nextRequestField(wire)==L"clipboard"&&nextRequestField(wire)==L"123"&&wire.empty());
    rejects([&]{scopedRequestPrefix({"42:pc",{}},nonce);});
    rejects([&]{auto bad=std::wstring_view(framed).substr(0,4);readScopedRequest(bad);});
}

void testBackendEvents()
{
    // SCM reports the supervisor PID, while the connected LocalAPI pipe
    // reports its direct child. Do not trust unrelated or renamed processes.
    require(privateCoreChild(12772,24624,24624,12772,L"tailscaled.exe"));
    require(!privateCoreChild(12772,24624,24624,123,L"tailscaled.exe"));
    require(!privateCoreChild(12772,24624,24624,12772,L"other.exe"));
    require(!privateCoreChild(12772,24624,999,12772,L"tailscaled.exe"));
    require(!privateCoreChild(0,24624,24624,0,L"tailscaled.exe"));
    CoreIdentity identity;
    require(identity.observe(identity.epoch,12772,24624)&&identity.matches(24624));
    require(identity.observe(identity.epoch,12772)&&identity.matches(24624));
    require(identity.observe(identity.epoch,12772,24625)&&!identity.matches(24624)&&identity.matches(24625));
    auto epoch=identity.epoch;
    identity.invalidate();
    require(!identity.matches(24625)&&!identity.observe(epoch,12772,24625));
    require(identity.observe(identity.epoch,12772,24624));
    require(identity.observe(identity.epoch,12773)&&!identity.matches(24624));
    require(!identity.observe(identity.epoch,0)&&!identity.matches(24624));
    for(DWORD state:std::array<DWORD,6>{SERVICE_RUNNING,SERVICE_START_PENDING,SERVICE_STOP_PENDING,
            SERVICE_PAUSED,SERVICE_PAUSE_PENDING,SERVICE_CONTINUE_PENDING})
        require(officialServiceActive(state));
    require(!officialServiceActive(SERVICE_STOPPED)&&!officialServiceActive(0)&&!officialServiceActive(MAXDWORD));
    auto original=chinese;
    for(bool zh:{false,true}){
        chinese=zh;
        auto message=ui::conflictMessage();
        require(message.find(L"Stop-Service -Name Tailscale")!=wstring::npos&&
                message.find(L"Start-Service -Name TailNovaCore")!=wstring::npos&&
                message.find(L"Stop-Service -Name Tailscale")<message.find(L"Start-Service -Name TailNovaCore")&&
                message.find(ui::conflictWarning.get())!=wstring::npos);
        require(wstring(ui::coreStartAdvice.get()).find(L"Start-Service -Name TailNovaCore")!=wstring::npos);
    }
    chinese=original;
    // A real, read-only SCM subscription. No service is started or changed.
    BackendEvents events;
    require(WaitForSingleObject(events.signal,0)==WAIT_OBJECT_0);
    bool ready=events.arm();
    auto timeout=events.timeout();
    require(ready?timeout==INFINITE:timeout<=10000);
    // Initial SCM notifications must settle even when a service is missing.
    // Re-subscribing to inventory on each callback keeps this loop awake.
    auto until=GetTickCount64()+2000;
    while(WaitForSingleObject(events.signal,100)==WAIT_OBJECT_0){
        require(GetTickCount64()<until);
        events.refresh();
    }
    SetEvent(events.signal);
    require(WaitForSingleObject(events.signal,0)==WAIT_OBJECT_0);
}

void testQueue()
{
    SendQueue queue;
    require(WaitForSingleObject(queue.ready(), 0) == WAIT_TIMEOUT);
    require(WaitForSingleObject(queue.ready(true), 0) == WAIT_TIMEOUT);

    rejects([&]{queue.push({});}); // empty recipient batches are invalid
    Job fileJob;fileJob.item.paths={L"fixture.dat"};fileJob.recipients={{"123:peer",{}}};
    for (int i = 0; i < 32; ++i) {
        Job job;job.recipients={{"123:peer",{}}};
        job.item.text = std::to_string(i);
        queue.push(std::move(job));
    }
    rejects([&] { queue.push(fileJob); });

    Job job;
    for (int i = 0; i < 32; ++i) {
        require(WaitForSingleObject(queue.ready(true), 0) == WAIT_OBJECT_0);
        require(queue.pop(job, true) && job.item.text == std::to_string(i));
        if (i == 0) rejects([&] { queue.push(fileJob); });
        if (i == 1) {
            queue.push(fileJob);
            Job file;
            require(WaitForSingleObject(queue.ready(), 0) == WAIT_OBJECT_0 && queue.pop(file));
            queue.finish();
        }
        queue.finish(true);
    }
    require(WaitForSingleObject(queue.ready(true), 0) == WAIT_TIMEOUT);
    require(WaitForSingleObject(queue.ready(), 0) == WAIT_TIMEOUT);

    queue.push(fileJob);
    require(WaitForSingleObject(queue.ready(), 0) == WAIT_OBJECT_0 && queue.pop(job));
    queue.finish();
    require(!queue.pop(job));

    job.item.pixels = 34 * 1024 * 1024;
    rejects([&] { queue.push(job); });
}

void testArchive()
{
    rejects([] { tn::Folder folder(L"C:\\"); });
    rejects([] { tn::Folder folder(L"\\\\host\\share"); });

    testAdaptiveArchive(outputDir,[&](const tn::Folder& folder,const wstring&){
        auto handle=createOutput(L"sample.zip");folder.writeTo(handle);
    });
}

void testImage()
{
    Payload item;
    DWORD pixels[6] = {0x112233, 0x55ccff, 0xffffff, 0xdd2299, 0x121212, 0x787878};
    item.bitmap = {CreateBitmap(3, 2, 1, 32, pixels), [](void* handle) { DeleteObject(handle); }};

    encodeImage(item);
    require(item.png.starts_with("\x89PNG\r\n\x1a\n"));
    const auto original=item.png;
    require(checkedPngEnvelope(original));
    encodeImage(item);
    require(item.png==original); // original valid PNG is not re-encoded
    writeText(L"image.png", item.png);
    item.png.back()^=1;
    rejects([&] { encodeImage(item); });

    item.png = "bad";
    rejects([&] { encodeImage(item); });
}

}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 2) {
        fputs("usage: native-tests FIXTURE_DIR\n", stderr);
        return 2;
    }
    outputDir = argv[1];
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    check(OleInitialize(nullptr));
    Finally oleUninitialize{[] { OleUninitialize(); }};

    const char* step = "network, hotkeys and queue";
    try {
        step = "LocalAPI status and inbox parser";
        testLocalStatus();
        step = "peer status";
        testPeerStatus();
        step = "network preferences and bypass rules";
        testNetworkPreferences();
        step = "shared desktop UI";
        testDesktopUi();
        step = "send progress";
        testSendProgress();
        step = "hotkeys";
        testKeys();
        step = "backend SCM events";
        testBackendEvents();
        step = "interactive send scopes";
        testSendScopes();
        step = "send queue";
        testQueue();
        puts("ok: network, hotkeys and queue");

        step = "archive";
        testArchive();

        step = "image";
        testImage();
        puts("ok: archive, image");

        step = "sharing";
        testTaildriveManager();
        step = "peer selection storage";
        verifyPeerSelectionStorage();
        step = "workspace";
        verifyWorkspace();
        step = "progress window";
        verifyProgressWindow();
        puts("PASS windows-native-unit");
        return 0;
    } catch (const Error& error) {
        fprintf(stderr, "Failed: %s\n", step);
        if(error.hasMessage())fprintf(stderr,"%ls\n",error.why);
        return 1;
    } catch (...) {
        fprintf(stderr, "Failed: %s\n", step);
        return 1;
    }
}
