// SPDX-License-Identifier: BSD-3-Clause
#include "modern-prompt.hpp"
#include "visual.hpp"
#include "focus-cues.hpp"
#include "../common/workspace.hpp"
#include <dwmapi.h>
#include <cmath>
#include <tlhelp32.h>

namespace tn {
namespace {
using namespace visual;
constexpr UINT copyStopId=100,copyStartId=101,routeEditId=102;
constexpr auto windowClass=L"TailNova.ModernPrompt";
constexpr DWORD style=WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_CLIPCHILDREN;
constexpr DWORD exStyle=WS_EX_CONTROLPARENT|WS_EX_DLGMODALFRAME;
enum class Kind{Notice,Confirm,Conflict,Route};
struct Button {UINT id;wstring label;HWND hwnd{};Rect rect{};bool primary=false;};

struct Prompt:Canvas {
    Kind kind;
    wstring title,heading,message,routeValue,error,feedback;
    bool bypass=false,dark=isDark(),danger=false;
    HWND owner{},hwnd{},edit{};
    HBRUSH editBrush{};
    HFONT editFont{};
    UINT dpi=96;
    int result=IDCANCEL,initial=IDCANCEL,defaultId=IDOK;
    bool done=false,enabledOwner=false,failed=false;
    int paintRetries=0;
    float width=520,height=220,viewTop=62,viewBottom=146,contentHeight=0,scroll=0;
    Rect body{},advice{},stopCard{},startCard{},field{},errorArea{};
    vector<Button> buttons;
    std::function<void(HWND,const wstring&)> copy=[](HWND h,const wstring& s){putClipboard(h,s);};

