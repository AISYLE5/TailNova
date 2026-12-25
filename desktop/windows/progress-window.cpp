// SPDX-License-Identifier: BSD-3-Clause
#include "progress-window.hpp"
#include "visual.hpp"
#include <dwmapi.h>

namespace tn {
namespace {
constexpr UINT updateMessage=WM_APP+30;
constexpr UINT_PTR hideTimer=1,speedTimer=2,updateTimer=3;
constexpr ULONGLONG updateInterval=100;
constexpr int widthDip=420,rowHeight=88,headHeight=48;
constexpr int dismissId=100,cancelId=101;
}
struct ProgressWindow::View {
    ProgressBook& book;
    HWND hwnd{},dismiss{};
    std::map<uint64_t,HWND> buttons;
    struct Dispatch{
        std::atomic_bool pending=false,reveal=false,urgent=false,dirty=false,deferred=false,visible=false;
        std::atomic<HWND> hwnd=nullptr;
    };
    std::shared_ptr<Dispatch> dispatch=std::make_shared<Dispatch>();
    std::unique_ptr<visual::Canvas> canvas;
    UINT dpi=96;
    bool manual=false,standalone=false;
    DWORD extended=0,style=0;
    ProgressListing listing;
    ULONGLONG lastRender=0;
    bool hideArmed=false,speedArmed=false;
    explicit View(ProgressBook& b,bool direct):book(b),standalone(direct){
        extended=WS_EX_TOPMOST|(standalone?WS_EX_APPWINDOW:WS_EX_TOOLWINDOW);
        style=WS_POPUP|WS_BORDER|WS_CLIPCHILDREN|(standalone?WS_SYSMENU|WS_MINIMIZEBOX:0);
        WNDCLASSW cls{};cls.lpfnWndProc=proc;cls.hInstance=GetModuleHandleW(nullptr);
        cls.lpszClassName=L"TailNova.SendProgress";cls.hIcon=LoadIconW(cls.hInstance,MAKEINTRESOURCEW(101));
        cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        require(RegisterClassW(&cls)||GetLastError()==ERROR_CLASS_ALREADY_EXISTS);
        hwnd=CreateWindowExW(extended,cls.lpszClassName,tr(L"发送进度",L"Send progress"),
            style,0,0,1,1,nullptr,nullptr,cls.hInstance,this);
        require(hwnd);
        dismiss=button(tr(L"隐藏",L"Hide"),dismissId);
        dispatch->hwnd=hwnd;std::weak_ptr<Dispatch> weak=dispatch;
        book.onChange([weak](bool show,bool urgent){
            if(auto d=weak.lock()){
                d->dirty=true;
                if(show)d->reveal=true;
                if(urgent)d->urgent=true;
                if((urgent||(d->visible&&!d->deferred))&&!d->pending.exchange(true)){
                    auto w=d->hwnd.load();if(!w||!PostMessageW(w,updateMessage,0,0))d->pending=false;
                }
            }
        });
    }
    ~View(){book.onChange({});dispatch->hwnd=nullptr;if(hwnd)DestroyWindow(hwnd);}
    HWND button(const wchar_t* label,int id){
        auto w=CreateWindowExW(0,L"BUTTON",label,WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,
            0,0,0,0,hwnd,reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandleW(nullptr),nullptr);
        require(w);return w;
    }
    void theme(){
        BOOL dark=visual::isDark();
        DwmSetWindowAttribute(hwnd,20,&dark,sizeof dark);
        DWORD corner=2;DwmSetWindowAttribute(hwnd,33,&corner,sizeof corner);
    }
    int px(int dip) const{return MulDiv(dip,dpi,96);}
    void resize(bool opening){
        dpi=GetDpiForWindow(hwnd);
        POINT at{};GetCursorPos(&at);
        if(!opening){RECT r{};GetWindowRect(hwnd,&r);at={r.left,r.top};}
        auto monitor=MonitorFromPoint(at,MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{sizeof info};require(GetMonitorInfoW(monitor,&info));
        int room=MulDiv(info.rcWork.bottom-info.rcWork.top,96,dpi)-headHeight-42;
        size_t limit=size_t(std::clamp(room/rowHeight,1,4));
        listing=book.listing(limit,manual);
        auto hDip=headHeight+std::max(1,int(listing.rows.size()))*rowHeight+6;
        int width=std::max(1,std::min(widthDip,MulDiv(info.rcWork.right-info.rcWork.left,96,dpi)-24));
        RECT r{0,0,px(width),px(hDip)};
        AdjustWindowRectExForDpi(&r,style,FALSE,extended,dpi);
        int w=r.right-r.left,h=r.bottom-r.top,margin=px(14);
        int x=std::max(int(info.rcWork.left),int(info.rcWork.right)-w-margin);
        int y=std::max(int(info.rcWork.top),int(info.rcWork.bottom)-h-margin);
        RECT old{};GetWindowRect(hwnd,&old);
        if(opening||old.left!=x||old.top!=y||old.right-old.left!=w||old.bottom-old.top!=h)
            SetWindowPos(hwnd,HWND_TOPMOST,x,y,w,h,SWP_NOACTIVATE|(opening?SWP_SHOWWINDOW:SWP_NOZORDER));
    }
    void placeButtons(){
        RECT area{};GetClientRect(hwnd,&area);
        auto place=[&](HWND w,int right,int y,int width,int height){
            RECT old{};GetWindowRect(w,&old);MapWindowPoints(nullptr,hwnd,reinterpret_cast<POINT*>(&old),2);
            int x=area.right-px(right+width),top=px(y),cx=px(width),cy=px(height);
            if(!(GetWindowLongPtrW(w,GWL_STYLE)&WS_VISIBLE)||old.left!=x||old.top!=top||old.right-old.left!=cx||old.bottom-old.top!=cy)
                SetWindowPos(w,nullptr,x,top,cx,cy,SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW);
        };
        place(dismiss,12,8,51,27);
        for(auto it=buttons.begin();it!=buttons.end();){
            auto found=std::find_if(listing.rows.begin(),listing.rows.end(),[&](const SendInfo& row){return row.id==it->first&&row.cancellable();});
            if(found==listing.rows.end()){DestroyWindow(it->second);it=buttons.erase(it);}else ++it;
        }
        for(size_t i=0;i<listing.rows.size();++i){
            auto& row=listing.rows[i];if(!row.cancellable())continue;
            auto found=buttons.find(row.id);
            if(found==buttons.end())found=buttons.emplace(row.id,button(tr(L"取消",L"Cancel"),cancelId)).first;
            place(found->second,22,headHeight+int(i)*rowHeight+4,58,26);
        }
    }
    void hide(){
        KillTimer(hwnd,hideTimer);KillTimer(hwnd,speedTimer);KillTimer(hwnd,updateTimer);
        hideArmed=speedArmed=false;dispatch->deferred=false;dispatch->visible=false;
        if(standalone&&(listing.active||listing.queued)){ShowWindow(hwnd,SW_MINIMIZE);return;}
        ShowWindow(hwnd,SW_HIDE);
    }
    bool sameAppearance(const ProgressListing& a,const ProgressListing& b)const{
        if(a.active!=b.active||a.queued!=b.queued||a.hidden!=b.hidden||a.rows.size()!=b.rows.size())return false;
        RECT r{};GetClientRect(hwnd,&r);
        for(size_t i=0;i<a.rows.size();++i){
            const auto& x=a.rows[i];const auto& y=b.rows[i];
            auto fill=[&](const SendInfo& t){return int(t.fraction().value_or(0)*std::max<LONG>(1,r.right-px(44)));};
            if(x.id!=y.id||x.phase!=y.phase||x.target!=y.target||
                (x.file.empty()?x.label:x.file)!=(y.file.empty()?y.label:y.file)||
                x.cancellable()!=y.cancellable()||sendDetail(x)!=sendDetail(y)||sendSpeed(x)!=sendSpeed(y)||fill(x)!=fill(y))
                return false;
        }
        return true;
    }
    void drain(bool message){
        if(message)dispatch->pending=false;
        if(!dispatch->dirty.load()&&!dispatch->urgent.load()&&!dispatch->reveal.load())return;
        const auto now=GetTickCount64();
        if(!dispatch->urgent.load()&&!dispatch->reveal.load()&&now-lastRender<updateInterval){
            if(!dispatch->deferred.exchange(true)&&!SetTimer(hwnd,updateTimer,UINT(updateInterval-(now-lastRender)),nullptr))
                dispatch->deferred=false;
            if(dispatch->deferred)return;
        }
        KillTimer(hwnd,updateTimer);dispatch->deferred=false;
        dispatch->dirty=false;dispatch->urgent=false;
        update(dispatch->reveal.exchange(false));
    }
    void update(bool reveal,bool requested=false){
        lastRender=GetTickCount64();
        auto previous=listing;
        if(requested)manual=true;
        if(reveal&&!requested)manual=false;
        bool shown=IsWindowVisible(hwnd),opening=false;
        if((reveal||requested)&&!locked){
            if(!shown){theme();resize(true);shown=true;opening=true;}
            else if(requested&&IsIconic(hwnd)){ShowWindow(hwnd,SW_RESTORE);opening=true;}
        }
        if(!shown){dispatch->visible=false;listing=book.listing(4,manual);return;}
        dispatch->visible=!IsIconic(hwnd);
        if(!IsIconic(hwnd)){
            resize(false);
            if(opening||!sameAppearance(previous,listing)){placeButtons();InvalidateRect(hwnd,nullptr,FALSE);}
        }else listing=book.listing(4,manual);
        if(requested&&!locked)SetForegroundWindow(hwnd);
        bool autoHide=!manual&&!listing.active&&!listing.queued&&!listing.failed&&!listing.rows.empty();
        if(autoHide&&!hideArmed){hideArmed=SetTimer(hwnd,hideTimer,2600,nullptr)!=0;}
        else if(!autoHide&&hideArmed){KillTimer(hwnd,hideTimer);hideArmed=false;}
        bool speed=dispatch->visible&&std::any_of(listing.rows.begin(),listing.rows.end(),[](const SendInfo& row){return row.speed.has_value();});
        if(speed&&!speedArmed)speedArmed=SetTimer(hwnd,speedTimer,1000,nullptr)!=0;
        else if(!speed&&speedArmed){KillTimer(hwnd,speedTimer);speedArmed=false;}
    }
    void drawButton(DRAWITEMSTRUCT& item){
        if(!canvas)canvas=std::make_unique<visual::Canvas>();
        auto& cv=*canvas;auto c=visual::palette(visual::isDark());
        cv.begin(item.hDC,item.rcItem,float(dpi));cv.dc->SetTransform(D2D1::Matrix3x2F::Identity());
        auto bg=item.CtlID==dismissId?c.bg:c.panel;cv.dc->Clear(D2D1::ColorF(bg));
        float w=float(item.rcItem.right-item.rcItem.left)*96.f/dpi,h=float(item.rcItem.bottom-item.rcItem.top)*96.f/dpi;
        cv.box({1,1,w-1,h-1},8,item.itemState&ODS_SELECTED?c.line:c.tint,
            item.itemState&ODS_FOCUS?c.ink:0);
        wchar_t caption[32]{};GetWindowTextW(item.hwndItem,caption,32);
        cv.text(caption,{2,1,w-2,h-1},c.ink,visual::Canvas::Small,true);
        if(FAILED(cv.dc->EndDraw()))cv.dc.Reset();
    }
    void draw(HDC dc,RECT r){
        if(!canvas)canvas=std::make_unique<visual::Canvas>();
        auto& cv=*canvas;auto c=visual::palette(visual::isDark());cv.begin(dc,r,float(dpi));
        cv.dc->SetTransform(D2D1::Matrix3x2F::Identity());cv.dc->Clear(D2D1::ColorF(c.bg));
        float right=float(r.right-r.left)*96.f/dpi;
        cv.text(tr(L"发送进度",L"Send progress"),{14,4,136,42},c.ink,visual::Canvas::Heading);
        wstring summary;
        if(listing.active||listing.queued){
            summary=std::to_wstring(listing.active)+tr(L" 发送中",L" sending")+
                L" · "+std::to_wstring(listing.queued)+tr(L" 等待",L" queued");
            if(listing.hidden)summary+=L" · +"+std::to_wstring(listing.hidden);
        }else summary=listing.rows.empty()?tr(L"暂无任务",L"No sends"):tr(L"最近发送",L"Recent sends");
        cv.text(summary,{132,4,right-70,40},c.muted,visual::Canvas::Small,false,true);
        float y=headHeight;
        if(listing.rows.empty()){
            cv.box({12,y,right-12,y+rowHeight-6},12,c.panel,c.line);
            cv.text(tr(L"暂无发送任务",L"No transfers yet"),{24,y+8,right-24,y+38},c.ink,visual::Canvas::Medium);
            cv.text(tr(L"发送文件或剪贴板后将在这里显示进度。",L"File and clipboard transfers appear here."),{24,y+38,right-24,y+67},c.muted,visual::Canvas::Small);
        }
        for(auto& row:listing.rows){
            cv.box({12,y,right-12,y+rowHeight-6},12,c.panel,c.line);
            auto name=row.file.empty()?row.label:row.file;
            float edge=row.cancellable()?right-86:right-22;
            cv.text(name,{22,y+3,edge,y+25},c.ink,visual::Canvas::Medium);
            auto state=sendPhaseLabel(row);
            if(!row.target.empty())state=row.target+L" · "+state;
            auto color=row.phase==SendPhase::Failed?c.bad:row.phase==SendPhase::Complete?c.good:c.muted;
            cv.text(state,{22,y+25,right-22,y+43},color,visual::Canvas::Small);
            auto fraction=row.fraction();
            cv.box({22,y+46,right-22,y+54},3,c.line);
            if(fraction&&*fraction>0){
                float x=22+float(*fraction)*(right-44);
                cv.box({22,y+46,x,y+54},3,row.phase==SendPhase::Complete?c.good:c.accent);
            }
            auto speed=sendSpeed(row);
            cv.text(sendDetail(row),{22,y+52,speed.empty()?right-22:right-124,y+74},color,visual::Canvas::Small);
            if(!speed.empty())cv.text(speed,{right-120,y+52,right-22,y+74},c.ink,visual::Canvas::Small,false,true);
            y+=rowHeight;
        }
        if(FAILED(cv.dc->EndDraw()))cv.dc.Reset();
    }
    static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM wp,LPARAM lp){
        if(m==WM_NCCREATE){auto cs=reinterpret_cast<CREATESTRUCTW*>(lp);SetWindowLongPtrW(w,GWLP_USERDATA,(LONG_PTR)cs->lpCreateParams);}
        auto self=reinterpret_cast<View*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if(self)try{
            switch(m){
            case updateMessage:self->drain(true);return 0;
            case WM_COMMAND:
                if(HIWORD(wp)==BN_CLICKED){
                    if(reinterpret_cast<HWND>(lp)==self->dismiss){self->hide();return 0;}
                    for(auto [id,button]:self->buttons)if(button==reinterpret_cast<HWND>(lp)){
                        self->book.cancel(id);return 0;
                    }
                }
                break;
            case WM_DRAWITEM:if(wp==dismissId||wp==cancelId){self->drawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;}break;
            case WM_CLOSE:self->hide();return 0;
            case WM_TIMER:
                if(wp==hideTimer){self->hide();return 0;}
                if(wp==updateTimer){KillTimer(w,updateTimer);self->dispatch->deferred=false;self->drain(false);return 0;}
                if(wp==speedTimer){self->update(false);return 0;}break;
            case WM_SIZE:
                if(wp==SIZE_MINIMIZED)self->dispatch->visible=false;
                if(wp==SIZE_RESTORED&&self->hwnd&&IsWindowVisible(w)){
                    if(!self->dispatch->visible.exchange(true))self->update(false);
                    else {self->placeButtons();InvalidateRect(w,nullptr,FALSE);}
                }
                break;
            case WM_DPICHANGED:self->dpi=HIWORD(wp);if(IsWindowVisible(w)&&!IsIconic(w)){self->resize(false);self->placeButtons();}return 0;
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
    task->file(1,L"安装包.apk",128*1024*1024);
    auto now=SendProgress::Clock::now();
    task->bytes(1,40*1024*1024,128*1024*1024,false,now-std::chrono::seconds(1));
    task->bytes(1,48*1024*1024,128*1024*1024,false,now);
    progress.show();require(progress.visible());
    auto w=progress.view->hwnd;
    require((GetWindowLongPtrW(w,GWL_STYLE)&WS_POPUP)&&(GetWindowLongPtrW(w,GWL_EXSTYLE)&WS_EX_TOPMOST));
    require(task->snapshot().speed==8*1024*1024);
    RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_ALLCHILDREN);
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
    auto cancel=progress.view->buttons.at(task->snapshot().id);
    SendMessageW(cancel,BM_CLICK,0,0);require(task->snapshot().phase==SendPhase::Cancelling);
    task->fail({});progress.view->update(false);
    require(task->snapshot().phase==SendPhase::Cancelled&&progress.view->buttons.empty());
    SendMessageW(w,WM_CLOSE,0,0);
}
#endif
} // namespace tn
