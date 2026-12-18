// SPDX-License-Identifier: BSD-3-Clause
// Link the real tray, clipboard parser, watcher, transport and wire modules
// against an isolated inbox and a stand-in for tailscale.exe.
#include "wire.hpp"
#include "queue.hpp"
#include <cstdio>
using namespace tb;
namespace {
wstring root;
const string pc="100.64.0.1",phone="100.64.0.2",key="123:phone";
SendQueue pending;
std::atomic_int writes=0;
void sink(HWND,const wstring& value) {
    require(value==L"手机 → Windows\r\n");
    ++writes;
}
wstring filename(const string& id) { return L"TBCLIP2-"+wide(id)+L".tbclip"; }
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
    if (argc==3 && wstring(argv[1])==L"status") {
        string data=R"({"Self":{"UserID":123,"TailscaleIPs":["100.64.0.1"]},"Peer":{"p":{"UserID":123,"ID":"phone","HostName":"Test","OS":"android","Online":true,"TailscaleIPs":["100.64.0.2"]}}})";
        writeAll(GetStdHandle(STD_OUTPUT_HANDLE),data.data(),data.size());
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
        } else if (wstring(argv[5])==root+L"\\selected tool.exe") {
            require(read(L"selected tool.exe")=="synthetic selection");
            write(L"exe-ok","ok");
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
    Packet p(raw,utf8(name.substr(8,32)));
    require(p.from==pc && p.to==phone);
    if (p.kind==Packet::Ask) {
        auto id=newId(),secret=randomBytes(32);
        write(L"secret",secret);
        write(L"in\\"+name,header(p.id,phone,pc)+"KEY:"+id+":"+base64(wrap(p.content,secret)));
    } else if (p.kind==Packet::Reply) write(L"mockReply",raw);
    else write(L"result",p.open(read(L"secret")));
    return 0;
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
    require(!newClipboardCopy(41,41,700,700)); // Old clipboard is not a new copy.
    require(!newClipboardCopy(41,42,701,700)); // A different process changed it.
    require(!newClipboardCopy(0,42,700,700) && !newClipboardCopy(41,42,0,700));
    require(newClipboardCopy(41,42,700,700));
    const wstring text=L"Windows → 手机\r\n第二行";
    clipboardFixture=dataObject(CF_UNICODETEXT,text);
    auto plain=capture(getFixtureClipboard);
    require(plain.text==utf8(text) && plain.paths.empty());
    require(plain.text==extract(clipboardFixture.Get()).text);
    clipboardFixture=dataObject(CF_UNICODETEXT,L"Stale clipboard");
    auto reads=clipboardReads;
    auto selectedText=shortcutPayload(std::move(plain),getFixtureClipboard);
    require(clipboardReads==reads && !selectedText.previewClipboard && selectedText.text==utf8(text));
    enqueue(std::move(selectedText));
    const auto apk=root+L"\\test & 安装包.apk";
    clipboardFixture=dataObject(CF_UNICODETEXT,L"\""+apk+L"\"");
    auto path=shortcutPayload({},getFixtureClipboard);
    require(path.previewClipboard && path.paths.empty() && path.text==utf8(L"\""+apk+L"\""));
    addData(clipboardFixture.Get(),CF_HDROP,apk);
    auto file=capture(getFixtureClipboard);
    require(file.paths==PathList{apk} && file.text.empty());
    require(file.paths==extract(clipboardFixture.Get()).paths);
    enqueue(std::move(file));
    clipboardFixture.Reset();
    Job job;
    require(pending.pop(job) && job.item.text==utf8(text));
    auto net=status();
    auto peer=net.find(job.destination); require(peer);
    sendText(*peer,net.pc,job.item.text);
    require(read(L"result")==utf8(text));
    write(L"test & 安装包.apk","fake apk");
    require(pending.pop(job) && job.item.paths==PathList{apk});
    require(sendFiles(job.item,job.destination) && read(L"apk-ok")=="ok" && !pending.pop(job));

    const auto exe=root+L"\\selected tool.exe";
    write(L"selected tool.exe","synthetic selection");
    PIDLIST_ABSOLUTE id=nullptr;
    check(SHParseDisplayName(exe.c_str(),nullptr,&id,0,nullptr));
    Finally freeId{[&]{CoTaskMemFree(id);}};
    PCIDLIST_ABSOLUTE ids[]={id};
    ComPtr<IShellItemArray> items;
    check(SHCreateShellItemArrayFromIDLists(1,ids,&items));
    Payload selection;
    selection.paths=selectionPaths(items.Get());
    clipboardFixture=dataObject(CF_UNICODETEXT,L"Stale clipboard");
    reads=clipboardReads;
    enqueue(shortcutPayload(std::move(selection),getFixtureClipboard));
    require(clipboardReads==reads && pending.pop(job) && !job.item.previewClipboard &&
        job.item.paths==PathList{exe} && job.item.text.empty());
    require(sendFiles(job.item,job.destination) && read(L"exe-ok")=="ok" && !pending.pop(job));
    clipboardFixture.Reset();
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
    require(pending.pop(job) && job.item.paths.size()==1);
    job.item.paths.push_back(root+L"\\测试目录");
    sendFiles(job.item,key);
    require(read(L"file-ok")=="ok" && read(L"stream.zip")==read(L"sample.zip"));
    Payload image; image.png=read(L"image.png");
    sendFiles(image,key);
    require(read(L"stream.png")==image.png && !pending.pop(job));
}
void incoming() {
    Handle stop(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    stopping=stop;
    auto thread=worker([]{watch(nullptr,sink);});
    Finally finish{[&]{SetEvent(stop); WaitForSingleObject(thread,INFINITE); stopping=nullptr;}};
    Rsa pair;
    auto id=newId();
    write(L"in\\"+filename(id),header(id,phone,pc)+"ASK:"+base64(pair.modulus()));
    Packet reply(read(L"mockReply"),id);
    require(reply.kind==Packet::Reply);
    auto secret=pair.unwrap(reply.content);
    auto data=seal(header(reply.dataId,phone,pc),secret,"手机 → Windows\r\n");
    auto name=L"in\\"+filename(reply.dataId);
    write(name,data);
    for (int i=0;i<100 && !writes;++i) Sleep(50);
    require(writes==1);
    for (int i=0;i<100 && GetFileAttributesW((root+L"\\"+name).c_str())!=INVALID_FILE_ATTRIBUTES;++i) Sleep(20);
    write(name,data);
    Sleep(300);
    require(writes==1);
}
}
namespace tb {
std::atomic_bool locked=false;
HANDLE stopping=nullptr;
bool unlocked() { return !stopped(); }
wstring cli() {
    wchar_t path[MAX_PATH]{};
    require(GetModuleFileNameW(nullptr,path,MAX_PATH)>0);
    return path;
}
wstring inboxDirectory() { return root+L"\\in"; }
wstring recoveryDirectory() { return root+L"\\consumed"; }
void enqueue(Payload item) { pending.push({std::move(item),key}); }
void notify(const wchar_t*) {}
}
int wmain(int argc,wchar_t** argv) {
    const char* step="fixture";
    try {
        if (argc>1) {
            auto env=_wgetenv(L"TB_NATIVE_FIXTURE");
            require(env); root=env; return mock(argc,argv);
        }
        wchar_t path[32768];
        require(GetCurrentDirectoryW(32768,path)>0);
        root=path;
        require(SetEnvironmentVariableW(L"TB_NATIVE_FIXTURE",root.c_str()));
        require(CreateDirectoryW(inboxDirectory().c_str(),nullptr) && CreateDirectoryW(recoveryDirectory().c_str(),nullptr));
        write(L"test & 文本.txt","test");
        check(OleInitialize(nullptr));
        step="OLE shortcut snapshot"; shortcuts(); puts("Shortcut: selected text/EXE, clipboard preview, OLE APK and mocked sends: PASS");
        step="OLE and mocked send"; drops(); puts("OLE drop, text, files, ZIP and PNG pipes: PASS");
        step="watcher"; incoming(); puts("Inbox challenge, delivery and replay: PASS");
        OleUninitialize();
        return 0;
    } catch (...) { fprintf(stderr,"Failed: %s\n",step); return 1; }
}