    Prompt(Kind type,HWND parent,wstring caption,wstring head,wstring text):
        kind(type),title(std::move(caption)),heading(std::move(head)),message(std::move(text)){
        owner=parent&&IsWindow(parent)?GetAncestor(parent,GA_ROOT):nullptr;
        if(kind==Kind::Confirm){initial=IDNO;defaultId=IDNO;
            buttons.push_back({IDNO,tr(L"取消",L"Cancel")});
            buttons.push_back({IDYES,tr(L"确认",L"Confirm"),nullptr,{},true});
        }else if(kind==Kind::Route){initial=IDCANCEL;defaultId=IDOK;
            buttons.push_back({IDCANCEL,tr(L"取消",L"Cancel")});
            buttons.push_back({IDOK,tr(L"保存",L"Save"),nullptr,{},true});
        }else{
            initial=IDOK;defaultId=IDOK;
            if(kind==Kind::Conflict){
                buttons.push_back({copyStopId,ui::copyStopCommand.get()});
                buttons.push_back({copyStartId,ui::copyStartCommand.get()});
            }
            buttons.push_back({IDOK,tr(L"确定",L"OK"),nullptr,{},true});
        }
        result=initial;
    }
    ~Prompt(){
        if(hwnd&&IsWindow(hwnd))DestroyWindow(hwnd);
        if(editFont)DeleteObject(editFont);
        if(editBrush)DeleteObject(editBrush);
        if(enabledOwner&&IsWindow(owner)){EnableWindow(owner,TRUE);SetActiveWindow(owner);}
    }
    int px(float n)const{return int(std::lround(n*dpi/96.f));}
    float dip(int n)const{return n*96.f/dpi;}
    Button* button(UINT id){for(auto& b:buttons)if(b.id==id)return &b;return nullptr;}
    ComPtr<IDWriteTextLayout> wrap(const wstring& text,float w,float size=14,bool mono=false){
        ComPtr<IDWriteTextFormat> f;
        check(write->CreateTextFormat(mono?L"Consolas":chinese?L"Microsoft YaHei UI":L"Segoe UI",nullptr,
            DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,size,
            chinese?L"zh-CN":L"en-US",&f));
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        ComPtr<IDWriteTextLayout> l;
        check(write->CreateTextLayout(text.c_str(),UINT32(text.size()),f.Get(),std::max(1.f,w),100000.f,&l));
        return l;
    }
    float measured(const wstring& s,float w,float size=14,bool mono=false){
        DWRITE_TEXT_METRICS m{};check(wrap(s,w,size,mono)->GetMetrics(&m));return std::ceil(m.height);
    }
    void wrapped(const wstring& s,Rect r,unsigned ink,float size=14,bool mono=false){
        auto l=wrap(s,r.right-r.left,size,mono);
        dc->DrawTextLayout({r.left,r.top},l.Get(),paint(ink),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    wstring adviceText()const{
        wstring s=ui::conflictAdvice.get();auto n=s.find(L'\n');return s.substr(0,n);
    }
    void appearance(){
        if(!hwnd)return;
        BOOL d=dark&&!contrastMode();
        DwmSetWindowAttribute(hwnd,20,&d,sizeof d);DWORD corner=2;
        DwmSetWindowAttribute(hwnd,33,&corner,sizeof corner);
        auto c=palette(dark);
        if(editBrush)DeleteObject(editBrush);
        editBrush=CreateSolidBrush(RGB((c.bg>>16)&255,(c.bg>>8)&255,c.bg&255));
        if(edit){
            auto font=CreateFontW(-px(14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,chinese?L"Microsoft YaHei UI":L"Segoe UI");
            if(font){SendMessageW(edit,WM_SETFONT,(WPARAM)font,TRUE);if(editFont)DeleteObject(editFont);editFont=font;}
            SendMessageW(edit,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(px(6),px(6)));
        }
        repaint();
    }
    void repaint(){if(hwnd){InvalidateRect(hwnd,nullptr,FALSE);for(auto& b:buttons)if(b.hwnd)InvalidateRect(b.hwnd,nullptr,FALSE);if(edit)InvalidateRect(edit,nullptr,FALSE);}}
    RECT workArea(POINT pt){
        MONITORINFO m{sizeof m};
        auto mon=MonitorFromPoint(pt,MONITOR_DEFAULTTONEAREST);
        require(GetMonitorInfoW(mon,&m));return m.rcWork;
    }
    void calculate(float maxWidth,float maxHeight){
        width=std::max(280.f,std::min(560.f,maxWidth-18.f));
        const float x=22,right=width-x,available=right-x;
        float y=0;
        body={x,y,right,y+std::max(20.f,measured(message,available))};y=body.bottom;
        if(kind==Kind::Conflict){
            y+=15;auto msg=adviceText();
            advice={x,y,right,y+measured(msg,available,13)};y=advice.bottom+9;
            const bool stack=available<452;
            auto row=[&](Rect& card,UINT id,const wchar_t* command){
                const float buttonW=std::min(172.f,available),cmdW=stack?available-20:available-buttonW-34;
                auto h=std::max(22.f,measured(command,cmdW,13,true))+16;
                if(stack){
                    card={x,y,right,y+h+40};button(id)->rect={right-buttonW-8,y+h,right-8,y+h+32};
                }else{
                    h=std::max(48.f,h);card={x,y,right,y+h};
                    button(id)->rect={right-buttonW-8,y+(h-32)/2,right-8,y+(h+32)/2};
                }
                y=card.bottom+8;
            };
            row(stopCard,copyStopId,ui::stopOfficialCommand);
            row(startCard,copyStartId,ui::startCoreCommand);
            y+=22; // inline success/error status, no layout jitter
        }else if(kind==Kind::Route){
            y+=14;field={x,y,right,y+42};y=field.bottom+8;
            // Reserve two lines for inline validation; longer errors scroll.
            errorArea={x,y,right,y+std::max(35.f,error.empty()?0.f:measured(error,available,13))};
            y=errorArea.bottom;
        }
        contentHeight=y;
        viewTop=62;const float footer=70;
        height=std::max(166.f,std::min(maxHeight-42.f,viewTop+contentHeight+footer+12));
        viewBottom=height-footer;
        scroll=std::clamp(scroll,0.f,std::max(0.f,contentHeight-(viewBottom-viewTop)));
        float bx=width-22;
        for(auto it=buttons.rbegin();it!=buttons.rend();++it){
            if(it->id==copyStopId||it->id==copyStartId)continue;
            float bw=std::min(124.f,(width-54)/2);
            it->rect={bx-bw,height-51,bx,height-15};bx-=bw+10;
        }
    }
    void placeContent(HWND child,Rect r,bool editField=false){
        if(!child)return;
        r.top+=viewTop-scroll;r.bottom+=viewTop-scroll;
        bool show=r.top>=viewTop-.1f&&r.bottom<=viewBottom+.1f;
        if(editField){r.left+=9;r.right-=9;r.top+=9;r.bottom-=9;}
        SetWindowPos(child,nullptr,px(r.left),px(r.top),px(r.right-r.left),px(r.bottom-r.top),
            SWP_NOZORDER|SWP_NOACTIVATE|(show?SWP_SHOWWINDOW:SWP_HIDEWINDOW));
    }
    void arrange(){
        for(auto& b:buttons){
            if(b.id==copyStopId||b.id==copyStartId)placeContent(b.hwnd,b.rect);
            else SetWindowPos(b.hwnd,nullptr,px(b.rect.left),px(b.rect.top),px(b.rect.right-b.rect.left),px(b.rect.bottom-b.rect.top),SWP_NOZORDER|SWP_NOACTIVATE);
        }
        if(edit)placeContent(edit,field,true);
        repaint();
    }
    float maxScroll()const{return std::max(0.f,contentHeight-(viewBottom-viewTop));}
    void scrollTo(float y){scroll=std::clamp(y,0.f,maxScroll());arrange();}
    void fit(RECT work,bool center,RECT* suggested=nullptr){
        calculate(dip(work.right-work.left),dip(work.bottom-work.top));
        RECT r{0,0,px(width),px(height)};
        AdjustWindowRectExForDpi(&r,style,FALSE,exStyle,dpi);
        int w=r.right-r.left,h=r.bottom-r.top;
        RECT anchor=work;
        if(owner&&IsWindow(owner))GetWindowRect(owner,&anchor);
        int x=center?(anchor.left+anchor.right-w)/2:suggested?suggested->left:anchor.left;
        int y=center?(anchor.top+anchor.bottom-h)/2:suggested?suggested->top:anchor.top;
        x=std::clamp<int>(x,work.left,std::max(work.left,work.right-w));
        y=std::clamp<int>(y,work.top,std::max(work.top,work.bottom-h));
        SetWindowPos(hwnd,nullptr,x,y,w,h,SWP_NOZORDER|SWP_NOACTIVATE);arrange();
    }
    void draw(HDC hdc,RECT r){
        auto c=palette(dark);begin(hdc,r,float(dpi));dc->SetTransform(D2D1::Matrix3x2F::Identity());
        dc->Clear(D2D1::ColorF(c.panel));
        text(heading,{22,12,width-22,47},danger?c.bad:c.ink,Canvas::Title);
        line(22,52,width-22,52,c.line);
        dc->PushAxisAlignedClip({0,viewTop,width,viewBottom},D2D1_ANTIALIAS_MODE_ALIASED);
        dc->SetTransform(D2D1::Matrix3x2F::Translation(0,viewTop-scroll));
        wrapped(message,body,c.ink);
        if(kind==Kind::Conflict){
            wrapped(adviceText(),advice,c.muted,13);
            auto row=[&](Rect card,UINT id,const wchar_t* cmd){
                box(card,9,c.bg,c.line);
                auto btn=button(id)->rect;
                const float right=btn.top>=card.top+25?card.right-10:btn.left-10;
                Rect code{card.left+10,card.top+8,right,card.bottom-8};
                if(btn.top>=card.top+25)code.bottom=btn.top-3;
                wrapped(cmd,code,c.ink,13,true);
            };
            row(stopCard,copyStopId,ui::stopOfficialCommand);
            row(startCard,copyStartId,ui::startCoreCommand);
            if(!feedback.empty())text(feedback,{22,startCard.bottom+2,width-22,startCard.bottom+26},error.empty()?c.good:c.bad,Canvas::Small);
        }else if(kind==Kind::Route){
            box(field,8,c.bg,edit&&GetFocus()==edit?c.accent:c.line,GetFocus()==edit?1.7f:1.f);
            if(!error.empty())wrapped(error,errorArea,c.bad,13);
        }
        dc->SetTransform(D2D1::Matrix3x2F::Identity());dc->PopAxisAlignedClip();
        if(maxScroll()>0){
            float view=viewBottom-viewTop,thumb=std::max(18.f,view*view/contentHeight);
            float y=viewTop+(view-thumb)*scroll/maxScroll();
            box({width-6,y,width-3,y+thumb},2,c.muted);
        }
        line(22,height-62,width-22,height-62,c.line);
        if(FAILED(dc->EndDraw())){dc.Reset();throw Error{};}
    }
    void drawButton(const DRAWITEMSTRUCT& d){
        auto b=button(d.CtlID);if(!b)return;
        auto c=palette(dark);begin(d.hDC,d.rcItem,float(dpi));
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        float w=dip(d.rcItem.right-d.rcItem.left),h=dip(d.rcItem.bottom-d.rcItem.top);
        auto fill=b->primary?c.button:c.bg,ink=b->primary?c.onButton:c.ink;
        if(d.itemState&ODS_SELECTED)fill=b->primary?c.hoverButton:c.tint;
        dc->Clear(D2D1::ColorF((b->id==copyStopId||b->id==copyStartId)?c.bg:c.panel));
        box({1,1,w-1,h-1},8,fill,b->primary?fill:c.line);
        text(b->label,{6,0,w-6,h},ink,Canvas::Medium,true);
        if(desktopFocusCue(b->hwnd,d.itemState,contrastMode()))dc->DrawRoundedRectangle(D2D1::RoundedRect({3,3,w-3,h-3},6,6),paint(b->primary?ink:c.accent),1.4f);
        if(FAILED(dc->EndDraw())){dc.Reset();throw Error{};}
    }
    void finish(int code){result=code;done=true;if(hwnd)DestroyWindow(hwnd);}
    void action(UINT id){
        if(id==copyStopId||id==copyStartId){
            if(kind!=Kind::Conflict)return;
            try{copy(hwnd,id==copyStopId?ui::stopOfficialCommand:ui::startCoreCommand);error.clear();feedback=ui::commandCopied.get();}
            catch(...){error=L"copy";feedback=tr(L"复制失败。",L"Copy failed.");}
            repaint();return;
        }
        if(id==IDOK&&kind==Kind::Route){
            int n=GetWindowTextLengthW(edit);wstring value(size_t(n)+1,0);
            GetWindowTextW(edit,value.data(),n+1);value.resize(n);
            try{routeValue=wide(bypass?normalizeBypassRoutes(utf8(value)):normalizeSubnetRoutes(utf8(value)));}
            catch(const Error& e){
                error=e.why?e.why:tr(L"请输入有效的 IP 地址或 CIDR。",L"Enter valid IP addresses or CIDRs.");
                auto pt=POINT{};GetCursorPos(&pt);RECT r{};GetWindowRect(hwnd,&r);pt={(r.left+r.right)/2,(r.top+r.bottom)/2};
                fit(workArea(pt),false,&r);SetFocus(edit);scrollTo(field.top);return;
            }
            catch(...){error=tr(L"请输入有效的 IP 地址或 CIDR。",L"Enter valid IP addresses or CIDRs.");repaint();SetFocus(edit);return;}
        }
        if(button(id))finish(int(id));
    }
    void keyboard(const MSG& m){
        auto key=m.wParam;desktopInputCue(hwnd,m.message);
        if(key==VK_ESCAPE){finish(initial);return;}
        if(key==VK_TAB){auto next=GetNextDlgTabItem(hwnd,GetFocus(),GetKeyState(VK_SHIFT)<0);if(next)SetFocus(next);return;}
        if(key==VK_RETURN){HWND focused=GetFocus();for(auto& b:buttons)if(b.hwnd==focused){action(b.id);return;}action(defaultId);return;}
        if(key==VK_NEXT||key==VK_PRIOR){scrollTo(scroll+(key==VK_NEXT?1:-1)*(viewBottom-viewTop)*.8f);return;}
    }
    static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
        if(msg==WM_NCCREATE){auto cs=reinterpret_cast<CREATESTRUCTW*>(lp);auto p=static_cast<Prompt*>(cs->lpCreateParams);
            p->hwnd=w;SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(p));}
        auto p=reinterpret_cast<Prompt*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if(!p)return DefWindowProcW(w,msg,wp,lp);
        try{
            switch(msg){
            case WM_ERASEBKGND:return 1;
            case WM_PAINT:{PAINTSTRUCT ps{};auto h=BeginPaint(w,&ps);RECT r{};GetClientRect(w,&r);bool retry=false;
                try{p->draw(h,r);p->paintRetries=0;}
                catch(...){p->dc.Reset();FillRect(h,&r,GetSysColorBrush(COLOR_WINDOW));
                    if(++p->paintRetries==1)retry=true;
                    else{p->failed=true;PostMessageW(w,WM_CLOSE,0,0);}}
                EndPaint(w,&ps);if(retry)InvalidateRect(w,nullptr,FALSE);return 0;}
            case WM_PRINTCLIENT:{RECT r{};GetClientRect(w,&r);p->draw((HDC)wp,r);return 0;}
            case WM_DRAWITEM:p->drawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lp));return TRUE;
            case WM_COMMAND:if(HIWORD(wp)==BN_CLICKED){p->action(LOWORD(wp));return 0;}
                if(LOWORD(wp)==routeEditId&&(HIWORD(wp)==EN_SETFOCUS||HIWORD(wp)==EN_KILLFOCUS))p->repaint();
                break;
            case WM_CTLCOLOREDIT:{auto c=palette(p->dark);SetTextColor((HDC)wp,RGB((c.ink>>16)&255,(c.ink>>8)&255,c.ink&255));
                SetBkColor((HDC)wp,RGB((c.bg>>16)&255,(c.bg>>8)&255,c.bg&255));return reinterpret_cast<LRESULT>(p->editBrush);}
            case WM_MOUSEWHEEL:p->scrollTo(p->scroll-float(GET_WHEEL_DELTA_WPARAM(wp))*48/WHEEL_DELTA);return 0;
            case WM_SETTINGCHANGE:case WM_SYSCOLORCHANGE:case WM_THEMECHANGED:p->dark=isDark();p->appearance();return 0;
            case WM_DPICHANGED:{p->dpi=HIWORD(wp);auto r=reinterpret_cast<RECT*>(lp);POINT pt{r->left,r->top};
                p->appearance();p->fit(p->workArea(pt),false,r);return 0;}
            case WM_CLOSE:p->finish(p->initial);return 0;
            case WM_NCDESTROY:p->done=true;p->hwnd=nullptr;RemovePropW(w,L"TailNova.InputCue");SetWindowLongPtrW(w,GWLP_USERDATA,0);break;
            }
        }catch(...){if(msg==WM_PRINTCLIENT)return 0;if(msg==WM_DRAWITEM){auto d=reinterpret_cast<DRAWITEMSTRUCT*>(lp);
                FillRect(d->hDC,&d->rcItem,GetSysColorBrush(COLOR_BTNFACE));
                if(auto b=p->button(d->CtlID)){SetBkMode(d->hDC,TRANSPARENT);SetTextColor(d->hDC,GetSysColor(COLOR_BTNTEXT));
                    DrawTextW(d->hDC,b->label.c_str(),-1,&d->rcItem,DT_CENTER|DT_VCENTER|DT_SINGLELINE);}return TRUE;}
            p->failed=true;p->finish(p->initial);return 0;}
        return DefWindowProcW(w,msg,wp,lp);
    }
    int run(const std::function<void(Prompt&)>& fixture={}){
        POINT pt{};if(owner){RECT r{};GetWindowRect(owner,&r);pt={(r.left+r.right)/2,(r.top+r.bottom)/2};}
        else GetCursorPos(&pt);
        auto work=workArea(pt);
        HINSTANCE inst=GetModuleHandleW(nullptr);
        WNDCLASSW cls{};cls.hInstance=inst;cls.lpfnWndProc=proc;cls.lpszClassName=windowClass;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        cls.hIcon=LoadIconW(inst,MAKEINTRESOURCEW(101));
        if(!RegisterClassW(&cls)&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)throw Error{};
        hwnd=CreateWindowExW(exStyle,windowClass,title.c_str(),style,pt.x,pt.y,10,10,owner,nullptr,inst,this);
        require(hwnd!=nullptr);
        dpi=GetDpiForWindow(hwnd);if(!dpi)dpi=96;
        if(kind==Kind::Route){
            edit=CreateWindowExW(0,L"EDIT",routeValue.c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,
                0,0,1,1,hwnd,(HMENU)(UINT_PTR)routeEditId,inst,nullptr);
            require(edit!=nullptr);SendMessageW(edit,EM_SETLIMITTEXT,4096,0);
        }
        for(auto& b:buttons){
            b.hwnd=CreateWindowExW(0,L"BUTTON",b.label.c_str(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,
                0,0,1,1,hwnd,(HMENU)(UINT_PTR)b.id,inst,nullptr);require(b.hwnd!=nullptr);
        }
        appearance();fit(work,true);
        if(owner&&IsWindowEnabled(owner)){EnableWindow(owner,FALSE);enabledOwner=true;}
        ShowWindow(hwnd,SW_SHOWNORMAL);SetForegroundWindow(hwnd);
        if(edit){SetFocus(edit);SendMessageW(edit,EM_SETSEL,0,-1);}
        else if(auto b=button(defaultId))SetFocus(b->hwnd);
        UpdateWindow(hwnd);
        if(fixture)fixture(*this);
        MSG m{};
        while(!done&&GetMessageW(&m,nullptr,0,0)>0){
            if(hwnd&&(m.hwnd==hwnd||IsChild(hwnd,m.hwnd))){
                desktopInputCue(hwnd,m.message);
                if(m.message==WM_KEYDOWN&&(m.wParam==VK_TAB||m.wParam==VK_ESCAPE||m.wParam==VK_RETURN||m.wParam==VK_NEXT||m.wParam==VK_PRIOR)){
                    keyboard(m);continue;
                }
            }
            TranslateMessage(&m);DispatchMessageW(&m);
        }
        if(m.message==WM_QUIT){PostQuitMessage(int(m.wParam));failed=true;}
        if(failed)throw Error{};
        return result;
    }
};

wstring programImage(DWORD pid){
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));if(!process)return {};
    wstring image(32768,0);DWORD size=DWORD(image.size());
    if(!QueryFullProcessImageNameW(process,0,image.data(),&size))return {};
    image.resize(size);return image;
}
bool installedUpdaterParent(){
    try{
        auto root=known(FOLDERID_ProgramFilesX64)+L"\\TailNova";
        if(_wcsicmp(executablePath().c_str(),(root+L"\\TailNova.exe").c_str()))return false;
        Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));if(!snapshot)return false;
        PROCESSENTRY32W e{sizeof e};
        for(BOOL ok=Process32FirstW(snapshot,&e);ok;ok=Process32NextW(snapshot,&e))
            if(e.th32ProcessID==GetCurrentProcessId())
                return !_wcsicmp(programImage(e.th32ParentProcessID).c_str(),(root+L"\\bin\\tailnova.exe").c_str());
    }catch(...){}
    return false;
}
}

