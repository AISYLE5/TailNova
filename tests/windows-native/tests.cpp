// SPDX-License-Identifier: BSD-3-Clause
#include "../../desktop/common/files.hpp"
#include "../../desktop/common/ui.hpp"
#include "../../desktop/common/clipboard.hpp"
#include "queue.hpp"
#include "tray.hpp"
#include <cstdio>

namespace tn {
void preview(HDC, RECT, UINT, bool);
void verifyWindowResize();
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

template <class F>
void rejects(F&& action)
{
    try {
        action();
    } catch (const Error&) {
        return;
    }
    throw Error{};
}

#include "../desktop-status.hpp"

void testKeys()
{
    require(validKey(defaultKey));
    require(validKey(0));
    require(validKey(MAKELONG(7, VK_F11)));
    require(!validKey(MAKELONG(4, 'A')));
    require(!validKey(MAKELONG(1, VK_F12)));

}

void testTrayGesture()
{
    using namespace traydrop;
    // An ordinary click, tray reorder, system window move, or cancelled drag
    // must not activate a drop slot; a real WinEvent drag starts immediately.
    Gesture gesture;
    gesture.begin({120,130},false);
    require(!gesture.update({124,134},4,4,false,false));
    require(gesture.update({125,134},4,4,false,false));
    gesture.cancel();
    require(!gesture.update({900,900},4,4,true,false));
    gesture.clear();gesture.begin({120,130},true);
    require(!gesture.update({900,900},4,4,true,false));
    gesture.clear();gesture.begin({120,130},false);
    require(!gesture.update({150,160},4,4,false,true));
    require(gesture.cancelled && !gesture.update({170,180},4,4,false,false));
    gesture.clear();gesture.begin({120,130},false);
    require(gesture.update({120,130},4,4,true,false));
    require(gesture.update({130,160},4,4,false,true));
    gesture.clear();require(!gesture.tracking && !gesture.dragging && !gesture.cancelled);

    // Real physical coordinates at 150% DPI, plus a left-hand monitor.
    const RECT tray{1901,1368,2560,1440},icon{1949,1368,1997,1440};
    require(contains(tray,icon));
    require(!contains(tray,{1901,1528,1949,1600})); // hidden overflow icon
    require(!contains(tray,{1299,912,1331,960})); // DPI-virtualized coordinates
    require(contains({-1920,0,-1200,60},{-1800,0,-1752,60}));
    require(nearRect(icon,{1930,1400},approach(icon)) && !nearRect(icon,{1850,1400},approach(icon)));
    require(effect(true,true,icon,{1949,1368},DROPEFFECT_COPY)==DROPEFFECT_COPY);
    require(effect(true,true,icon,{1997,1400},DROPEFFECT_COPY)==DROPEFFECT_NONE);
    require(effect(true,true,icon,{1960,1400},DROPEFFECT_MOVE)==DROPEFFECT_NONE);
    require(effect(false,true,icon,{1960,1400},DROPEFFECT_COPY)==DROPEFFECT_NONE);
    require(effect(true,false,icon,{1960,1400},DROPEFFECT_COPY)==DROPEFFECT_NONE);
    require(sameTarget(icon,{1951,1368,1999,1440},{1970,1400}));
    require(!sameTarget(icon,{1997,1368,2045,1440},{1999,1400}));
    require(!sameTarget(icon,{1951,1368,1999,1440},{1950,1400}));
}

void testQueue()
{
    SendQueue queue;
    require(WaitForSingleObject(queue.ready, 0) == WAIT_TIMEOUT);

    for (int i = 0; i < 32; ++i) {
        Job job;
        job.item.text = std::to_string(i);
        queue.push(std::move(job));
    }
    rejects([&] { queue.push({}); });

    Job job;
    for (int i = 0; i < 32; ++i) {
        require(WaitForSingleObject(queue.ready, 0) == WAIT_OBJECT_0);
        require(queue.pop(job) && job.item.text == std::to_string(i));
        if (i == 0) rejects([&] { queue.push({}); });
        queue.finish();
    }
    require(WaitForSingleObject(queue.ready, 0) == WAIT_TIMEOUT);

    queue.push({});
    require(WaitForSingleObject(queue.ready, 0) == WAIT_OBJECT_0 && queue.pop(job));
    queue.finish();
    require(!queue.pop(job));

    job.item.pixels = 34 * 1024 * 1024;
    rejects([&] { queue.push(job); });
}

void testArchive()
{
    rejects([] { tn::Folder folder(L"C:\\"); });
    rejects([] { tn::Folder folder(L"\\\\host\\share"); });

    tn::Folder folder(outputDir + L"\\测试目录");
    require(folder.name == L"测试目录.zip");
    auto handle = createOutput(L"sample.zip");
    folder.writeTo(handle);
}

void testImage()
{
    Payload item;
    DWORD pixels[6] = {0x112233, 0x55ccff, 0xffffff, 0xdd2299, 0x121212, 0x787878};
    item.bitmap = {CreateBitmap(3, 2, 1, 32, pixels), [](void* handle) { DeleteObject(handle); }};

    encodeImage(item);
    require(item.png.starts_with("\x89PNG\r\n\x1a\n"));
    encodeImage(item);
    writeText(L"image.png", item.png);

    item.png = "bad";
    rejects([&] { encodeImage(item); });
}

void renderPreview(UINT dpi, bool dark, bool zh, int pageWidth=ui::defaultWidth, int pageHeight=ui::contentHeight)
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
    // The status dot may be green/red. Everything else in our actual bitmap,
    // including button text, toggles and anti-aliased edges, must be gray.
    const int pad=pageWidth<ui::compactBelow?ui::compactInset:ui::inset;
    const int dotLeft=std::max(0,pageWidth-ui::maxPageWidth)/2+pad;
    bool chromaticStatus=false;
    for(int y=0;y<height;++y)for(int x=0;x<width;++x){
        DWORD c=pixels[y*width+x];
        if(GetRValue(c)==GetGValue(c) && GetGValue(c)==GetBValue(c))continue;
        require(x>=MulDiv(dotLeft-1,dpi,96) && x<=MulDiv(dotLeft+7,dpi,96) &&
                y>=MulDiv(52,dpi,96) && y<=MulDiv(60,dpi,96));
        chromaticStatus=true;
    }
    require(chromaticStatus);
    // Sample both card edges and gutters, including a centered, capped layout.
    auto color = [&](int x) {
        return pixels[MulDiv(ui::headerHeight + 36, dpi, 96) * width + MulDiv(x, dpi, 96)] & 0xffffff;
    };
    int edge = std::max(0, pageWidth - ui::maxPageWidth) / 2 + pad;
    require(color(edge - 6) == color(0) && color(pageWidth - edge + 6) == color(0));
    require(color(edge + 6) != color(0) && color(pageWidth - edge - 6) != color(0));
    // The settings glyph lies directly on the card. No separate white tile.
    if(pageWidth>=ui::compactBelow)require(color(edge+16)==color(edge+6));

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
        testQueue();
        step = "tray drag gesture and geometry";
        testTrayGesture();
        puts("ok: network, hotkeys, queue, tray drag gesture and geometry");

        step = "archive";
        testArchive();

        step = "image";
        testImage();
        puts("ok: archive, image");

        step = "render";
        testTaildriveManager(outputDir);
        verifyDesktopQuit();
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
