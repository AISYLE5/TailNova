// SPDX-License-Identifier: BSD-3-Clause
// A real loopback HTTP exchange with the Android Go transport and a mock CLI.
#include "process.hpp"
#include <iphlpapi.h>
#include "queue.hpp"
#include "receiver.hpp"
#include "tray.hpp"
#include <cstdio>

using namespace tn;

namespace {
wstring root;
const string desktop = "127.0.0.4";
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
    if(argc==2 && wstring(argv[1])==L"--tree-wait"){Sleep(15000);return 0;}
    if(argc==2 && wstring(argv[1])==L"--tree-parent"){
        auto grandchild=launch(cli(),L"--tree-wait",true);
        auto pid=GetProcessId(grandchild.process);
        writeAll(GetStdHandle(STD_OUTPUT_HANDLE),reinterpret_cast<const char*>(&pid),sizeof pid);
        Sleep(15000);return 0;
    }
    if (argc == 2 && wstring(argv[1]) == L"--sink") {
        string block(16384, 'x');
        writeAll(GetStdHandle(STD_OUTPUT_HANDLE), block.data(), block.size());
        writeAll(GetStdHandle(STD_ERROR_HANDLE), block.data(), block.size());
        return 0;
    }

    require(argc >= 5 && wstring(argv[1]) == L"file" && wstring(argv[2]) == L"cp"
            && wstring(argv[argc - 1]) == wide(desktop) + L":");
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
        return Job{captureClipboardPayload(getFixtureClipboard),key};
    };

    auto plain = capture();
    require(plain.destination == key && plain.item.text == utf8(text) && plain.item.paths.empty());
    require(clipboardReads == initialReads + 1);
    require(sendText(key, plain.item.text));
    require(readFixture(L"result") == utf8(text));

    // A path written as text must remain text, not silently become a file.
    const auto apk = root + L"\\test & 安装包.apk";
    clipboardFixture = makeDataObject(CF_UNICODETEXT, L"\"" + apk + L"\"");
    auto asText = capture();
    require(asText.item.paths.empty() && asText.item.text == utf8(L"\"" + apk + L"\""));

    // Explorer can expose both text and a file list; explicit file data wins.
    addData(clipboardFixture.Get(), CF_HDROP, apk);
    auto file = capture();
    require(file.item.paths == PathList{apk} && file.item.text.empty());
    writeFixture(L"test & 安装包.apk", "fake apk");
    ProgressBook progressBook;auto progress=progressBook.add(file.item);
    file.progress=progress;file.destination="123:desktop";file.deliver();
    require(progress->snapshot().phase==SendPhase::Complete&&progress->snapshot().confirmed==1);
    require(readFixture(L"apk-ok") == "ok" && readFixture(L"test & 安装包.apk") == "fake apk");

    // Multiple dropped paths are preserved in order.
    const auto folder = root + L"\\测试目录";
    wstring multiple = apk;
    multiple.push_back(L'\0');
    multiple += folder;
    clipboardFixture = makeDataObject(CF_HDROP, multiple);
    auto files = capture();
    require(files.item.paths == PathList{apk, folder} && files.item.text.empty());

    // PNG image data wins over the accompanying alternative text.
    const auto png = readFixture(L"image.png");
    clipboardFixture = makeDataObject(CF_UNICODETEXT, L"Alternative text for the image");
    const auto pngFormat = RegisterClipboardFormatW(L"PNG");
    require(pngFormat);
    addBytes(clipboardFixture.Get(), pngFormat, png.data(), png.size());
    auto image = capture();
    require(image.item.text.empty() && image.item.paths.empty() && image.item.png == png);
    Payload imagePayload;
    imagePayload.png = png;
    encodeImage(imagePayload);
    require(sendFiles(imagePayload, "123:desktop"));
    require(readFixture(L"stream.png") == imagePayload.png);

    // A later clipboard change must not affect an already captured item.
    clipboardFixture.Reset();
    require(plain.item.text == utf8(text) && image.item.png == png);

    // File and folder payloads use the same default-device path.
    Payload folderPayload;
    folderPayload.paths = {root + L"\\test & 文本.txt", folder};
    require(sendFiles(folderPayload, "123:desktop"));
    require(readFixture(L"file-ok") == "ok");
    require(readFixture(L"stream.zip") == readFixture(L"sample.zip"));

    require(MoveFileW((root+L"\\stream.zip").c_str(),(root+L"\\batch.zip").c_str()));
    bool queued=false;
    require(!routeSnapshot(plain.item,[]{return string{};},[&](Job){queued=true;}));
    require(!queued && clipboardReads==initialReads+5);

    // A Shell item list and its thumbnail describe one folder, not an image.
    // Ask Windows to generate the real PIDL data for our disposable fixture.
    ComPtr<IShellItem> shellFolder;
    check(SHCreateItemFromParsingName(folder.c_str(),nullptr,IID_PPV_ARGS(&shellFolder)));
    ComPtr<IDataObject> shellData;
    check(shellFolder->BindToHandler(nullptr,BHID_DataObject,IID_PPV_ARGS(&shellData)));
    FORMATETC shellFormat{CLIPFORMAT(RegisterClipboardFormatW(CFSTR_SHELLIDLIST)),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    STGMEDIUM shellMedium{};
    check(shellData->GetData(&shellFormat,&shellMedium));
    clipboardFixture = makeDataObject(CF_UNICODETEXT, L"folder preview");
    check(clipboardFixture->SetData(&shellFormat,&shellMedium,TRUE));
    addBytes(clipboardFixture.Get(),pngFormat,png.data(),png.size());
    require(supportsTrayDrop(shellData.Get()) && supportsTrayDrop(clipboardFixture.Get()));
    auto selectedFolder=capture();
    require(selectedFolder.item.paths==PathList{folder} && selectedFolder.item.png.empty(),
            L"Shell folder was sent as its thumbnail");
    // During "Ask every time" the system clipboard switches back to an image.
    // The selected destination must receive the earlier folder snapshot.
    bool routed=routeSnapshot(std::move(selectedFolder.item),[&]{
        clipboardFixture=makeDataObject(CF_UNICODETEXT,L"changed");
        addBytes(clipboardFixture.Get(),pngFormat,png.data(),png.size());
        return string("123:desktop");
    },[&](Job job){
        require(job.item.paths==PathList{folder} && job.item.png.empty());
        require(sendFiles(job.item,job.destination));
    });
    require(routed && clipboardReads==initialReads+6);
    require(readFixture(L"stream.zip")==readFixture(L"sample.zip"));

    // A virtual file with a preview must not silently turn into a PNG.
    clipboardFixture=makeDataObject(CF_UNICODETEXT,L"attachment");
    FILEGROUPDESCRIPTORW desc{};desc.cItems=1;
    wcscpy_s(desc.fgd[0].cFileName,L"fixture.txt");
    addBytes(clipboardFixture.Get(),RegisterClipboardFormatW(L"FileGroupDescriptorW"),&desc,sizeof desc);
    addBytes(clipboardFixture.Get(),pngFormat,png.data(),png.size());
    require(!supportsTrayDrop(clipboardFixture.Get()));
    bool virtualRejected=false;
    try { (void)capture(); } catch (Error&) { virtualRejected=true; }
    require(virtualRejected);

    // An empty clipboard is rejected when reading it is actually attempted.
    clipboardFixture = makeDataObject(CF_UNICODETEXT, text);
    clipboardFixture.Reset();
    bool emptyRejected = false;
    try {
        (void)capture();
    } catch (const Error&) {
        emptyRejected = true;
    }
    require(emptyRejected && clipboardReads == initialReads + 8);

    // Sending to an offline/missing default fails without another attempt.
    require(!sendText("123:missing", utf8(text)));

    // The own-tray drop target accepts files and text only inside its slot.
    const RECT slot{0, 0, 100, 100};
    auto draggedText = makeDataObject(CF_UNICODETEXT, L"拖入 TailNova 托盘");
    require(supportsTrayDrop(draggedText.Get()) && !supportsTrayDrop(nullptr));
    // A tiny relocation of the verified icon is OK if the same pointer is
    // still in both exact slots; a neighbour and a move-only source are not.
    const RECT shifted{2, 0, 102, 100};
    DWORD effect = dispatchDrop(draggedText.Get(), slot, shifted, {50, 50}, DROPEFFECT_COPY);
    require(effect == DROPEFFECT_COPY);
    Job dragged;
    require(pending.pop(dragged) && dragged.destination == key
            && dragged.item.text == utf8(L"拖入 TailNova 托盘"));
    pending.finish();
    require(dispatchDrop(draggedText.Get(), slot, slot, {150, 50}, DROPEFFECT_COPY) == DROPEFFECT_NONE);
    require(dispatchDrop(draggedText.Get(), slot, shifted, {1, 50}, DROPEFFECT_COPY) == DROPEFFECT_NONE);
    require(dispatchDrop(draggedText.Get(), slot, slot, {50, 50}, DROPEFFECT_MOVE) == DROPEFFECT_NONE);
    auto draggedFile = makeDataObject(CF_HDROP, apk);
    require(supportsTrayDrop(draggedFile.Get()) && extract(draggedFile.Get()).paths == PathList{apk});
}

