// SPDX-License-Identifier: BSD-3-Clause
#include "../../../desktop/common/files.hpp"
#include "../../../desktop/common/workspace.hpp"
#include "../../../desktop/common/theme.hpp"
#include "../../../desktop/common/clipboard.hpp"
#include "queue.hpp"
#include "../common/desktop-status.hpp"
#include "../../../desktop/windows/backend-events.hpp"
#include <cstdio>
#include <cstring>

namespace tn {
void preview(HDC, RECT, UINT, bool);
void verifyWindowResize();
void verifyPeerSelectionStorage();
void verifyDesktopQuit();
void verifyProgressWindow();
void testTaildriveManager(const wstring&);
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

void testBackendEvents()
{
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

void renderPreview(UINT dpi, bool dark, bool zh, int pageWidth=ui::defaultWidth, int pageHeight=ui::sectionHeight(ui::Page::Settings,false))
{
    chinese = zh;
    const int width = MulDiv(pageWidth, dpi, 96);
    const int height = MulDiv(pageHeight, dpi, 96);
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    auto& header = info.bmiHeader;
    header.biSize = sizeof header;
    header.biWidth = width;
    header.biHeight = -height;
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    void* data = nullptr;
    auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    require(bitmap && data);

    auto previous = SelectObject(dc, bitmap);
    preview(dc, {0, 0, width, height}, dpi, dark);
    GdiFlush();
    const auto pixels = static_cast<const DWORD*>(data);
    const auto& theme=dark?ui::dark:ui::light;
    unsigned background=0,sidebar=0,panel=0,good=0,accent=0;
    for(int y=0;y<height;++y)for(int x=0;x<width;++x){
        auto color=pixels[y*width+x]&0xffffff;
        background+=color==theme.bg;sidebar+=color==theme.sidebar;panel+=color==theme.panel;
        good+=color==theme.good;accent+=color==theme.button;
    }
    require(background>100&&sidebar>100&&panel>100&&good>0);
    if(pageHeight>300)require(accent>100);
    require((pixels[MulDiv(10,dpi,96)*width+MulDiv(2,dpi,96)]&0xffffff)==theme.sidebar);
    SelectObject(dc, previous);
    DeleteObject(bitmap);
    DeleteDC(dc);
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
        testLocalStatus();
        testPeerStatus();
        testNetworkPreferences();
        testDesktopUi();
        testSendProgress();
        testKeys();
        testBackendEvents();
        testQueue();
        puts("ok: network, hotkeys and queue");

        step = "archive";
        testArchive();

        step = "image";
        testImage();
        puts("ok: archive, image");

        step = "render";
        testTaildriveManager(outputDir);
        verifyDesktopQuit();
        verifyPeerSelectionStorage();
        verifyWindowResize();
        verifyProgressWindow();
        const bool originalChinese = chinese;
        for (bool zh : {true, false})
            for (bool dark : {true, false})
                for (UINT dpi : {96, 144, 192})
                    renderPreview(dpi, dark, zh);
        for(int width:{ui::minWidth,320,ui::compactBelow-1,ui::compactBelow,ui::compactBelow+1})
            renderPreview(144,false,false,width,ui::minHeight);
        renderPreview(96, true, true, ui::maxPageWidth+320, 720);
        chinese = originalChinese;
        puts("ok: previews");

        puts("PASS windows-native-unit");
        return 0;
    } catch (...) {
        fprintf(stderr, "Failed: %s\n", step);
        return 1;
    }
}
