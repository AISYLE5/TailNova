// SPDX-License-Identifier: BSD-3-Clause
#include "progress-window.hpp"
#include "visual.hpp"
#include <dwmapi.h>
#include <commctrl.h>

namespace tn {
namespace {
constexpr UINT updateMessage=WM_APP+30;
constexpr UINT_PTR hideTimer=1,speedTimer=2,updateTimer=3;
constexpr ULONGLONG updateInterval=100;
constexpr int widthDip=360,headHeight=30,rowHeight=78,inset=14;
constexpr int dismissId=100,cancelId=101,previousPageId=102,nextPageId=103;
}
struct ProgressWindow::View {
    ProgressBook& book;
    HWND hwnd{},dismiss{},previousPage{},nextPage{};
    size_t offset=0,pageSize=4;
    std::map<uint64_t,HWND> buttons;
    struct Dispatch{
        std::atomic_bool pending=false,reveal=false,urgent=false,dirty=false,deferred=false,visible=false;
        std::atomic<HWND> hwnd=nullptr;
    };
    std::shared_ptr<Dispatch> dispatch=std::make_shared<Dispatch>();
    std::unique_ptr<visual::Canvas> canvas;
    visual::Color colors=visual::day;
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
        previousPage=button(tr(L"上一页",L"Previous page"),previousPageId);
        nextPage=button(tr(L"下一页",L"Next page"),nextPageId);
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
        require(w);
        SetWindowSubclass(w,buttonKeys,1,0);
        return w;
    }
    static LRESULT CALLBACK buttonKeys(HWND w,UINT msg,WPARAM key,LPARAM lp,UINT_PTR,DWORD_PTR){
        if(msg==WM_KEYDOWN&&(key==VK_ESCAPE||key==VK_TAB))
            return SendMessageW(GetParent(w),msg,key,lp);
        return DefSubclassProc(w,msg,key,lp);
    }
    void theme(){
        BOOL dark=visual::isDark();
        colors=visual::palette(dark);
        DwmSetWindowAttribute(hwnd,20,&dark,sizeof dark);
        DWORD corner=2;DwmSetWindowAttribute(hwnd,33,&corner,sizeof corner);
    }
    int px(int dip) const{return MulDiv(dip,dpi,96);}
    int stride()const{return listing.single()?rowHeight-18:rowHeight;}
    void resize(bool opening){
        dpi=GetDpiForWindow(hwnd);
        RECT old{};GetWindowRect(hwnd,&old);
        POINT at{old.left,old.top};
        if(opening)GetCursorPos(&at);
        auto monitor=MonitorFromPoint(at,MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{sizeof info};require(GetMonitorInfoW(monitor,&info));
        int room=MulDiv(info.rcWork.bottom-info.rcWork.top,96,dpi)-headHeight-42;
        size_t limit=size_t(std::clamp(room/rowHeight,1,4));
        pageSize=limit;listing=book.listing(limit,manual,offset);offset=listing.offset;
        auto hDip=headHeight+(listing.rows.empty()?44:int(listing.rows.size())*stride())+6;
        int width=std::max(1,std::min(widthDip,MulDiv(info.rcWork.right-info.rcWork.left,96,dpi)-24));
        RECT r{0,0,px(width),px(hDip)};
        AdjustWindowRectExForDpi(&r,style,FALSE,extended,dpi);
        int w=r.right-r.left,h=r.bottom-r.top,margin=px(14);
        int x=std::max(int(info.rcWork.left),int(info.rcWork.right)-w-margin);
        int y=std::max(int(info.rcWork.top),int(info.rcWork.bottom)-h-margin);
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
        place(dismiss,7,4,32,26);
        if(listing.total>pageSize){place(previousPage,73,4,32,26);place(nextPage,40,4,32,26);}
        else {ShowWindow(previousPage,SW_HIDE);ShowWindow(nextPage,SW_HIDE);}
        EnableWindow(previousPage,offset>0);EnableWindow(nextPage,offset+pageSize<listing.total);
        for(auto it=buttons.begin();it!=buttons.end();){
            auto found=std::find_if(listing.rows.begin(),listing.rows.end(),[&](const SendInfo& row){return row.id==it->first&&row.cancellable();});
            if(found==listing.rows.end()){DestroyWindow(it->second);it=buttons.erase(it);}else ++it;
        }
        for(size_t i=0;i<listing.rows.size();++i){
            auto& row=listing.rows[i];if(!row.cancellable())continue;
            auto found=buttons.find(row.id);
            if(found==buttons.end())found=buttons.emplace(row.id,button(tr(L"取消",L"Cancel"),cancelId)).first;
            place(found->second,7,headHeight+int(i)*stride()-2,54,24);
        }
    }
    void hide(){
        manual=false;offset=0;
        KillTimer(hwnd,hideTimer);KillTimer(hwnd,speedTimer);KillTimer(hwnd,updateTimer);
        hideArmed=speedArmed=false;dispatch->deferred=false;dispatch->visible=false;
        if(standalone&&(listing.active||listing.queued)){ShowWindow(hwnd,SW_MINIMIZE);return;}
        ShowWindow(hwnd,SW_HIDE);
    }
    bool sameAppearance(const ProgressListing& a,const ProgressListing& b)const{
        if(a.active!=b.active||a.queued!=b.queued||a.hidden!=b.hidden||a.offset!=b.offset||a.total!=b.total||a.rows.size()!=b.rows.size())return false;
        RECT r{};GetClientRect(hwnd,&r);
        for(size_t i=0;i<a.rows.size();++i){
            const auto& x=a.rows[i];const auto& y=b.rows[i];
            auto fill=[&](const SendInfo& t){return int(t.fraction().value_or(0)*std::max<LONG>(1,r.right-px(2*inset)));};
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
        if(requested){manual=true;offset=0;}
        if(reveal&&!requested&&!manual)offset=0;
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
        if(autoHide&&!hideArmed){hideArmed=SetTimer(hwnd,hideTimer,ProgressListing::autoHideMs,nullptr)!=0;}
        else if(!autoHide&&hideArmed){KillTimer(hwnd,hideTimer);hideArmed=false;}
        bool speed=dispatch->visible&&std::any_of(listing.rows.begin(),listing.rows.end(),[](const SendInfo& row){return row.speed.has_value();});
        if(speed&&!speedArmed)speedArmed=SetTimer(hwnd,speedTimer,1000,nullptr)!=0;
        else if(!speed&&speedArmed){KillTimer(hwnd,speedTimer);speedArmed=false;}
    }
    void drawButton(DRAWITEMSTRUCT& item){
        if(!canvas)canvas=std::make_unique<visual::Canvas>();
        auto& cv=*canvas;const auto& c=colors;
        cv.begin(item.hDC,item.rcItem,float(dpi));cv.dc->SetTransform(D2D1::Matrix3x2F::Identity());
        cv.dc->Clear(D2D1::ColorF(c.panel));
        float w=float(item.rcItem.right-item.rcItem.left)*96.f/dpi,h=float(item.rcItem.bottom-item.rcItem.top)*96.f/dpi;
        if(item.itemState&(ODS_SELECTED|ODS_FOCUS))
            cv.box({1,1,w-1,h-1},5,c.tint,item.itemState&ODS_FOCUS?c.accent:0);
        if(item.CtlID==dismissId)cv.line(w/2-5,h/2,w/2+5,h/2,c.muted,1.5f);
        else if(item.CtlID==previousPageId||item.CtlID==nextPageId){float d=item.CtlID==previousPageId?-1.f:1.f;cv.line(w/2-d*3,h/2-5,w/2+d*3,h/2,c.muted,1.5f);cv.line(w/2+d*3,h/2,w/2-d*3,h/2+5,c.muted,1.5f);}
        else{
            wchar_t caption[32]{};GetWindowTextW(item.hwndItem,caption,32);
            cv.text(caption,{1,0,w-1,h},c.muted,visual::Canvas::Small,true);
        }
        if(FAILED(cv.dc->EndDraw()))cv.dc.Reset();
    }
    void draw(HDC dc,RECT r){
        if(!canvas)canvas=std::make_unique<visual::Canvas>();
        auto& cv=*canvas;const auto& c=colors;cv.begin(dc,r,float(dpi));
        cv.dc->SetTransform(D2D1::Matrix3x2F::Identity());cv.dc->Clear(D2D1::ColorF(c.panel));
        float right=float(r.right-r.left)*96.f/dpi-inset;
        auto tone=[&](const SendInfo& row){
            return row.phase==SendPhase::Failed?c.bad:row.phase==SendPhase::Complete?c.good:c.muted;
        };
        cv.text(listing.caption(),{inset,5,right-(listing.total>pageSize?92:26),29},listing.single()?tone(listing.rows.front()):c.muted,visual::Canvas::Small);
        float y=headHeight;
        if(listing.rows.empty())
            cv.text(tr(L"暂无发送任务",L"No transfers yet"),{inset,y,right,y+34},c.ink,visual::Canvas::Body);
        for(const auto& row:listing.rows){
            cv.text(row.file.empty()?row.label:row.file,{inset,y,right-(row.cancellable()?52:0),y+20},c.ink,visual::Canvas::Medium);
            if(!listing.single()){
                cv.text(sendStatus(row),{inset,y+20,right,y+38},tone(row),visual::Canvas::Small);
                y+=18;
            }
            cv.box({inset,y+26,right,y+29},1.5f,c.line);
            if(auto fraction=row.fraction();fraction&&*fraction>0){
                float x=inset+float(*fraction)*(right-inset);
                cv.box({inset,y+26,x,y+29},1.5f,row.terminal()?tone(row):c.accent);
            }
            auto speed=sendSpeed(row);
            cv.text(sendDetail(row),{inset,y+33,right-(speed.empty()?0:86),y+54},
                row.phase==SendPhase::Failed?c.bad:c.muted,visual::Canvas::Small);
            if(!speed.empty())cv.text(speed,{right-82,y+33,right,y+54},c.muted,visual::Canvas::Small,false,true);
            y+=rowHeight-18;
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
                    if(reinterpret_cast<HWND>(lp)==self->previousPage||reinterpret_cast<HWND>(lp)==self->nextPage){
                        self->manual=true;
                        if(reinterpret_cast<HWND>(lp)==self->previousPage)self->offset=self->offset>=self->pageSize?self->offset-self->pageSize:0;
                        else self->offset+=self->pageSize;
                        self->update(false);return 0;
                    }
                    for(auto [id,button]:self->buttons)if(button==reinterpret_cast<HWND>(lp)){
                        self->book.cancel(id);return 0;
                    }
                }
                break;
            case WM_DRAWITEM:if(wp==dismissId||wp==cancelId||wp==previousPageId||wp==nextPageId){self->drawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;}break;
            case WM_KEYDOWN:
                if(wp==VK_ESCAPE){self->hide();return 0;}
                if(wp==VK_TAB){
                    auto next=GetNextDlgTabItem(w,GetFocus()==w?nullptr:GetFocus(),GetKeyState(VK_SHIFT)<0);
                    if(next)SetFocus(next);
                    return 0;
                }
                break;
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
            case WM_SYSCOLORCHANGE:case WM_THEMECHANGED:case WM_SETTINGCHANGE:
                self->theme();RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);return 0;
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
void ProgressWindow::toggle(){
    view->dispatch->reveal=false;
    if(visible()&&!IsIconic(view->hwnd))view->hide();
    else view->update(true,true);
}
bool ProgressWindow::visible()const{return IsWindowVisible(view->hwnd);}
#ifdef TN_RESIZE_TEST
#include "../../tests/desktop/windows/progress-ui.inc"
#endif
} // namespace tn
