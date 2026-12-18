// SPDX-License-Identifier: BSD-3-Clause
#include "archive.hpp"
#include "wire.hpp"
#include "queue.hpp"
#include <cstdio>
namespace tb { void preview(HDC,RECT,UINT,bool,bool); }
using namespace tb;
namespace {
wstring dir;
Handle output(const wstring& name) {
    Handle h(CreateFileW((dir+L"\\"+name).c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr));
    require(h); return h;
}
void write(const wstring& name,const string& text) {
    auto h=output(name); writeAll(h,text.data(),text.size());
}
string read(const wstring& name) { return readFile(dir+L"\\"+name,350000); }
template<class F> void rejects(F run) {
    try { run(); } catch (const Error&) { return; }
    throw Error{};
}
void interop() {
    string phone="100.64.0.1",pc="100.64.0.2";
    auto id=newId(),secret=randomBytes(32);
    Rsa pair;
    write(L"key",base64(secret));
    auto request=header(id,pc,phone)+"ASK:"+base64(pair.modulus());
    write(L"ask",request);
    rejects([&]{Packet(request,newId());});
    rejects([&]{Packet(request+"x",id);});
    rejects([&]{Packet(request.substr(0,41)+"1000000000000"+request.substr(54),id);});
    auto h=header(newId(),pc,phone);
    rejects([&]{seal(h,secret,"");});
    rejects([&]{seal(h,secret,string("a\0b",3));});
    rejects([&]{seal(h,secret,string(textLimit+1,'x'));});
    rejects([&]{seal(h,secret,"\xff");});
    string samples[]={"  中文😺\r\n\t$HOME \"' \\ && <>&|% \n ","https://example.com/?q=你好",string(textLimit,'x')};
    for (int i=0;i<3;++i) {
        write(L"text"+std::to_wstring(i),samples[i]);
        write(L"win"+std::to_wstring(i),seal(header(newId(),pc,phone),secret,samples[i]));
    }
    auto java=[](bool check) {
        auto path=L"\""+dir+L"\"";
        require(_wspawnlp(_P_WAIT,L"java.exe",L"java.exe",L"-cp",path.c_str(),L"com.paras.tailbridge.Interop",
            path.c_str(),check?L"check":nullptr,nullptr)==0);
    };
    java(false);
    auto reply=Packet(read(L"replyJava"),id);
    require(reply.kind==Packet::Reply && reply.from==phone && reply.to==pc);
    auto key=pair.unwrap(reply.content);
    require(key==secret);
    require(Packet(read(L"proof"),reply.dataId).open(key)=="test");
    for (int i=0;i<3;++i) {
        string s=read(L"android"+std::to_wstring(i));
        Packet packet(s,s.substr(8,32));
        require(packet.from==phone && packet.to==pc && packet.open(key)==samples[i]);
        rejects([&]{packet.open(randomBytes(32));});
        packet.header.back()='X';
        rejects([&]{packet.open(key);});
        require(fresh(packet.time,0,packet.time) && !fresh(packet.time,packet.time,packet.time)
            && !fresh(packet.time,0,packet.time+120001) && !fresh(packet.time,0,packet.time-15001));
    }
    auto ask=read(L"askJava");
    Packet javaAsk(ask,ask.substr(8,32));
    write(L"reply",header(javaAsk.id,pc,phone)+"KEY:"+reply.dataId+":"+base64(wrap(javaAsk.content,key)));
    java(true);
}
void basic() {
    auto net=parseStatus(R"({"Self":{"UserID":9007199254740993,"TailscaleIPs":["100.64.0.1"]},"Peer":{
        "a":{"ID":"a","HostName":"test\u673a","UserID":9007199254740993,"OS":"android","Online":true,"TailscaleIPs":["::1","100.64.0.2"]},
        "b":{"ID":"b","UserID":9007199254740992,"OS":"android","Online":true,"TailscaleIPs":["100.64.0.3"]},
        "c":{"ID":"c","UserID":9007199254740993,"OS":"android","Online":false,"TailscaleIPs":["100.64.0.4"]},
        "d":{"ID":"d","UserID":9007199254740993,"OS":"linux","Online":true,"TailscaleIPs":["100.64.0.5"]}}})");
    require(net.phones.size()==1 && net.find("9007199254740993:a") && net.phones[0].name==L"test机");
    require(validKey(defaultKey) && validKey(0) && validKey(MAKELONG(7,VK_F11)));
    require(!validKey(MAKELONG(4,'A')) && !validKey(MAKELONG(1,VK_F12)));
    require(matchesIcon(L"Tailscale") && matchesIcon(L" tailscale: running") && matchesIcon(L"Tailscale – test")
        && !matchesIcon(L"Tailscale Backup") && !matchesIcon(L"My Tailscale"));
    SendQueue q;
    for (int i=0;i<32;++i) { Job j; j.item.text=std::to_string(i); q.push(std::move(j)); }
    rejects([&]{q.push({});});
    Job job;
    for (int i=0;i<32;++i) require(q.pop(job) && job.item.text==std::to_string(i));
    require(!q.pop(job));
    job.item.pixels=34*1024*1024;
    rejects([&]{q.push(job);});
}
void archiveTest() {
    rejects([]{tb::Folder f(L"C:\\");});
    rejects([]{tb::Folder f(L"\\\\host\\share");});
    tb::Folder folder(dir+L"\\测试目录");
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
        step="interop"; interop(); puts("Native <-> Android: PASS");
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