int modernPrompt(HWND owner,const wchar_t* text,const wchar_t* title,UINT style) noexcept {
    bool ask=(style&MB_TYPEMASK)==MB_YESNO,error=(style&MB_ICONMASK)==MB_ICONERROR;
    try{
        Prompt p(ask?Kind::Confirm:Kind::Notice,owner,title?title:L"TailNova",
            ask?tr(L"确认操作",L"Confirm action"):error?tr(L"操作未完成",L"Operation did not complete"):tr(L"提示",L"Notice"),
            text?text:L"");
        p.danger=error;return p.run();
    }catch(...){return ask?IDNO:IDOK;}
}
void conflictPrompt(HWND owner,const wchar_t* title) noexcept {
    static std::atomic_bool open=false;
    if(open.exchange(true))return;
    Finally clear{[]{open=false;}};
    try{Prompt p(Kind::Conflict,owner,title?title:L"TailNova",tr(L"网络服务冲突",L"Network service conflict"),ui::conflictWarning.get());p.danger=true;p.run();}catch(...){}
}
std::optional<wstring> editRoutePrompt(HWND owner,const wstring& previous,bool bypass){
    Prompt p(Kind::Route,owner,L"TailNova",bypass?tr(L"绕行规则",L"Bypass rules"):tr(L"发布子网路由",L"Advertise subnet routes"),
        bypass?ui::bypassHelp.get():ui::routeHelp.get());
    p.bypass=bypass;p.routeValue=previous;
    if(p.run()==IDOK)return p.routeValue;
    return {};
}
#ifdef TN_RESIZE_TEST
void testModernPrompts(const wstring& captures){
    auto save=[&](Prompt& p,const wstring& label){
        require(p.hwnd&&IsWindowVisible(p.hwnd));
        wchar_t cls[64]{};GetClassNameW(p.hwnd,cls,64);require(wstring(cls)==windowClass);
        RECT r{};GetClientRect(p.hwnd,&r);
        require(r.right>0&&r.bottom>0&&p.dpi>=96);
        for(auto& b:p.buttons){
            require(IsWindowVisible(b.hwnd)&&IsWindowEnabled(b.hwnd));
            require(GetWindowLongPtrW(b.hwnd,GWL_STYLE)&WS_TABSTOP);
        }
        if(captures.empty())return;
        RedrawWindow(p.hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_ALLCHILDREN|RDW_FRAME);
        HDC screen=GetDC(p.hwnd),capture=CreateCompatibleDC(screen);
        auto bitmap=CreateCompatibleBitmap(screen,r.right,r.bottom);
        require(capture&&bitmap&&screen);
        auto old=SelectObject(capture,bitmap);require(PrintWindow(p.hwnd,capture,PW_CLIENTONLY));
        SelectObject(capture,old);DeleteDC(capture);ReleaseDC(p.hwnd,screen);
        Payload png;png.bitmap={bitmap,[](void* image){DeleteObject(image);}};encodeImage(png);
        auto file=Handle(CreateFileW((captures+L"\\"+label+L".png").c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));
        require(file);writeAll(file,png.png.data(),png.png.size());
    };
    const bool language=chinese;Finally restore{[&]{chinese=language;}};
    for(bool zh:{false,true})for(bool night:{false,true}){
        chinese=zh;wstring suffix=(zh?L"-zh":L"-en")+wstring(night?L"-dark":L"-light");
        Prompt conflict(Kind::Conflict,nullptr,L"TailNova",tr(L"网络服务冲突",L"Network service conflict"),ui::conflictWarning.get());
        conflict.dark=night;conflict.danger=true;vector<wstring> commands;
        conflict.copy=[&](HWND,const wstring& s){commands.push_back(s);};
        require(conflict.run([&](Prompt& p){
            save(p,L"conflict"+suffix);
            SendMessageW(p.button(copyStopId)->hwnd,BM_CLICK,0,0);
            require(commands==vector<wstring>{ui::stopOfficialCommand}&&!p.done&&p.feedback==ui::commandCopied.get());
            SendMessageW(p.button(copyStartId)->hwnd,BM_CLICK,0,0);
            require(commands==vector<wstring>{ui::stopOfficialCommand,ui::startCoreCommand}&&!p.done);
            save(p,L"conflict-copied"+suffix);
            MSG m{p.hwnd,WM_KEYDOWN,VK_ESCAPE};p.keyboard(m);
        })==IDOK);
        Prompt route(Kind::Route,nullptr,L"TailNova",tr(L"绕行规则",L"Bypass rules"),ui::bypassHelp.get());
        route.dark=night;route.bypass=true;route.routeValue=L"192.0.2.1";
        require(route.run([&](Prompt& p){
            save(p,L"route"+suffix);
            SetWindowTextW(p.edit,L"invalid.example");SendMessageW(p.button(IDOK)->hwnd,BM_CLICK,0,0);
            require(!p.error.empty()&&!p.done);save(p,L"route-invalid"+suffix);
            SetWindowTextW(p.edit,L"192.0.2.0/24");SetFocus(p.edit);
            MSG m{p.edit,WM_KEYDOWN,VK_RETURN};p.keyboard(m);
        })==IDOK&&route.routeValue==L"192.0.2.0/24");
        Prompt cancel(Kind::Route,nullptr,L"TailNova",tr(L"发布子网路由",L"Advertise subnet routes"),ui::routeHelp.get());
        cancel.dark=night;cancel.routeValue=L"192.0.2.0/24";
        require(cancel.run([&](Prompt& p){SetWindowTextW(p.edit,L"10.0.0.0/8");MSG m{p.edit,WM_KEYDOWN,VK_ESCAPE};p.keyboard(m);})==IDCANCEL);
        require(cancel.routeValue==L"192.0.2.0/24");
        Prompt confirm(Kind::Confirm,nullptr,L"TailNova",tr(L"确认操作",L"Confirm action"),
            tr(L"继续更新内置核心？",L"Continue updating the bundled core?"));confirm.dark=night;
        require(confirm.run([&](Prompt& p){
            save(p,L"confirm"+suffix);
            SetFocus(p.button(IDNO)->hwnd);MSG m{p.button(IDNO)->hwnd,WM_KEYDOWN,VK_RETURN};p.keyboard(m);
        })==IDNO);
        Prompt accept(Kind::Confirm,nullptr,L"TailNova",tr(L"确认操作",L"Confirm action"),tr(L"继续？",L"Continue?"));accept.dark=night;
        require(accept.run([&](Prompt& p){SendMessageW(p.button(IDYES)->hwnd,BM_CLICK,0,0);})==IDYES);
        Prompt notice(Kind::Notice,nullptr,L"TailNova",tr(L"操作未完成",L"Operation did not complete"),
            tr(L"请检查当前用户权限，然后重试。",L"Check the current user permissions, then try again."));notice.dark=night;notice.danger=true;
        require(notice.run([&](Prompt& p){save(p,L"notice"+suffix);SendMessageW(p.button(IDOK)->hwnd,BM_CLICK,0,0);})==IDOK);
    }
    wstring text;for(int i=0;i<300;++i)text+=L"Long diagnostic line, retained in the scrollable content.\n";
    Prompt failedNotice(Kind::Notice,nullptr,L"TailNova",L"Notice",L"Display failure fixture");
    bool threw=false;
    try{failedNotice.run([](Prompt& p){p.failed=true;p.finish(IDOK);});}
    catch(const Error&){threw=true;}
    require(threw);
    Prompt longMessage(Kind::Notice,nullptr,L"TailNova",L"Notice",text);
    require(longMessage.run([&](Prompt& p){
        require(p.maxScroll()>0);p.scrollTo(p.maxScroll());require(p.scroll>0&&IsWindowVisible(p.button(IDOK)->hwnd));
        MSG m{p.hwnd,WM_KEYDOWN,VK_ESCAPE};p.keyboard(m);
    })==IDOK);
}
#endif
int runUpdaterPrompt(bool ask,bool zh){
    // The installed updater is the only allowed caller. Its bounded message
    // travels through a pipe (never command-line arguments, a file or a shell).
    if(!installedUpdaterParent())return 2;
    HANDLE h=GetStdHandle(STD_INPUT_HANDLE);
    if(!h||h==INVALID_HANDLE_VALUE||GetFileType(h)!=FILE_TYPE_PIPE)return 2;
    string text;char buf[1024];DWORD n=0;
    do{
        if(!ReadFile(h,buf,sizeof buf,&n,nullptr)){if(GetLastError()==ERROR_BROKEN_PIPE)break;return 2;}
        if(text.size()+n>16384)return 2;
        text.append(buf,n);
    }while(n);
    if(text.empty()||text.find('\0')!=string::npos||!validUtf8(text))return 2;
    chinese=zh;
    try{
        Prompt p(ask?Kind::Confirm:Kind::Notice,nullptr,L"TailNova",ask?tr(L"确认操作",L"Confirm action"):tr(L"提示",L"Notice"),wide(text));
        const int result=p.run();
        return ask?(result==IDYES?0:1):0;
    }catch(...){return 2;} // never conflate display failure with a user response
}
}
