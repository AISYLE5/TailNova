// SPDX-License-Identifier: BSD-3-Clause
#include "archive.hpp"
#include "queue.hpp"
#include <cstdio>

namespace tn {
void preview(HDC, RECT, UINT, bool, bool);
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

void testLocalStatus()
{
    const string body =
        R"({"BackendState":"Running","Self":{"ID":"pc","UserID":123,"Online":true,"TailscaleIPs":["100.64.0.1"]}})";
    const string header = "HTTP/1.0 200 OK\r\n";

    require(decodeLocalStatus(header + "\r\n" + body).identity == "123:pc");
    require(decodeLocalStatus(header + "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body).online);

    rejects([&] { decodeLocalStatus("HTTP/1.0 403 Forbidden\r\n\r\n" + body); });
    rejects([&] { decodeLocalStatus(header + "content-length: 4\r\n\r\n" + body); });
    rejects([&] { decodeLocalStatus(header + "Transfer-Encoding: chunked\r\n\r\n" + body); });
    rejects([&] { decodeLocalStatus(header + "\r\n" + body.substr(0, body.size() - 1)); });
    rejects([&] { decodeLocalStatus(header + string(8192, 'a') + "\r\n\r\n" + body); });
    rejects([] { status(GetTickCount64() - 1); });
}

void testPeerStatus()
{
    const string json = R"({
        "BackendState":"Running",
        "Self":{"ID":"pc","Online":true,"UserID":9007199254740993,"TailscaleIPs":["100.64.0.1"]},
        "Peer":{
            "a":{"ID":"a","HostName":"test\u673a","UserID":9007199254740993,"OS":"android","Online":true,"TailscaleIPs":["::1","100.64.0.2"]},
            "b":{"ID":"b","UserID":9007199254740992,"OS":"android","Online":true,"TailscaleIPs":["100.64.0.3"]},
            "c":{"ID":"c","UserID":9007199254740993,"OS":"android","Online":false,"TailscaleIPs":["100.64.0.4"]},
            "d":{"ID":"d","UserID":9007199254740993,"OS":"linux","Online":true,"TailscaleIPs":["100.64.0.5"]},
            "e":{"ID":"bad|id","UserID":9007199254740993,"OS":"android","Online":true,"TailscaleIPs":["100.64.0.6"]},
            "f":{"ID":"pc","UserID":9007199254740993,"OS":"android","Online":true,"TailscaleIPs":["100.64.0.7"]},
            "g":{"ID":"g","UserID":9007199254740993,"Tags":["tag:server"],"OS":"android","Online":true,"TailscaleIPs":["100.64.0.8"]}
        }
    })";
    auto net = parseStatus(json);
    require(net.online);
    require(net.byAddress("100.64.0.2"));
    require(!net.byAddress("100.64.0.3"));  // another user
    require(!net.byAddress("100.64.0.8"));  // tagged node
    require(net.phones.size() == 1);
    require(net.find("9007199254740993:a"));
    require(net.phones[0].name == L"test机");

    auto stopped = parseStatus(
        R"({"BackendState":"Stopped","Self":{"ID":"pc","UserID":123,"Online":true,"TailscaleIPs":["100.64.0.1"]}})");
    require(!stopped.online);
    rejects([] { parseStatus(R"({"Self":{"UserID":123,"TailscaleIPs":["100.64.0.1"]}})"); });
}

void testKeysAndTrayIcon()
{
    require(validKey(defaultKey));
    require(validKey(0));
    require(validKey(MAKELONG(7, VK_F11)));
    require(!validKey(MAKELONG(4, 'A')));
    require(!validKey(MAKELONG(1, VK_F12)));

    require(matchesIcon(L"Tailscale"));
    require(matchesIcon(L" tailscale: running"));
    require(matchesIcon(L"Tailscale – test"));
    require(!matchesIcon(L"Tailscale Backup"));
    require(!matchesIcon(L"My Tailscale"));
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
    folder.write(handle);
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

void renderPreview(UINT dpi, bool picker, bool dark, bool zh)
{
    chinese = zh;
    const int width = MulDiv(504, dpi, 96);
    const int height = MulDiv(464, dpi, 96);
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
    preview(dc, {0, 0, width, height}, dpi, dark, picker);
    GdiFlush();

    BITMAPFILEHEADER file{};
    file.bfType = 0x4d42;
    file.bfOffBits = sizeof file + sizeof header;
    file.bfSize = file.bfOffBits + width * height * 4;
    const auto name = wstring(picker ? L"picker" : L"menu")
        + (zh ? L"-zh" : L"-en")
        + (dark ? L"-dark-" : L"-light-")
        + std::to_wstring(dpi) + L".bmp";
    auto out = createOutput(name);
    writeAll(out, &file, sizeof file);
    writeAll(out, &header, sizeof header);
    writeAll(out, data, width * height * 4);

    SelectObject(dc, previous);
    DeleteObject(bitmap);
    DeleteDC(dc);
}
}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 2) return 2;
    outputDir = argv[1];
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    OleInitialize(nullptr);

    const char* step = "network, hotkeys and queue";
    try {
        testLocalStatus();
        testPeerStatus();
        testKeysAndTrayIcon();
        testQueue();
        puts("Network, hotkeys, tray names and FIFO: PASS");

        step = "zip";
        testArchive();

        step = "image";
        testImage();
        puts("WIC: PASS");

        step = "render";
        const bool originalChinese = chinese;
        for (bool picker : {true, false})
            for (bool zh : {true, false})
                for (bool dark : {true, false})
                    for (UINT dpi : {96, 144, 192})
                        renderPreview(dpi, picker, dark, zh);
        chinese = originalChinese;
        puts("Direct2D previews: PASS");

        step = "tray";
        RECT rect{};
        if (locate(rect))
            printf("Live Tailscale tray icon: %ld x %ld px\n", rect.right - rect.left, rect.bottom - rect.top);
        else
            puts("Live tray icon not visible or ambiguous");

        OleUninitialize();
        return 0;
    } catch (...) {
        fprintf(stderr, "Failed: %s\n", step);
        return 1;
    }
}
