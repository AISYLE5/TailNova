// SPDX-License-Identifier: BSD-3-Clause
#include "archive.hpp"
#include "queue.hpp"
#include <cstdio>
namespace tn { void preview(HDC,RECT,UINT,bool,bool); }
using namespace tn;
namespace {
wstring dir;
Handle output(const wstring& name) {
    Handle h(CreateFileW((dir+L"\\"+name).c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr));
    require(h); return h;
}
void write(const wstring& name,const string& text) {
    auto h=output(name); writeAll(h,text.data(),text.size());
}
template<class F> void rejects(F run) {
    try { run(); } catch (const Error&) { return; }
    throw Error{};
}
void basic() {
    string body=R"({"BackendState":"Running","Self":{"ID":"pc","UserID":123,"Online":true,"TailscaleIPs":["100.64.0.1"]}})";
    string header="HTTP/1.0 200 OK\r\n";
    require(decodeLocalStatus(header+"\r\n"+body).identity=="123:pc");
    require(decodeLocalStatus(header+"Content-Length: "+std::to_string(body.size())+"\r\n\r\n"+body).online);
    rejects([&]{decodeLocalStatus("HTTP/1.0 403 Forbidden\r\n\r\n"+body);});
    rejects([&]{decodeLocalStatus(header+"content-length: 4\r\n\r\n"+body);});
    rejects([&]{decodeLocalStatus(header+"Transfer-Encoding: chunked\r\n\r\n"+body);});
    rejects([&]{decodeLocalStatus(header+"\r\n"+body.substr(0,body.size()-1));});
    rejects([&]{decodeLocalStatus(header+string(8192,'a')+"\r\n\r\n"+body);});
    rejects([]{status(GetTickCount64()-1);});
    auto net=parseStatus(R"({"BackendState":"Running","Self":{"ID":"pc","Online":true,"UserID":9007199254740993,"TailscaleIPs":["100.64.0.1"]},"Peer":{
        "a":{"ID":"a","HostName":"test\u673a","UserID":9007199254740993,"OS":"android","Online":true,"TailscaleIPs":["::1","100.64.0.2"]},
        "b":{"ID":"b","UserID":9007199254740992,"OS":"android","Online":true,"TailscaleIPs":["100.64.0.3"]},
        "c":{"ID":"c","UserID":9007199254740993,"OS":"android","Online":false,"TailscaleIPs":["100.64.0.4"]},
        "d":{"ID":"d","UserID":9007199254740993,"OS":"linux","Online":true,"TailscaleIPs":["100.64.0.5"]},
        "e":{"ID":"bad|id","UserID":9007199254740993,"OS":"android","Online":true,"TailscaleIPs":["100.64.0.6"]},
        "f":{"ID":"pc","UserID":9007199254740993,"OS":"android","Online":true,"TailscaleIPs":["100.64.0.7"]},
        "g":{"ID":"g","UserID":9007199254740993,"Tags":["tag:server"],"OS":"android","Online":true,"TailscaleIPs":["100.64.0.8"]}}})");
    require(net.online && net.byAddress("100.64.0.2") && !net.byAddress("100.64.0.3") && !net.byAddress("100.64.0.8"));
    auto stoppedNet=parseStatus(R"({"BackendState":"Stopped","Self":{"ID":"pc","UserID":123,"Online":true,"TailscaleIPs":["100.64.0.1"]}})");
    require(!stoppedNet.online);
    rejects([]{parseStatus(R"({"Self":{"UserID":123,"TailscaleIPs":["100.64.0.1"]}})");});
    require(net.phones.size()==1 && net.find("9007199254740993:a") && net.phones[0].name==L"test机");
    require(validKey(defaultKey) && validKey(0) && validKey(MAKELONG(7,VK_F11)));
    require(!validKey(MAKELONG(4,'A')) && !validKey(MAKELONG(1,VK_F12)));
    require(matchesIcon(L"Tailscale") && matchesIcon(L" tailscale: running") && matchesIcon(L"Tailscale – test")
        && !matchesIcon(L"Tailscale Backup") && !matchesIcon(L"My Tailscale"));
    SendQueue q;
    require(WaitForSingleObject(q.ready,0)==WAIT_TIMEOUT);
    for (int i=0;i<32;++i) { Job j; j.item.text=std::to_string(i); q.push(std::move(j)); }
    rejects([&]{q.push({});});
    Job job;
    for (int i=0;i<32;++i) {
        require(WaitForSingleObject(q.ready,0)==WAIT_OBJECT_0);
        require(q.pop(job) && job.item.text==std::to_string(i));
        if (!i) rejects([&]{q.push({});});
        q.finish();
    }
    require(WaitForSingleObject(q.ready,0)==WAIT_TIMEOUT);
    q.push({});
    require(WaitForSingleObject(q.ready,0)==WAIT_OBJECT_0 && q.pop(job));
    require(!q.pop(job));
    job.item.pixels=34*1024*1024;
    rejects([&]{q.push(job);});
}
void archiveTest() {
    rejects([]{tn::Folder f(L"C:\\");});
    rejects([]{tn::Folder f(L"\\\\host\\share");});
    tn::Folder folder(dir+L"\\测试目录");
    require(folder.name==L"测试目录.zip");
    auto h=output(L"sample.zip"); folder.write(h);
}
void imageTest() {
    Payload item;
    DWORD pixels[6]={0x112233,0x55ccff,0xffffff,0xdd2299,0x121212,0x787878};
    item.bitmap={CreateBitmap(3,2,1,32,pixels),[](void* h){DeleteObject(h);}};
    encodeImage(item);
    require(item.png.starts_with("\x89PNG\r\n\x1a\n"));
    encodeImage(item);
    write(L"image.png",item.png);
    item.png="bad";
    rejects([&]{encodeImage(item);});
}
void render(UINT dpi,bool picker,bool dark,bool zh) {
    chinese=zh;
    int w=MulDiv(504,dpi,96),h=MulDiv(464,dpi,96);
    HDC dc=CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    auto& head=info.bmiHeader;
    head.biSize=sizeof head; head.biWidth=w; head.biHeight=-h; head.biPlanes=1;
    head.biBitCount=32; head.biCompression=BI_RGB;
    void* data=nullptr;
    auto bmp=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);
    require(bmp && data);
    auto old=SelectObject(dc,bmp);
    preview(dc,{0,0,w,h},dpi,dark,picker);
    GdiFlush();
    BITMAPFILEHEADER file{};
    file.bfType=0x4d42; file.bfOffBits=sizeof file+sizeof head; file.bfSize=file.bfOffBits+w*h*4;
    auto out=output(wstring(picker?L"picker":L"menu")+(zh?L"-zh":L"-en")+(dark?L"-dark-":L"-light-")+std::to_wstring(dpi)+L".bmp");
    writeAll(out,&file,sizeof file); writeAll(out,&head,sizeof head); writeAll(out,data,w*h*4);
    SelectObject(dc,old); DeleteObject(bmp); DeleteDC(dc);
}
}
int wmain(int argc,wchar_t** argv) {
    if (argc!=2) return 2;
    dir=argv[1];
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    OleInitialize(nullptr);
    const char* step="network, hotkeys and queue";
    try {
        basic(); puts("Network, hotkeys, tray names and FIFO: PASS");
        step="zip"; archiveTest();
        step="image"; imageTest(); puts("WIC: PASS");
        step="render";
        for (bool picker:{true,false}) for (bool zh:{true,false}) for (bool dark:{true,false})
            for (UINT dpi:{96,144,192}) render(dpi,picker,dark,zh);
        puts("Direct2D previews: PASS");
        step="tray";
        RECT r{};
        if (locate(r)) printf("Live Tailscale tray icon: %ld x %ld px\n",r.right-r.left,r.bottom-r.top);
        else puts("Live tray icon not visible or ambiguous");
        OleUninitialize();
        return 0;
    } catch (...) { fprintf(stderr,"Failed: %s\n",step); return 1; }
}
