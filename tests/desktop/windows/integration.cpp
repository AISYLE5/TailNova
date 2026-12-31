// SPDX-License-Identifier: BSD-3-Clause
// A real loopback HTTP exchange with Android Go and a mock LocalAPI.
#include "process.hpp"
#include <iphlpapi.h>
#include "queue.hpp"
#include "receiver.hpp"
#include "../../../desktop/common/files.hpp"
#include "../common/desktop-localapi.hpp"
#include "../common/receipt-fixture.hpp"
#include "../common/fixture.hpp"
#include "../common/mock-daemon.hpp"
#include <cstdio>

using namespace tn;

namespace {
wstring root;
const string desktop = "127.0.0.4";
const string key = "123:phone";
std::atomic_int writes = 0;
std::atomic_bool fixtureBackend=true,fixtureAdapter=true;

void sink(HWND, const wstring& value)
{
    require(value == (writes.load()==0?L"手机 → Windows\r\n":L"locked two"));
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
// to both pipes to block unless the parent discards output. Other modes
// exercise the process/job lifetime separately from native Taildrop.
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
        return captureClipboardPayload(getFixtureClipboard);
    };

    auto plain = capture();
    require(plain.text == utf8(text) && plain.paths.empty());
    require(clipboardReads == initialReads + 1);
    require(sendText(key, plain.text));
    require(readFixture(L"result") == utf8(text));

    // A path written as text must remain text, not silently become a file.
    const auto apk = root + L"\\test & 安装包.apk";
    clipboardFixture = makeDataObject(CF_UNICODETEXT, L"\"" + apk + L"\"");
    auto asText = capture();
    require(asText.paths.empty() && asText.text == utf8(L"\"" + apk + L"\""));

    // Explorer can expose both text and a file list; explicit file data wins.
    addData(clipboardFixture.Get(), CF_HDROP, apk);
    auto file = capture();
    require(file.paths == PathList{apk} && file.text.empty());
    writeFixture(L"test & 安装包.apk", "fake apk");
    ProgressBook progressBook;auto progress=progressBook.add(file);
    Job{file,{{"123:desktop",progress}},"123:pc","0123456789abcdef0123456789abcdef"}.deliver();
    tn::test::completed(progress,1);
    require(readFixture(L"apk-ok") == "ok" && readFixture(L"test & 安装包.apk") == "fake apk");

    // Multiple copied paths are preserved in order.
    const auto folder = root + L"\\测试目录";
    wstring multiple = apk;
    multiple.push_back(L'\0');
    multiple += folder;
    clipboardFixture = makeDataObject(CF_HDROP, multiple);
    auto files = capture();
    require(files.paths == PathList{apk, folder} && files.text.empty());

    // PNG image data wins over the accompanying alternative text.
    const auto png = readFixture(L"image.png");
    clipboardFixture = makeDataObject(CF_UNICODETEXT, L"Alternative text for the image");
    const auto pngFormat = RegisterClipboardFormatW(L"PNG");
    require(pngFormat);
    addBytes(clipboardFixture.Get(), pngFormat, png.data(), png.size());
    auto image = capture();
    require(image.text.empty() && image.paths.empty() && image.png == png);
    Payload imagePayload;
    imagePayload.png = png;
    encodeImage(imagePayload);
    require(localFixture::sendFiles(imagePayload, "123:desktop"));
    require(readFixture(L"stream.png") == imagePayload.png);

    // A later clipboard change must not affect an already captured item.
    clipboardFixture.Reset();
    require(plain.text == utf8(text) && image.png == png);

    // File and folder payloads use the same default-device path.
    Payload folderPayload;
    folderPayload.paths = {root + L"\\test & 文本.txt", folder};
    require(localFixture::sendFiles(folderPayload, "123:desktop"));
    require(readFixture(L"file-ok") == "ok");
    require(readFixture(L"stream.zip") == readFixture(L"sample.zip"));

    require(MoveFileW((root+L"\\stream.zip").c_str(),(root+L"\\batch.zip").c_str()));
    auto noProgress=[](const Payload&,Recipient&){};
    require(!selectRecipientJob(plain,SendMode::ChooseEachTime,{},[]{return string{};},noProgress));
    require(clipboardReads==initialReads+5);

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
    auto selectedFolder=capture();
    require(selectedFolder.paths==PathList{folder} && selectedFolder.png.empty(),
            L"Shell folder was sent as its thumbnail");
    // During "Ask every time" the system clipboard switches back to an image.
    // The selected destination must receive the earlier folder snapshot.
    auto capturedScope=identityStatus();
    auto job=selectRecipientJob(std::move(selectedFolder),SendMode::ChooseEachTime,{},[&]{
        clipboardFixture=makeDataObject(CF_UNICODETEXT,L"changed");
        addBytes(clipboardFixture.Get(),pngFormat,png.data(),png.size());
        return string("123:desktop");
    },noProgress);
    require(job&&job->item.paths==PathList{folder}&&job->item.png.empty());
    require(job->recipients.size()==1&&job->recipients.front().key=="123:desktop");
    job->identity=capturedScope.identity;job->session=capturedScope.session;
    require(job->deliver()&&clipboardReads==initialReads+6);
    require(readFixture(L"stream.zip")==readFixture(L"sample.zip"));

