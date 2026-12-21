// SPDX-License-Identifier: BSD-3-Clause
// A real loopback HTTP exchange with the Android Go transport and a mock CLI.
#include "process.hpp"
#include <iphlpapi.h>
#include "queue.hpp"
#include <cstdio>

using namespace tn;

namespace {
wstring root;
const string phone = "127.0.0.2";
const string key = "123:phone";
SendQueue pending;
std::atomic_int writes = 0;

void sink(HWND, const wstring& value)
{
    require(value == L"手机 → Windows\r\n");
    ++writes;
}

string readFile(const wstring& path, DWORD limit)
{
    Handle file(CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr));
    require(file);
    DWORD size = GetFileSize(file, nullptr);
    DWORD got = 0;
    require(size && size <= limit);
    string raw(size, 0);
    require(ReadFile(file, raw.data(), size, &got, nullptr) && got == size);
    return raw;
}

void writeFixture(const wstring& name, const string& text)
{
    Handle handle(CreateFileW((root + L"\\" + name).c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_NEW, 0, nullptr));
    require(handle);
    writeAll(handle, text.data(), text.size());
}

string readFixture(const wstring& name)
{
    for (int attempt = 0; attempt < 100; ++attempt) {
        try {
            return readFile(root + L"\\" + name, 8000000);
        } catch (Error&) {
            Sleep(50);
        }
    }
    throw Error{};
}

// Launched as a child by the code under test. In --sink mode it writes enough
// to both pipes to block unless the parent discards output. Otherwise it acts
// as a minimal `tailscale file cp` CLI, recording what it receives in files.
int mock(int argc, wchar_t** argv)
{
    if (argc == 2 && wstring(argv[1]) == L"--sink") {
        string block(16384, 'x');
        writeAll(GetStdHandle(STD_OUTPUT_HANDLE), block.data(), block.size());
        writeAll(GetStdHandle(STD_ERROR_HANDLE), block.data(), block.size());
        return 0;
    }

    require(argc >= 5 && wstring(argv[1]) == L"file" && wstring(argv[2]) == L"cp"
            && wstring(argv[argc - 1]) == wide(phone) + L":");
    wstring name;
    for (int i = 3; i + 1 < argc; ++i) {
        if (wstring(argv[i]) == L"--name") name = argv[i + 1];
    }
    if (name.empty()) {
        require(argc == 7);
        if (wstring(argv[5]) == root + L"\\test & 安装包.apk") {
            require(readFixture(L"test & 安装包.apk") == "fake apk");
            writeFixture(L"apk-ok", "ok");
        } else {
            require(wstring(argv[5]) == root + L"\\test & 文本.txt");
            writeFixture(L"file-ok", "ok");
        }
        return 0;
    }

    string raw;
    char buffer[8192];
    DWORD count = 0;
    while (ReadFile(GetStdHandle(STD_INPUT_HANDLE), buffer, sizeof buffer, &count, nullptr) && count) {
        raw.append(buffer, count);
    }
    if (name.ends_with(L".zip")) {
        writeFixture(L"stream.zip", raw);
        return 0;
    }
    if (name.ends_with(L".png")) {
        writeFixture(L"stream.png", raw);
        return 0;
    }
    throw Error{};
}

