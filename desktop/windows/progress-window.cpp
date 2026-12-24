// SPDX-License-Identifier: BSD-3-Clause
#include "progress-window.hpp"
#include "visual.hpp"
#include <dwmapi.h>
#include <oleacc.h>

namespace tn {
namespace {
constexpr UINT updateMessage=WM_APP+30;
constexpr UINT_PTR hideTimer=1;
constexpr int widthDip=420,rowHeight=102,headHeight=68;
}
struct ProgressWindow::View {
    ProgressBook& book;
    HWND hwnd{};
    struct Dispatch{std::atomic_bool pending=false,reveal=false;std::atomic<HWND> hwnd=nullptr;};
    std::shared_ptr<Dispatch> dispatch=std::make_shared<Dispatch>();
    std::unique_ptr<visual::Canvas> canvas;
    UINT dpi=96;
    bool manual=false,standalone=false;
    DWORD extended=WS_EX_TOOLWINDOW;
    ProgressListing listing;
    explicit View(ProgressBook& b,bool direct):book(b),standalone(direct){
        extended=standalone?WS_EX_APPWINDOW:WS_EX_TOOLWINDOW;
        WNDCLASSW cls{};cls.lpfnWndProc=proc;cls.hInstance=GetModuleHandleW(nullptr);
        cls.lpszClassName=L"TailNova.SendProgress";cls.hIcon=LoadIconW(cls.hInstance,MAKEINTRESOURCEW(101));
        cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        require(RegisterClassW(&cls)||GetLastError()==ERROR_CLASS_ALREADY_EXISTS);
        hwnd=CreateWindowExW(extended,cls.lpszClassName,tr(L"发送进度",L"Send progress"),
            WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|(standalone?WS_MINIMIZEBOX:0),0,0,1,1,nullptr,nullptr,cls.hInstance,this);
        require(hwnd);
        dispatch->hwnd=hwnd;std::weak_ptr<Dispatch> weak=dispatch;
        book.onChange([weak](bool show){
            if(auto d=weak.lock()){
                if(show)d->reveal=true;
                if(!d->pending.exchange(true)){
                    auto w=d->hwnd.load();if(!w||!PostMessageW(w,updateMessage,0,0))d->pending=false;
                }
            }
        });
    }
    ~View(){book.onChange({});dispatch->hwnd=nullptr;if(hwnd)DestroyWindow(hwnd);}
    void theme(){
        BOOL dark=visual::isDark();
        DwmSetWindowAttribute(hwnd,20,&dark,sizeof dark);
        DWORD corner=2;DwmSetWindowAttribute(hwnd,33,&corner,sizeof corner);
    }
    void resize(bool opening){
        dpi=GetDpiForWindow(hwnd);
        POINT at{};GetCursorPos(&at);
        if(!opening){RECT r{};GetWindowRect(hwnd,&r);at={r.left,r.top};}
        auto monitor=MonitorFromPoint(at,MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{sizeof info};GetMonitorInfoW(monitor,&info);
        int room=MulDiv(info.rcWork.bottom-info.rcWork.top,96,dpi)-headHeight-70;
        size_t limit=size_t(std::clamp(room/rowHeight,1,4));
        if(listing.rows.size()>limit)listing=book.listing(limit);
        auto hDip=headHeight+std::max(1,int(listing.rows.size()))*rowHeight+14;
        RECT r{0,0,MulDiv(widthDip,dpi,96),MulDiv(hDip,dpi,96)};
        AdjustWindowRectExForDpi(&r,WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|(standalone?WS_MINIMIZEBOX:0),FALSE,extended,dpi);
        int w=r.right-r.left,h=r.bottom-r.top,margin=MulDiv(18,dpi,96);
        int x=opening?info.rcWork.right-w-margin:int(at.x),y=opening?info.rcWork.bottom-h-margin:int(at.y);
        x=std::max(int(info.rcWork.left),std::min(x,int(info.rcWork.right)-w));
        y=std::max(int(info.rcWork.top),std::min(y,int(info.rcWork.bottom)-h));
        SetWindowPos(hwnd,HWND_TOP,x,y,w,h,SWP_NOACTIVATE|(opening?SWP_SHOWWINDOW:SWP_NOZORDER));
    }
    void update(bool reveal,bool requested=false){
        listing=book.listing();
        if(requested)manual=true;
        if(reveal&&!requested)manual=false;
        KillTimer(hwnd,hideTimer);
        bool shown=IsWindowVisible(hwnd);
        if((reveal||requested)&&!locked){
            if(!shown){theme();resize(true);shown=true;}
        }
        if(!shown)return;
        resize(false);
        auto title=wstring(tr(L"发送进度",L"Send progress"));
        if(!listing.rows.empty())title+=L" · "+sendPhaseLabel(listing.rows.front());
        SetWindowTextW(hwnd,title.c_str());
        InvalidateRect(hwnd,nullptr,FALSE);
        if(!manual&&!listing.active&&!listing.queued&&!listing.failed&&!listing.rows.empty())SetTimer(hwnd,hideTimer,2600,nullptr);
    }
    void draw(HDC dc,RECT r){
        if(!canvas)canvas=std::make_unique<visual::Canvas>();
        auto& cv=*canvas;auto c=visual::palette(visual::isDark());cv.begin(dc,r,float(dpi));
        cv.dc->SetTransform(D2D1::Matrix3x2F::Identity());cv.dc->Clear(D2D1::ColorF(c.bg));
        float right=float(r.right-r.left)*96.f/dpi;
        cv.text(tr(L"发送进度",L"Send progress"),{18,9,right-18,39},c.ink,visual::Canvas::Title);
        wstring summary;
        if(listing.active||listing.queued){
            summary=std::to_wstring(listing.active)+tr(L" 个发送中",L" sending")+
                L" · "+std::to_wstring(listing.queued)+tr(L" 个等待",L" queued");
            if(listing.hidden)summary+=L" · "+std::to_wstring(listing.hidden)+tr(L" 个未展开",L" more");
        }else summary=listing.rows.empty()?tr(L"暂无发送任务",L"No sends yet"):tr(L"最近发送",L"Recent sends");
        cv.text(summary,{18,39,right-18,64},c.muted,visual::Canvas::Small);
        float y=headHeight;
        for(auto& row:listing.rows){
            cv.box({14,y,right-14,y+rowHeight-6},12,c.panel);
            auto name=row.file.empty()?row.label:row.file;
            cv.text(name,{26,y+5,right-118,y+26},c.ink,visual::Canvas::Medium);
            cv.text(sendPhaseLabel(row),{right-118,y+5,right-25,y+26},
                row.phase==SendPhase::Failed?c.bad:row.phase==SendPhase::Complete?c.good:c.muted,visual::Canvas::Small,false,true);
            cv.text(row.target.empty()?row.label:row.target,{26,y+26,right-26,y+46},c.muted,visual::Canvas::Small);
            auto fraction=row.fraction();
            if(fraction)cv.box({26,y+50,right-26,y+57},3.5f,c.line);
            if(fraction&&*fraction>0){
                float x=26+float(*fraction)*(right-52);
                cv.box({26,y+50,x,y+57},3.5f,row.phase==SendPhase::Complete?c.good:c.accent);
            }
            cv.text(sendDetail(row),{26,y+60,right-26,y+88},row.phase==SendPhase::Failed?c.bad:c.muted,visual::Canvas::Small);
            y+=rowHeight;
        }
        if(FAILED(cv.dc->EndDraw()))cv.dc.Reset();
    }
    static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM wp,LPARAM lp){
        if(m==WM_NCCREATE){auto cs=reinterpret_cast<CREATESTRUCTW*>(lp);SetWindowLongPtrW(w,GWLP_USERDATA,(LONG_PTR)cs->lpCreateParams);}
        auto self=reinterpret_cast<View*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if(self)try{
            switch(m){
            case updateMessage:self->dispatch->pending=false;self->update(self->dispatch->reveal.exchange(false));return 0;
            case WM_CLOSE:
                if(self->standalone&&(self->listing.active||self->listing.queued)){ShowWindow(w,SW_MINIMIZE);return 0;}
                KillTimer(w,hideTimer);ShowWindow(w,SW_HIDE);return 0;
            case WM_TIMER:if(wp==hideTimer){KillTimer(w,hideTimer);ShowWindow(w,SW_HIDE);return 0;}break;
            case WM_DPICHANGED:self->dpi=HIWORD(wp);if(IsWindowVisible(w))self->resize(false);return 0;
            case WM_THEMECHANGED:case WM_SETTINGCHANGE:self->theme();InvalidateRect(w,nullptr,FALSE);return 0;
            case WM_ERASEBKGND:return 1;
            case WM_PRINTCLIENT:{RECT r{};GetClientRect(w,&r);if(!IsRectEmpty(&r))self->draw((HDC)wp,r);return 0;}
            case WM_PAINT:{
                PAINTSTRUCT ps{};auto h=BeginPaint(w,&ps);Finally end{[&]{EndPaint(w,&ps);}};
                RECT r{};GetClientRect(w,&r);if(!IsRectEmpty(&r))self->draw(h,r);return 0;
            }
            }
        }catch(...){if(m==WM_PAINT)ValidateRect(w,nullptr);return 0;}
        return DefWindowProcW(w,m,wp,lp);
    }
};
ProgressWindow::ProgressWindow(bool standalone):view(std::make_unique<View>(book,standalone)){}
ProgressWindow::~ProgressWindow()=default;
void ProgressWindow::show(){view->update(true,true);}
bool ProgressWindow::visible()const{return IsWindowVisible(view->hwnd);}
#ifdef TN_RESIZE_TEST
void verifyProgressWindow(){
    ProgressWindow progress;
    Payload item;item.paths={L"安装包.apk",L"照片.zip"};
    auto task=progress.add(item);task->preparing();task->target(L"Pixel 9 Pro");
    task->file(1,L"安装包.apk",128*1024*1024);task->bytes(1,48*1024*1024,128*1024*1024,false);
    progress.show();require(progress.visible());
    auto w=progress.view->hwnd;
    RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW);
    wchar_t preview[32768]{};
    if(GetEnvironmentVariableW(L"TN_TEST_WORKSPACE_PREVIEW",preview,32768)){
        RECT r{};GetClientRect(w,&r);HDC screen=GetDC(w),dc=CreateCompatibleDC(screen);
        auto bitmap=CreateCompatibleBitmap(screen,r.right,r.bottom);require(dc&&bitmap);
        auto previous=SelectObject(dc,bitmap);require(PrintWindow(w,dc,PW_CLIENTONLY));
        SelectObject(dc,previous);DeleteDC(dc);ReleaseDC(w,screen);
        Payload png;png.bitmap={bitmap,[](void* p){DeleteObject(p);}};encodeImage(png);
        auto file=wstring(preview)+L"\\Windows-send-progress.png";
        Handle f(CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));require(f);writeAll(f,png.png.data(),png.png.size());
    }
    SendMessageW(w,WM_CLOSE,0,0);require(!progress.visible()&&task->snapshot().phase==SendPhase::Sending);
    progress.show();require(progress.visible()&&task->snapshot().fraction()==0.375);
    task->complete();progress.view->update(false);require(task->snapshot().terminal());
    SendMessageW(w,WM_CLOSE,0,0);
}
#endif
} // namespace tn