    // A virtual file with a preview must not silently turn into a PNG.
    clipboardFixture=makeDataObject(CF_UNICODETEXT,L"attachment");
    FILEGROUPDESCRIPTORW desc{};desc.cItems=1;
    wcscpy_s(desc.fgd[0].cFileName,L"fixture.txt");
    addBytes(clipboardFixture.Get(),RegisterClipboardFormatW(L"FileGroupDescriptorW"),&desc,sizeof desc);
    addBytes(clipboardFixture.Get(),pngFormat,png.data(),png.size());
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
}

void testClipboardExchange()
{
    Handle stop(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    stopping = stop;
    Handle listening(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    Handle sessionChange(CreateEventW(nullptr,FALSE,FALSE,nullptr)), sessionReady(CreateEventW(nullptr,FALSE,FALSE,nullptr));
    require(listening&&sessionChange&&sessionReady);
    auto thread = worker([&] {
        bool active=true;
        ClipboardListener listener([&]{return active&&!stopped();});
        // The service snapshot and the adapter may arrive in either order.
        fixtureBackend=false;fixtureAdapter=false;
        listener.dispatch(true,nullptr,sink);
        require(listener.server==INVALID_SOCKET&&listener.timeout()!=INFINITE);
        fixtureBackend=true;
        listener.dispatch(true,nullptr,sink);
        require(listener.server==INVALID_SOCKET&&listener.timeout()!=INFINITE);
        fixtureAdapter=true;
        listener.dispatch(true,nullptr,sink);
        require(listener.server!=INVALID_SOCKET&&listener.timeout()==INFINITE);
        locked=true;
        listener.dispatch(true, nullptr, sink);
        require(listener.server != INVALID_SOCKET); // a locked active session still listens
        active=false;
        listener.dispatch(true,nullptr,sink);
        require(listener.server==INVALID_SOCKET&&listener.timeout()==INFINITE);
        active=true;
        locked=false;
        ResetEvent(listener.changes);
        listener.dispatch(true, nullptr, sink);
        require(listener.server != INVALID_SOCKET && SetEvent(listening));

        while (!stopped()) {
            // Mirror the production receiver's dynamic wait set: a full
            // client pool has no incoming handle, and completed workers must
            // be reaped even when no new connection arrives.
            auto incoming=listener.ready();
            HANDLE events[6] = {stopping,listener.changes,incoming?incoming:listener.completion(),sessionChange};
            DWORD count=4,completion=MAXDWORD,deferred=MAXDWORD;
            if(incoming){completion=count;events[count++]=listener.completion();}
            if(listener.client){deferred=count;events[count++]=listener.client.h;}
            auto event=WaitForMultipleObjects(count,events,FALSE,listener.timeout());
            require(event!=WAIT_FAILED);
            if(event==WAIT_OBJECT_0)break;
            if(event==completion||(event==2&&!incoming))listener.reap();
            else if(event==deferred)listener.dispatch(true,nullptr,sink);
            else listener.dispatch(event!=2,nullptr,sink);
            if(event==3)SetEvent(sessionReady);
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
    locked=true;SetEvent(sessionChange);
    require(WaitForSingleObject(sessionReady,5000)==WAIT_OBJECT_0);
    writeFixture(L"locked-ready","ok");
    require(readFixture(L"locked-delivered")=="ok"&&writes.load()==1);
    locked=false;SetEvent(sessionChange);
    require(WaitForSingleObject(sessionReady,5000)==WAIT_OBJECT_0);
    for(int i=0;i<100&&writes.load()!=2;++i)Sleep(50);
    require(writes.load()==2);
    require(readFixture(L"finish") == "ok");
    SetEvent(stop);
    require(WaitForSingleObject(thread, INFINITE) == WAIT_OBJECT_0);
    DWORD result = 1;
    require(GetExitCodeThread(thread, &result) && result == 0);
    stopping = nullptr;
    joined = true;
    require(writes == 2);
}
}

namespace tn {
std::atomic_bool locked = false;
HANDLE stopping = nullptr;

#ifdef _WIN32
Backend activeBackend() {return Backend::Private;}
Backend cachedBackend(){return fixtureBackend?Backend::Private:Backend::Unavailable;}
#endif

static localFixture::Inbox inbox;
static thread_local unsigned statusCalls=0,identityCalls=0;
void localExchange(string_view request,Deadline,WatchCancel cancel,unsigned expected,
                   const LocalProducer& produce,const LocalSink& consume,std::optional<uint64_t> length){
    if(inbox.serve(request,expected,consume,length))return;
    require(expected==200);
    auto upload=localFixture::upload(request,produce);require(upload.peer=="desktop"&&upload.account=="123:pc"&&upload.target=="123:desktop");
    auto name=wide(upload.name);
    if(name==L"batch.bin"){require(upload.data=="test");return;}
    if(name==L"cancel-input.bin"){
        writeFixture(L"cancel-started","ok");
        require(cancel&&WaitForSingleObject(cancel,5000)==WAIT_OBJECT_0);
        throw Error{};
    }
    if(name==L"test & 安装包.apk"){require(upload.data=="fake apk");writeFixture(L"apk-ok","ok");}
    else if(name==L"test & 文本.txt"){require(upload.data=="test");writeFixture(L"file-ok","ok");}
    else if(name.ends_with(L".zip"))writeFixture(L"stream.zip",upload.data);
    else if(name.ends_with(L".png"))writeFixture(L"stream.png",upload.data);
    else throw Error{};
}
Network peerStatus(const string& selector,bool byIP,Deadline until) {
    auto net=localStatus(until,true,false);
    std::erase_if(net.peers,[&](const Peer& p){return (byIP?p.ip:p.key)!=selector;});
    return net;
}
Network localStatus(ULONGLONG until,bool peers,bool)
{
    if(peers)++statusCalls;else ++identityCalls;
    require(until > GetTickCount64());
    return localFixture::network(peers,inbox.switched);
}

bool unlocked()
{
    return !stopped()&&!locked;
}

wstring cli()
{
    wchar_t path[MAX_PATH]{};
    require(GetModuleFileNameW(nullptr, path, MAX_PATH) > 0);
    return path;
}

Adapter tailAdapter()
{
    if(!fixtureAdapter)return {};
    ULONG index = 0;
    require(GetBestInterface(htonl(INADDR_LOOPBACK), &index) == NO_ERROR && index);
    return {"127.0.0.1", index};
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
        require(tn::test::readFixtureFile(tn::test::path(root,tn::test::transferName))=="test");
        check(OleInitialize(nullptr));
        Finally oleUninitialize{[] { OleUninitialize(); }};

        step = "direct clipboard";
        testClipboardExchange();
        puts("ok: clipboard capture, routing and Taildrop");

        step="batch account validation";
        writeFixture(L"batch.bin","test");
        Payload batch;batch.paths.assign(3,root+L"\\batch.bin");
        statusCalls=identityCalls=0;
        require(localFixture::sendFiles(batch,"123:desktop"));
        require(statusCalls==1&&identityCalls==2*batch.paths.size());

        step="cancel active Taildrop";
        writeFixture(L"cancel-input.bin","fixture");Payload cancelItem;cancelItem.paths={root+L"\\cancel-input.bin"};
        ProgressBook book;auto progress=book.add(cancelItem);
        auto cancelled=worker([&]{require(!Job{cancelItem,{{"123:desktop",progress}},"123:pc","0123456789abcdef0123456789abcdef"}.deliver());});
        require(readFixture(L"cancel-started")=="ok");
        book.cancel(progress->snapshot().id);
        DWORD cancelCode=1;
        require(WaitForSingleObject(cancelled,3000)==WAIT_OBJECT_0&&GetExitCodeThread(cancelled,&cancelCode)&&cancelCode==0);
        tn::test::cancelled(progress);
        require(GetFileAttributesW((root+L"\\cancel-unexpected").c_str())==INVALID_FILE_ATTRIBUTES);
        puts("ok: cancel interrupts the active LocalAPI request");
        step="native atomic collector";
        auto dir=root+L"\\native-inbox";
        require(CreateDirectoryW(dir.c_str(),nullptr));
        {Handle existing(CreateFileW((dir+L"\\collected.txt").c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr));
         require(existing);writeAll(existing,"existing",8);}
        inbox.exercise(dir);
        require(readFile(dir+L"\\B",4)=="x"&&readFile(dir+L"\\C",4)=="x");
        require(readFile(dir+L"\\collected.txt",32)=="existing");
        require(readFile(dir+L"\\collected (1).txt",32)=="collected");
        require(readFile(dir+L"\\collected (1).txt:Zone.Identifier",128).find("ZoneId=3")!=string::npos);
        puts("ok: native collector rejects short input, preserves collision and quarantine");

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