void addData(IDataObject* object, UINT type, const wstring& value)
{
    FORMATETC format{CLIPFORMAT(type), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM medium{};
    medium.tymed = TYMED_HGLOBAL;
    const size_t offset = type == CF_HDROP ? sizeof(DROPFILES) : 0;
    medium.hGlobal = GlobalAlloc(GHND, offset + value.size() * 2 + 4);
    auto memory = static_cast<BYTE*>(GlobalLock(medium.hGlobal));
    require(memory);
    if (offset) {
        auto drop = reinterpret_cast<DROPFILES*>(memory);
        drop->pFiles = offset;
        drop->fWide = TRUE;
    }
    memcpy(memory + offset, value.data(), value.size() * 2);
    GlobalUnlock(medium.hGlobal);
    check(object->SetData(&format, &medium, TRUE));
}

void addBytes(IDataObject* object, UINT type, const void* bytes, size_t size)
{
    FORMATETC format{CLIPFORMAT(type), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    auto memory = GlobalAlloc(GMEM_MOVEABLE, size);
    require(memory);
    Finally release{[&] { if (memory) GlobalFree(memory); }};
    auto data = GlobalLock(memory);
    require(data);
    memcpy(data, bytes, size);
    GlobalUnlock(memory);
    STGMEDIUM medium{};
    medium.tymed = TYMED_HGLOBAL;
    medium.hGlobal = memory;
    check(object->SetData(&format, &medium, TRUE));
    memory = nullptr;
}

ComPtr<IDataObject> makeDataObject(UINT type, const wstring& value)
{
    ComPtr<IDataObject> object;
    check(SHCreateDataObject(nullptr, 0, nullptr, nullptr, IID_PPV_ARGS(&object)));
    addData(object.Get(), type, value);
    return object;
}

ComPtr<IDataObject> clipboardFixture;
int clipboardReads = 0;

HRESULT WINAPI getFixtureClipboard(IDataObject** object)
{
    ++clipboardReads;
    return clipboardFixture.CopyTo(object);
}

void testClipboardAndRouting()
{
    const wstring text = L"Windows → 手机\r\n第二行";
    const int initialReads = clipboardReads;
    clipboardFixture = makeDataObject(CF_UNICODETEXT, text);
    auto capture = [&] {
        return captureClipboardJob(SendMode::ClipboardHotkey, key, getFixtureClipboard);
    };

    // Plain text takes the direct hotkey path.
    auto plain = capture();
    require(plain.mode == SendMode::ClipboardHotkey && plain.destination == key);
    require(!plain.item.previewClipboard && plain.item.text == utf8(text) && plain.item.paths.empty());
    require(plain.item.text == extract(clipboardFixture.Get()).text);
    pending.push(std::move(plain));

    // A path written as text must remain text, not silently become a file.
    const auto apk = root + L"\\test & 安装包.apk";
    clipboardFixture = makeDataObject(CF_UNICODETEXT, L"\"" + apk + L"\"");
    auto asText = capture();
    require(!asText.item.previewClipboard && asText.item.paths.empty()
            && asText.item.text == utf8(L"\"" + apk + L"\""));
    // This item is intentionally not queued; the next case re-uses the same
    // clipboard owner with file data added.

    // Explorer can expose both text and a file list; explicit file data wins.
    addData(clipboardFixture.Get(), CF_HDROP, apk);
    const auto preferredEffect = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    require(preferredEffect);
    const DWORD cut = DROPEFFECT_MOVE;
    addBytes(clipboardFixture.Get(), preferredEffect, &cut, sizeof cut);
    auto file = capture();
    require(!file.item.previewClipboard && file.item.paths == PathList{apk} && file.item.text.empty());
    require(file.item.paths == extract(clipboardFixture.Get()).paths);
    pending.push(std::move(file));
    auto cutFixture = clipboardFixture;

    // Multiple dropped paths are preserved in order.
    const auto folder = root + L"\\测试目录";
    wstring multiple = apk;
    multiple.push_back(L'\0');
    multiple += folder;
    clipboardFixture = makeDataObject(CF_HDROP, multiple);
    auto files = capture();
    require(!files.item.previewClipboard && files.item.paths == PathList{apk, folder}
            && files.item.text.empty());

    // PNG image data wins over the accompanying alternative text.
    const auto png = readFixture(L"image.png");
    clipboardFixture = makeDataObject(CF_UNICODETEXT, L"Alternative text for the image");
    const auto pngFormat = RegisterClipboardFormatW(L"PNG");
    require(pngFormat);
    addBytes(clipboardFixture.Get(), pngFormat, png.data(), png.size());
    auto image = capture();
    require(!image.item.previewClipboard && image.item.text.empty() && image.item.paths.empty()
            && image.item.png == png);
    pending.push(std::move(image));

    auto manual = captureClipboardJob(SendMode::ClipboardButton, key, getFixtureClipboard);
    require(manual.mode == SendMode::ClipboardButton && manual.item.previewClipboard
            && manual.item.png == png);

    // No default means no clipboard read, regardless of the clipboard contents.
    bool missingRejected = false;
    try {
        (void)captureClipboardJob(SendMode::ClipboardHotkey, {}, getFixtureClipboard);
    } catch (const Error&) {
        missingRejected = true;
    }
    require(missingRejected && clipboardReads == initialReads + 6);

    // A later clipboard change must not affect an already captured item.
    clipboardFixture.Reset();
    bool emptyRejected = false;
    try {
        (void)capture();
    } catch (const Error&) {
        emptyRejected = true;
    }
    require(emptyRejected && clipboardReads == initialReads + 7);

    Job job;
    int previews = 0;
    int pickers = 0;
    int attempts = 0;
    auto confirm = [&](const string&) -> std::optional<bool> {
        ++previews;
        return true;
    };
    auto pick = [&](const Payload&) {
        ++pickers;
        return key;
    };
    auto deliver = [&](const string& target) {
        ++attempts;
        return job.item.text.empty() ? sendFiles(job.item, target) : sendText(target, job.item.text);
    };

    require(pending.pop(job) && job.item.text == utf8(text));
    pending.finish();
    routeJob(job, deliver, confirm, pick);
    require(readFixture(L"result") == utf8(text));

    writeFixture(L"test & 安装包.apk", "fake apk");
    require(pending.pop(job) && job.item.paths == PathList{apk});
    pending.finish();
    routeJob(job, deliver, confirm, pick);
    require(readFixture(L"apk-ok") == "ok" && readFixture(L"test & 安装包.apk") == "fake apk");

    // Capturing must not modify the clipboard's preferred drop effect.
    FORMATETC effect{CLIPFORMAT(preferredEffect), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM data{};
    check(cutFixture->GetData(&effect, &data));
    Finally releaseEffect{[&] { ReleaseStgMedium(&data); }};
    auto originalEffect = static_cast<const DWORD*>(GlobalLock(data.hGlobal));
    require(originalEffect);
    Finally unlockEffect{[&] { GlobalUnlock(data.hGlobal); }};
    require(*originalEffect == DROPEFFECT_MOVE);

    require(pending.pop(job) && job.item.png == png);
    pending.finish();
    encodeImage(job.item);
    routeJob(job, deliver, confirm, pick);
    require(readFixture(L"stream.png") == job.item.png && !pending.pop(job));
    require(attempts == 3 && previews == 0 && pickers == 0);

    // Hotkey jobs never try another phone or ask the user to choose one.
    job = {Payload{}, "123:missing", SendMode::ClipboardHotkey};
    bool offlineRejected = false;
    try {
        routeJob(job, deliver, confirm, pick);
    } catch (const Error&) {
        offlineRejected = true;
    }
    require(offlineRejected && attempts == 4 && previews == 0 && pickers == 0);

    job.destination.clear();
    missingRejected = false;
    try {
        routeJob(job, deliver, confirm, pick);
    } catch (const Error&) {
        missingRejected = true;
    }
    require(missingRejected && attempts == 4 && previews == 0 && pickers == 0);

    // The manual button confirms with a default and can pick when none exists.
    auto cancelPreview = [&](const string&) -> std::optional<bool> {
        ++previews;
        return false;
    };
    auto track = [&](const string& target) {
        require(target == key);
        ++attempts;
        return true;
    };
    routeJob(manual, track, cancelPreview, pick);
    require(attempts == 4 && previews == 1 && pickers == 0);

    manual.destination.clear();
    routeJob(manual, track, cancelPreview, pick);
    require(attempts == 5 && previews == 1 && pickers == 1);

    Job tray{Payload{}, key};
    routeJob(tray, track, cancelPreview, pick);
    require(attempts == 6 && previews == 1 && pickers == 1);
}

void testDrops()
{
    RECT slot{100, 80, 148, 152};
    RECT moved{101, 80, 149, 152};
    POINT point{115, 89};
    auto text = makeDataObject(CF_UNICODETEXT, L"Windows → 手机");
    auto files = makeDataObject(CF_HDROP, root + L"\\test & 文本.txt");

    require(!dispatchDrop(text.Get(), slot, moved, point, DROPEFFECT_COPY));
    require(!dispatchDrop(text.Get(), slot, slot, {148, 90}, DROPEFFECT_COPY));
    require(!dispatchDrop(text.Get(), slot, slot, point, DROPEFFECT_MOVE));
    require(dispatchDrop(text.Get(), slot, slot, point, DROPEFFECT_COPY) == DROPEFFECT_COPY);
    require(dispatchDrop(files.Get(), slot, slot, point, DROPEFFECT_COPY) == DROPEFFECT_COPY);

    Job job;
    require(pending.pop(job) && job.item.text == "Windows → 手机");
    pending.finish();
    require(pending.pop(job) && job.item.paths.size() == 1);
    pending.finish();

    job.item.paths.push_back(root + L"\\测试目录");
    sendFiles(job.item, key);
    require(readFixture(L"file-ok") == "ok");
    require(readFixture(L"stream.zip") == readFixture(L"sample.zip"));
    require(!pending.pop(job));
}

void testClipboardExchange()
{
    Handle stop(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    stopping = stop;
    auto thread = worker([] {
        Listener listener;
        listener.dispatch(true, nullptr, sink);
        require(listener.server != INVALID_SOCKET);
        locked = true;
        listener.dispatch(true, nullptr, sink);
        require(listener.server == INVALID_SOCKET && listener.timeout() == INFINITE);

        Listener other;
        locked = false;
        other.dispatch(true, nullptr, sink);
        require(other.server != INVALID_SOCKET);
        locked = true;
        other.dispatch(true, nullptr, sink);
        locked = false;

        while (!stopped()) {
            HANDLE events[] = {stopping, listener.changes, listener.ready()};
            auto event = WaitForMultipleObjects(3, events, FALSE, listener.timeout());
            if (event == 0 || event == WAIT_FAILED) break;
            listener.dispatch(event != 2, nullptr, sink);
        }
        if (listener.client) WaitForSingleObject(listener.client, INFINITE);
    });
    bool joined = false;
    Finally finish{[&] {
        if (!joined) {
            SetEvent(stop);
            WaitForSingleObject(thread, INFINITE);
            stopping = nullptr;
        }
    }};

    testClipboardAndRouting();
    SetEvent(stop);
    require(WaitForSingleObject(thread, INFINITE) == WAIT_OBJECT_0);
    DWORD result = 1;
    require(GetExitCodeThread(thread, &result) && result == 0);
    stopping = nullptr;
    joined = true;
    require(readFixture(L"finish") == "ok" && writes == 1);
}
}

namespace tn {
std::atomic_bool locked = false;
HANDLE stopping = nullptr;

Network localStatus(ULONGLONG until)
{
    require(until > GetTickCount64());
    return parseStatus(R"({"BackendState":"Running","Self":{"ID":"pc","Online":true,"UserID":123,"TailscaleIPs":["127.0.0.1"]},"Peer":{"p":{"UserID":123,"ID":"phone","HostName":"Test","OS":"android","Online":true,"TailscaleIPs":["127.0.0.2"]}}})");
}

bool unlocked()
{
    return !stopped();
}

wstring cli()
{
    wchar_t path[MAX_PATH]{};
    require(GetModuleFileNameW(nullptr, path, MAX_PATH) > 0);
    return path;
}

Adapter tailAdapter()
{
    ULONG index = 0;
    require(GetBestInterface(htonl(INADDR_LOOPBACK), &index) == NO_ERROR && index);
    return {"127.0.0.1", index};
}

void enqueue(Payload item)
{
    pending.push({std::move(item), key});
}

void notify(const wchar_t*) {}
}

int wmain(int argc, wchar_t** argv)
{
    const char* step = "fixture";
    try {
        if (argc > 1) {
            auto environment = _wgetenv(L"TN_NATIVE_FIXTURE");
            require(environment);
            root = environment;
            return mock(argc, argv);
        }

        wchar_t path[32768];
        require(GetCurrentDirectoryW(32768, path) > 0);
        root = path;
        require(SetEnvironmentVariableW(L"TN_NATIVE_FIXTURE", root.c_str()));

        // A child that writes to closed/discarded pipes must still exit cleanly.
        {
            auto child = launch(cli(), L"--sink", true);
            child.input.close();
            DWORD code = 1;
            require(!child.output && WaitForSingleObject(child.process, 5000) == WAIT_OBJECT_0
                    && GetExitCodeProcess(child.process, &code) && !code);
            puts("ok: file collector without output pipe");
        }

        WSADATA sockets{};
        require(!WSAStartup(MAKEWORD(2, 2), &sockets));
        Finally cleanup{[] { WSACleanup(); }};
        writeFixture(L"test & 文本.txt", "test");
        check(OleInitialize(nullptr));
        Finally oleUninitialize{[] { OleUninitialize(); }};

        step = "direct clipboard";
        testClipboardExchange();
        puts("ok: clipboard capture and routing");

        step = "OLE and mocked send";
        testDrops();
        puts("ok: drops and mocked sends");

        puts("PASS windows-native-integration");
        return 0;
    } catch (...) {
        fprintf(stderr, "Failed: %s\n", step);
        return 1;
    }
}
