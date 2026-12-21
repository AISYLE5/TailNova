// SPDX-License-Identifier: BSD-3-Clause
// A real loopback HTTP exchange with the Android Go transport and a mock CLI.
#include "process.hpp"
#include <iphlpapi.h>
#include "queue.hpp"
#include <cstdio>
using namespace tb;
namespace {
wstring root;
const string phone="127.0.0.2",key="123:phone";
SendQueue pending;
std::atomic_int writes=0;
void sink(HWND,const wstring& value) {
    require(value==L"手机 → Windows\r\n");
    ++writes;
}
string readFile(const wstring& path,DWORD limit) {
    Handle file(CreateFileW(path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr));
    require(file);
    DWORD n=GetFileSize(file,nullptr),got=0;
    require(n && n<=limit);
    string raw(n,0);
    require(ReadFile(file,raw.data(),n,&got,nullptr) && got==n);
    return raw;
}
void write(const wstring& name,const string& text) {
    Handle h(CreateFileW((root+L"\\"+name).c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr));
    require(h);
    writeAll(h,text.data(),text.size());
}
string read(const wstring& name) {
    for (int i=0;i<100;++i) {
        try { return readFile(root+L"\\"+name,8000000); }
        catch (Error&) { Sleep(50); }
    }
    throw Error{};
}
int mock(int argc,wchar_t** argv) {
    if (argc==2 && wstring(argv[1])==L"--sink") {
        string block(16384,'x');
        writeAll(GetStdHandle(STD_OUTPUT_HANDLE),block.data(),block.size());
        writeAll(GetStdHandle(STD_ERROR_HANDLE),block.data(),block.size());
        return 0;
    }
    require(argc>=5 && wstring(argv[1])==L"file" && wstring(argv[2])==L"cp" && wstring(argv[argc-1])==wide(phone)+L":");
    wstring name;
    for (int i=3;i+1<argc;++i) if (wstring(argv[i])==L"--name") name=argv[i+1];
    if (name.empty()) {
        require(argc==7);
        if (wstring(argv[5])==root+L"\\test & 安装包.apk") {
            require(read(L"test & 安装包.apk")=="fake apk");
            write(L"apk-ok","ok");
        } else {
            require(wstring(argv[5])==root+L"\\test & 文本.txt");
            write(L"file-ok","ok");
        }
        return 0;
    }
    string raw;
    char buf[8192];
    DWORD n;
    while (ReadFile(GetStdHandle(STD_INPUT_HANDLE),buf,sizeof buf,&n,nullptr) && n) raw.append(buf,n);
    if (name.ends_with(L".zip")) { write(L"stream.zip",raw); return 0; }
    if (name.ends_with(L".png")) { write(L"stream.png",raw); return 0; }
    throw Error{};
}
void addData(IDataObject* obj,UINT type,const wstring& s) {
    FORMATETC fmt{CLIPFORMAT(type),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    STGMEDIUM m{};
    m.tymed=TYMED_HGLOBAL;
    size_t offset=type==CF_HDROP?sizeof(DROPFILES):0;
    m.hGlobal=GlobalAlloc(GHND,offset+s.size()*2+4);
    auto p=(BYTE*)GlobalLock(m.hGlobal);
    require(p);
    if (offset) {
        auto drop=(DROPFILES*)p;
        drop->pFiles=offset; drop->fWide=TRUE;
    }
    memcpy(p+offset,s.data(),s.size()*2);
    GlobalUnlock(m.hGlobal);
    check(obj->SetData(&fmt,&m,TRUE));
}
void addBytes(IDataObject* obj,UINT type,const void* bytes,size_t n) {
    FORMATETC format{CLIPFORMAT(type),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    auto h=GlobalAlloc(GMEM_MOVEABLE,n);
    require(h);
    Finally free{[&]{if (h) GlobalFree(h);}};
    auto p=GlobalLock(h);
    require(p);
    memcpy(p,bytes,n);
    GlobalUnlock(h);
    STGMEDIUM data{};
    data.tymed=TYMED_HGLOBAL;
    data.hGlobal=h;
    check(obj->SetData(&format,&data,TRUE));
    h=nullptr;
}
ComPtr<IDataObject> dataObject(UINT type,const wstring& s) {
    ComPtr<IDataObject> obj;
    check(SHCreateDataObject(nullptr,0,nullptr,nullptr,IID_PPV_ARGS(&obj)));
    addData(obj.Get(),type,s);
    return obj;
}
ComPtr<IDataObject> clipboardFixture;
int clipboardReads=0;
HRESULT WINAPI getFixtureClipboard(IDataObject** object) {
    ++clipboardReads;
    return clipboardFixture.CopyTo(object);
}
void shortcuts() {
    const wstring text=L"Windows → 手机\r\n第二行";
    const auto initialReads=clipboardReads;
    clipboardFixture=dataObject(CF_UNICODETEXT,text);
    auto capture=[&] { return captureClipboardJob(SendMode::ClipboardHotkey,key,getFixtureClipboard); };
    auto plain=capture();
    require(plain.mode==SendMode::ClipboardHotkey && plain.destination==key);
    require(!plain.item.previewClipboard && plain.item.text==utf8(text) && plain.item.paths.empty());
    require(plain.item.text==extract(clipboardFixture.Get()).text);
    pending.push(std::move(plain));

    const auto apk=root+L"\\test & 安装包.apk";
    // A path written as text must remain text, not silently send a file.
    clipboardFixture=dataObject(CF_UNICODETEXT,L"\""+apk+L"\"");
    auto path=capture();
    require(!path.item.previewClipboard && path.item.paths.empty() && path.item.text==utf8(L"\""+apk+L"\""));
    // Explorer can expose both text and a file list; explicit file data wins.
    addData(clipboardFixture.Get(),CF_HDROP,apk);
    const auto preferredEffect=RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    require(preferredEffect);
    const DWORD cut=DROPEFFECT_MOVE;
    addBytes(clipboardFixture.Get(),preferredEffect,&cut,sizeof cut);
    auto file=capture();
    require(!file.item.previewClipboard && file.item.paths==PathList{apk} && file.item.text.empty());
    require(file.item.paths==extract(clipboardFixture.Get()).paths);
    pending.push(std::move(file));
    auto cutFixture=clipboardFixture;

    const auto folder=root+L"\\测试目录";
    wstring multi=apk;
    multi.push_back(L'\0');
    multi+=folder;
    clipboardFixture=dataObject(CF_HDROP,multi);
    auto files=capture();
    require(!files.item.previewClipboard && files.item.paths==PathList{apk,folder} && files.item.text.empty());

    const auto png=read(L"image.png");
    clipboardFixture=dataObject(CF_UNICODETEXT,L"Alternative text for the image");
    const auto pngFormat=RegisterClipboardFormatW(L"PNG");
    require(pngFormat);
    addBytes(clipboardFixture.Get(),pngFormat,png.data(),png.size());
    auto image=capture();
    require(!image.item.previewClipboard && image.item.text.empty() && image.item.paths.empty() && image.item.png==png);
    pending.push(std::move(image));
    auto manual=captureClipboardJob(SendMode::ClipboardButton,key,getFixtureClipboard);
    require(manual.mode==SendMode::ClipboardButton && manual.item.previewClipboard && manual.item.png==png);

    // No default means no clipboard read, regardless of the contents.
    bool missingRejected=false;
    try { (void)captureClipboardJob(SendMode::ClipboardHotkey,{},getFixtureClipboard); }
    catch (const Error&) { missingRejected=true; }
    require(missingRejected && clipboardReads==initialReads+6);

    // A later clipboard change must not change what was already queued.
    clipboardFixture.Reset();
    bool emptyRejected=false;
    try { (void)capture(); }
    catch (const Error&) { emptyRejected=true; }
    require(emptyRejected && clipboardReads==initialReads+7);

    Job job;
    int previews=0,pickers=0,attempts=0;
    auto confirm=[&](const string&)->std::optional<bool> { ++previews; return true; };
    auto pick=[&](const Payload&) { ++pickers; return key; };
    auto deliver=[&](const string& target) {
        ++attempts;
        return job.item.text.empty()?sendFiles(job.item,target):sendText(target,job.item.text);
    };
    require(pending.pop(job) && job.item.text==utf8(text));
    pending.finish();
    routeJob(job,deliver,confirm,pick);
    require(read(L"result")==utf8(text));

    write(L"test & 安装包.apk","fake apk");
    require(pending.pop(job) && job.item.paths==PathList{apk});
    pending.finish();
    routeJob(job,deliver,confirm,pick);
    require(read(L"apk-ok")=="ok" && read(L"test & 安装包.apk")=="fake apk");
    FORMATETC effect{CLIPFORMAT(preferredEffect),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    STGMEDIUM data{};
    check(cutFixture->GetData(&effect,&data));
    Finally freeEffect{[&]{ReleaseStgMedium(&data);}};
    auto originalEffect=static_cast<const DWORD*>(GlobalLock(data.hGlobal));
    require(originalEffect);
    Finally unlockEffect{[&]{GlobalUnlock(data.hGlobal);}};
    require(*originalEffect==DROPEFFECT_MOVE);


    require(pending.pop(job) && job.item.png==png);
    pending.finish();
    encodeImage(job.item);
    routeJob(job,deliver,confirm,pick);
    require(read(L"stream.png")==job.item.png && !pending.pop(job));
    require(attempts==3 && previews==0 && pickers==0);

    // Another phone is online. The missing default must not try that phone,
    // and must not ask the user to choose it.
    job={Payload{},"123:missing",SendMode::ClipboardHotkey};
    bool offlineRejected=false;
    try { routeJob(job,deliver,confirm,pick); }
    catch (const Error&) { offlineRejected=true; }
    require(offlineRejected && attempts==4 && previews==0 && pickers==0);
    job.destination.clear();
    missingRejected=false;
    try { routeJob(job,deliver,confirm,pick); }
    catch (const Error&) { missingRejected=true; }
    require(missingRejected && attempts==4 && previews==0 && pickers==0);

    // The manual button still confirms with a default and can choose if
    // there is no default. Tray jobs keep their separate direct behavior.
    auto cancelPreview=[&](const string&)->std::optional<bool> { ++previews; return false; };
    auto track=[&](const string& target) { require(target==key); ++attempts; return true; };
    routeJob(manual,track,cancelPreview,pick);
    require(attempts==4 && previews==1 && pickers==0);
    manual.destination.clear();
    routeJob(manual,track,cancelPreview,pick);
    require(attempts==5 && previews==1 && pickers==1);
    Job tray{Payload{},key};
    routeJob(tray,track,cancelPreview,pick);
    require(attempts==6 && previews==1 && pickers==1);
}
void drops() {
    RECT slot{100,80,148,152},moved{101,80,149,152};
    POINT pt{115,89};
    auto text=dataObject(CF_UNICODETEXT,L"Windows → 手机");
    auto files=dataObject(CF_HDROP,root+L"\\test & 文本.txt");
    require(!dispatchDrop(text.Get(),slot,moved,pt,DROPEFFECT_COPY));
    require(!dispatchDrop(text.Get(),slot,slot,{148,90},DROPEFFECT_COPY));
    require(!dispatchDrop(text.Get(),slot,slot,pt,DROPEFFECT_MOVE));
    require(dispatchDrop(text.Get(),slot,slot,pt,DROPEFFECT_COPY)==DROPEFFECT_COPY);
    require(dispatchDrop(files.Get(),slot,slot,pt,DROPEFFECT_COPY)==DROPEFFECT_COPY);
    Job job;
    require(pending.pop(job) && job.item.text=="Windows → 手机");
    pending.finish();
    require(pending.pop(job) && job.item.paths.size()==1);
    pending.finish();
    job.item.paths.push_back(root+L"\\测试目录");
    sendFiles(job.item,key);
    require(read(L"file-ok")=="ok" && read(L"stream.zip")==read(L"sample.zip"));
    require(!pending.pop(job));
}
void clipboardExchange() {
    Handle stop(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    stopping=stop;
    auto thread=worker([]{
        Listener listener;
        listener.dispatch(true,nullptr,sink);
        require(listener.server!=INVALID_SOCKET);
        locked=true;
        listener.dispatch(true,nullptr,sink);
        require(listener.server==INVALID_SOCKET && listener.timeout()==INFINITE);
        Listener other;
        locked=false;
        other.dispatch(true,nullptr,sink);
        require(other.server!=INVALID_SOCKET);
        locked=true;
        other.dispatch(true,nullptr,sink);
        locked=false;
        while (!stopped()) {
            HANDLE events[]={stopping,listener.changes,listener.ready()};
            auto event=WaitForMultipleObjects(3,events,FALSE,listener.timeout());
            if (event==0 || event==WAIT_FAILED) break;
            listener.dispatch(event!=2,nullptr,sink);
        }
        if (listener.client) WaitForSingleObject(listener.client,INFINITE);
    });
    Finally finish{[&]{SetEvent(stop); WaitForSingleObject(thread,INFINITE); stopping=nullptr;}};
    shortcuts();
    require(read(L"finish")=="ok" && writes==1);
}
}
namespace tb {
std::atomic_bool locked=false;
HANDLE stopping=nullptr;
Network localStatus(ULONGLONG until) {
    require(until>GetTickCount64());
    return parseStatus(R"({"BackendState":"Running","Self":{"ID":"pc","Online":true,"UserID":123,"TailscaleIPs":["127.0.0.1"]},"Peer":{"p":{"UserID":123,"ID":"phone","HostName":"Test","OS":"android","Online":true,"TailscaleIPs":["127.0.0.2"]}}})");
}
bool unlocked() { return !stopped(); }
wstring cli() {
    wchar_t path[MAX_PATH]{};
    require(GetModuleFileNameW(nullptr,path,MAX_PATH)>0);
    return path;
}
Adapter tailAdapter() {
    ULONG index=0;
    require(GetBestInterface(htonl(INADDR_LOOPBACK),&index)==NO_ERROR && index);
    return {"127.0.0.1",index};
}
void enqueue(Payload item) { pending.push({std::move(item),key}); }
void notify(const wchar_t*) {}
}
int wmain(int argc,wchar_t** argv) {
    const char* step="fixture";
    try {
        if (argc>1) {
            auto env=_wgetenv(L"TN_NATIVE_FIXTURE");
            require(env); root=env; return mock(argc,argv);
        }
        wchar_t path[32768];
        require(GetCurrentDirectoryW(32768,path)>0);
        root=path;
        require(SetEnvironmentVariableW(L"TN_NATIVE_FIXTURE",root.c_str()));
        {
            auto child=launch(cli(),L"--sink",true);
            child.input.close();
            DWORD code=1;
            require(!child.output && WaitForSingleObject(child.process,5000)==WAIT_OBJECT_0 &&
                GetExitCodeProcess(child.process,&code) && !code);
            puts("File collector without output pipe: PASS");
        }
        WSADATA sockets{};
        require(!WSAStartup(MAKEWORD(2,2),&sockets));
        Finally cleanup{[]{WSACleanup();}};
        write(L"test & 文本.txt","test");
        check(OleInitialize(nullptr));
        step="direct clipboard"; clipboardExchange(); puts("Clipboard shortcut: direct to default only, no preview or picker; text, files and PNG mocked sends: PASS");
        step="OLE and mocked send"; drops(); puts("OLE drop, text, files and ZIP pipe: PASS");
        puts("Direct clipboard HTTP exchange with Android: PASS");
        OleUninitialize();
        return 0;
    } catch (...) { fprintf(stderr,"Failed: %s\n",step); return 1; }
}