void testClipboardExchange()
{
    Handle stop(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    stopping = stop;
    Handle listening(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    require(listening);
    auto thread = worker([&] {
        ClipboardListener listener;
        listener.dispatch(true, nullptr, sink);
        require(listener.server != INVALID_SOCKET);
        locked = true;
        listener.dispatch(true, nullptr, sink);
        require(listener.server == INVALID_SOCKET && listener.timeout() == INFINITE);

        ClipboardListener other;
        locked = false;
        other.dispatch(true, nullptr, sink);
        require(other.server != INVALID_SOCKET);
        locked = true;
        other.dispatch(true, nullptr, sink);
        locked = false;
        ResetEvent(listener.changes);
        listener.dispatch(true, nullptr, sink);
        require(listener.server != INVALID_SOCKET && SetEvent(listening));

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

    HANDLE startup[] = {listening, thread};
    require(WaitForMultipleObjects(2, startup, FALSE, 5000) == WAIT_OBJECT_0);
    testClipboardAndRouting();
    require(readFixture(L"finish") == "ok");
    SetEvent(stop);
    require(WaitForSingleObject(thread, INFINITE) == WAIT_OBJECT_0);
    DWORD result = 1;
    require(GetExitCodeThread(thread, &result) && result == 0);
    stopping = nullptr;
    joined = true;
    require(writes == 1);
}
}

namespace tn {
std::atomic_bool locked = false;
HANDLE stopping = nullptr;

#ifdef _WIN32
Backend activeBackend() {return Backend::Private;}
#endif

// These fixtures must never read or change a real daemon's network preferences.
string localRequest(bool,string_view,Deadline){throw Error{};}
void watchOutgoing(bool,WatchCancel,const OutgoingConsumer&){throw Error{};}
void runNetworkSet(bool,const string&,const string&){throw Error{};}
Network localStatus(ULONGLONG until)
{
    require(until > GetTickCount64());
    return parseStatus(R"({"BackendState":"Running","Self":{"ID":"pc","Online":true,"UserID":123,"TailscaleIPs":["127.0.0.1"]},"Peer":{"d":{"UserID":123,"ID":"desktop","OS":"windows","Online":true,"TailscaleIPs":["127.0.0.4"]},"p":{"UserID":123,"ID":"phone","HostName":"Test","OS":"android","Online":true,"TailscaleIPs":["127.0.0.2"]}}})");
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

void enqueue(Payload item, HWND)
{
    pending.push({std::move(item), key});
}

string receiveDir() { return "C:\\Temp\\TailNovaReceived"; }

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

        // Model GUI -> launcher -> blocking private CLI; closing the GUI's own job
        // must release the actual image, not just the wrapper.
        {
            auto child=launch(cli(),L"--tree-parent",false,true);
            DWORD available=0;
            const auto deadline=GetTickCount64()+8000;
            while(GetTickCount64()<deadline && available<sizeof(DWORD)){
                require(PeekNamedPipe(child.output,nullptr,0,nullptr,&available,nullptr));Sleep(10);
            }
            DWORD pid=0,count=0;require(available>=sizeof pid);
            require(ReadFile(child.output,&pid,sizeof pid,&count,nullptr)&&count==sizeof pid);
            Handle grandchild(OpenProcess(SYNCHRONIZE,FALSE,pid));require(grandchild);
            child.job.close();
            require(WaitForSingleObject(child.process,3000)==WAIT_OBJECT_0 && WaitForSingleObject(grandchild,3000)==WAIT_OBJECT_0);
            puts("ok: closing the transfer job releases both launcher and private CLI");
        }

        WSADATA sockets{};
        require(!WSAStartup(MAKEWORD(2, 2), &sockets));
        Finally cleanup{[] { WSACleanup(); }};
        writeFixture(L"test & 文本.txt", "test");
        check(OleInitialize(nullptr));
        Finally oleUninitialize{[] { OleUninitialize(); }};

        step = "direct clipboard";
        testClipboardExchange();
        puts("ok: clipboard capture, routing and Taildrop");


        puts("PASS windows-native-integration");
        return 0;
    } catch (const Error& error) {
        fprintf(stderr, "Failed: %s\n", step);
        if (error.why) fwprintf(stderr, L"  %ls\n", error.why);
        return 1;
    } catch (...) {
        fprintf(stderr, "Failed: %s\n", step);
        return 1;
    }
}
