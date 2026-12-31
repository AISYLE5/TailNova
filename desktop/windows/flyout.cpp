// SPDX-License-Identifier: BSD-3-Clause
#include "flyout.hpp"
#include <oleacc.h>
#include <cwctype>
#include <dwmapi.h>

namespace tn::flyout {
using namespace visual;

Rows devices(const ui::Devices& model,std::optional<bool> isText) {
    Rows rows{{0,Kind::Heading,tr(L"发送到设备",L"Send to device"),
               std::to_wstring(model.count())+tr(L" 台在线",L" online")}};
    for(size_t i=0;i<model.devices.size();++i){
        auto& d=model.devices[i];if(isText&&!d.canSend(*isText))continue;
        rows.push_back({UINT(i+1),d.mobile?Kind::Mobile:Kind::Desktop,d.name.empty()?d.label:d.name,d.address});
    }
    return rows;
}
Rows tray(DWORD shortcut) {
    return {{ui::Open,Kind::Open,ui::tray[0].label.get(),L""},
            {ui::Send,Kind::Send,ui::send.get(),shortcut?keyLabel(shortcut):L""},
            {ui::Files,Kind::Files,ui::sendFilesLabel.get(),L""},
            {ui::ReceiveFolder,Kind::Folder,ui::openFolderLabel.get(),L""},
            {ui::Progress,Kind::Progress,ui::progressLabel.get(),L""},
            {0,Kind::Divider,L"",L""},
            {ui::Quit,Kind::Quit,tr(L"退出",L"Quit TailNova"),L""}};
}
static bool trayAction(Kind k){
    return k==Kind::Open||k==Kind::Send||k==Kind::Files||k==Kind::Folder||k==Kind::Progress||k==Kind::Quit;
}
int width(const Rows& rows){
    for(const auto& row:rows)if(row.kind==Kind::Send)
        return std::max(chinese?144:164,40+int(row.detail.size())*7);
    for(const auto& row:rows)if(row.kind==Kind::Desktop||row.kind==Kind::Mobile||row.kind==Kind::Heading)return 312;
    return 234;
}
int height(const Row& row){
    if(trayAction(row.kind))return row.detail.empty()?28:44;
    switch(row.kind){
    case Kind::Heading:return 44;
    case Kind::Divider:return 7;
    case Kind::Desktop:case Kind::Mobile:return 58;
    default:return 40;
    }
}
namespace {
void glyph(Canvas& cv,Kind k,float x,float y,unsigned ink){
    auto line=[&](float a,float b,float c,float d){cv.line(x+a,y+b,x+c,y+d,ink,1.45f);};
    auto box=[&](float a,float b,float c,float d,float r){
        cv.dc->DrawRoundedRectangle(D2D1::RoundedRect({x+a,y+b,x+c,y+d},r,r),cv.paint(ink),1.45f);
    };
    switch(k){
    case Kind::Desktop:case Kind::Mobile:cv.icon(ui::deviceIcon(k==Kind::Mobile),x,y,ink);break;
    case Kind::Open:cv.icon(ui::Icon::Home,x,y,ink);break;
    case Kind::Send:cv.icon(ui::Icon::Clipboard,x,y,ink);break;
    case Kind::Progress:cv.icon(ui::Icon::Progress,x,y,ink);break;
    case Kind::Files:cv.icon(ui::Icon::File,x,y,ink);break;
    case Kind::Folder:cv.icon(ui::Icon::Folder,x,y,ink);break;
    case Kind::Quit:line(8,2,2,2);line(2,2,2,16);line(2,16,8,16);line(7,9,17,9);
        line(13,5,17,9);line(13,13,17,9);break;
    case Kind::Edit:line(3,13,13,3);line(13,3,16,6);line(16,6,6,16);line(6,16,2,17);line(2,17,3,13);break;
    case Kind::Stop:box(2,2,16,16,6);line(5,9,13,9);break;
    case Kind::Reset:cv.dc->DrawEllipse(D2D1::Ellipse({x+9,y+9},6,6),cv.paint(ink),1.45f);line(3,2,3,7);line(3,7,8,7);break;
    case Kind::Copy:cv.icon(ui::Icon::Copy,x,y,ink);break;
    case Kind::SelectAll:box(1,1,17,17,4);line(4,9,8,13);line(8,13,14,6);break;
    case Kind::Checked:line(2,9,7,14);line(7,14,16,4);break;
    default:break;
    }
}
}
void draw(Canvas& cv,HDC target,RECT r,UINT dpi,const Row& row,bool dark,bool selected){
    auto c=palette(dark);
    bool highlight=selected&&contrastMode();
    if(highlight){
        c.tint=systemRole(COLOR_HIGHLIGHT);
        c.ink=c.muted=c.accent=systemRole(COLOR_HIGHLIGHTTEXT);
    }
    float w=(r.right-r.left)*96.f/dpi,h=(r.bottom-r.top)*96.f/dpi;
    cv.begin(target,r,float(dpi));
    cv.dc->SetTransform(D2D1::Matrix3x2F::Identity());
    cv.dc->Clear(D2D1::ColorF(c.panel));
    if(row.kind==Kind::Heading){
        cv.text(row.label,{16,1,w-(row.detail.empty()?16.f:82.f),h-2},c.ink,Canvas::Heading);
        if(!row.detail.empty())cv.text(row.detail,{w-87,1,w-16,h-2},c.muted,Canvas::Small,false,true);
        cv.line(12,h-1,w-12,h-1,c.tint);
    }else if(row.kind==Kind::Divider){
        cv.line(8,h/2,w-8,h/2,c.line);
    }else if(trayAction(row.kind)){
        if(selected)cv.box({3,1,w-3,h-1},6,c.tint);
        const bool hint=!row.detail.empty();
        const float center=hint?h/2-8:h/2;
        cv.dc->SetTransform(D2D1::Matrix3x2F::Scale(14.f/18,14.f/18)*
                            D2D1::Matrix3x2F::Translation(9,center-7));
        glyph(cv,row.kind,0,0,c.accent);
        cv.dc->SetTransform(D2D1::Matrix3x2F::Identity());
        cv.text(row.label,{30,center-11,w-8,center+11},c.ink,Canvas::Small);
        if(hint)cv.text(row.detail,{30,h/2-2,w-8,h-2},c.muted,Canvas::Small);
    }else{
        if(selected)cv.box({5,2,w-5,h-2},12,c.tint);
        if(row.kind==Kind::Desktop||row.kind==Kind::Mobile){
            const float top=(h-32)/2;
            cv.box({14,top,46,top+32},8,selected&&!highlight?c.panel:c.tint);
            glyph(cv,row.kind,21,top+7,c.accent);
            cv.text(row.label,{56,5,w-28,h/2+3},c.ink,Canvas::Medium);
            cv.text(row.detail,{56,h/2,w-28,h-5},c.muted,Canvas::Small);
            cv.icon(ui::Icon::Next,w-26,h/2-9,c.muted);
        }else{
            glyph(cv,row.kind,15,(h-18)/2,c.accent);
            // Shortcuts keep their own lane; long localized labels are ellipsized.
            const float tail=w-14-(row.detail.empty()?0:std::clamp(int(row.detail.size()*8+10),34,210));
            cv.text(row.label,{46,0,tail,h},c.ink,Canvas::Body);
            if(!row.detail.empty())cv.text(row.detail,{tail+3,0,w-14,h},c.muted,Canvas::Small,false,true);
        }
    }
    if(FAILED(cv.dc->EndDraw())){cv.dc.Reset();throw Error{};}
}

namespace {
struct Entry {
    MSAAMENUINFO accessible{}; // Windows reads this prefix for Narrator/UI Automation.
    const Row* row{};
    wstring name;
};
struct Host {
    UINT dpi=96;
    int width=288;
    bool dark=false;
    std::unique_ptr<Canvas> canvas;
    vector<Entry> entries;
};
LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_NCCREATE){
        auto* cs=reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* s=reinterpret_cast<Host*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    // WM_ENTERIDLE supplies the actual native popup for THIS menu loop.
    // Keep keyboard, Narrator and click-outside behavior with USER32; do not
    // hook the desktop or modify other applications' menus.
    if(s&&s->canvas&&msg==WM_ENTERIDLE&&wp==MSGF_MENU&&lp){
        HWND menu=(HWND)lp;wchar_t cls[24]{};
        if(GetWindowThreadProcessId(menu,nullptr)==GetCurrentThreadId()&&GetClassNameW(menu,cls,24)&&wcscmp(cls,L"#32768")==0){
            RECT r{};GetWindowRect(menu,&r);
            if(r.right>r.left+8&&r.bottom>r.top+8){
                DWORD mode=2;DwmSetWindowAttribute(menu,33,&mode,sizeof mode);
                // Non-composited classic popups ignore DWMWA_WINDOW_CORNER_PREFERENCE.
                HRGN old=CreateRectRgn(0,0,0,0);
                if(old && GetWindowRgn(menu,old)==ERROR){
                    int d=MulDiv(20,s->dpi,96);
                    HRGN round=CreateRoundRectRgn(0,0,r.right-r.left+1,r.bottom-r.top+1,d,d);
                    if(round&&!SetWindowRgn(menu,round,TRUE))DeleteObject(round);
                }
                if(old)DeleteObject(old);
            }
        }
    }
    if(s&&msg==refreshMessage){EndMenu();return 0;}
    if(s&&msg==WM_MEASUREITEM){
        auto* m=reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
        if(m->CtlType==ODT_MENU && m->itemData){
            const auto& e=*reinterpret_cast<const Entry*>(m->itemData);
            m->itemWidth=MulDiv(s->width,s->dpi,96);
            m->itemHeight=MulDiv(height(*e.row),s->dpi,96);
            return TRUE;
        }
    }
    if(s&&msg==WM_DRAWITEM){
        auto* m=reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if(m->CtlType==ODT_MENU && m->itemData){
            auto& e=*reinterpret_cast<const Entry*>(m->itemData);
            const bool selected=(m->itemState&ODS_SELECTED)!=0;
            try{draw(*s->canvas,m->hDC,m->rcItem,s->dpi,*e.row,s->dark,selected);}
            catch(...){
                // Device loss must not make a command invisible or exit the menu loop.
                auto r=m->rcItem;
                FillRect(m->hDC,&r,GetSysColorBrush(selected?COLOR_HIGHLIGHT:COLOR_MENU));
                InflateRect(&r,-6,0);
                int saved=SaveDC(m->hDC);
                SetBkMode(m->hDC,TRANSPARENT);
                SetTextColor(m->hDC,GetSysColor(selected?COLOR_HIGHLIGHTTEXT:COLOR_MENUTEXT));
                DrawTextW(m->hDC,e.name.c_str(),-1,&r,DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
                RestoreDC(m->hDC,saved);
            }
            return TRUE;
        }
    }
    if(s&&msg==WM_MENUCHAR){
        const wchar_t key=wchar_t(LOWORD(wp));
        const auto menu=reinterpret_cast<HMENU>(lp);
        int start=0,n=int(s->entries.size());
        for(int i=0;i<n;++i)if(GetMenuState(menu,UINT(i),MF_BYPOSITION)&MF_HILITE){start=i+1;break;}
        for(int j=0;j<n;++j){
            int i=(start+j)%n;const auto& row=*s->entries[i].row;
            if(row.id&&!row.label.empty()&&std::towupper(row.label.front())==std::towupper(key))
                return MAKELRESULT(i,MNC_SELECT); // select only; sending always requires confirmation
        }
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
wstring nativeLabel(const Row& row) {
    auto label=row.label;
    if(!row.detail.empty())label+=(row.kind==Kind::Send?L"\t":L" · ")+row.detail;
    for(size_t pos=0;(pos=label.find(L'&',pos))!=wstring::npos;pos+=2)label.insert(pos,1,L'&');
    return label;
}
}
int show(HWND owner,POINT pt,const Rows& rows,const std::function<void(HWND)>& track){
    if(rows.empty())return 0;
    const HINSTANCE instance=GetModuleHandleW(nullptr);
    static const bool registered=[&]{WNDCLASSW c{};c.lpfnWndProc=proc;c.hInstance=instance;
        c.lpszClassName=L"TailNova.Flyout";return RegisterClassW(&c)!=0||GetLastError()==ERROR_CLASS_ALREADY_EXISTS;}();
    if(!registered)return 0;
    Host state;
    // May be invoked from a hotkey, the tray menu, or a command-line send.
    // Host the native menu on a real top-level window on the anchor monitor.
    HWND host=CreateWindowExW(WS_EX_TOOLWINDOW,L"TailNova.Flyout",L"",WS_POPUP,pt.x,pt.y,0,0,
        owner&&GetParent(owner)!=HWND_MESSAGE?owner:nullptr,nullptr,instance,&state);
    if(!host)return 0;
    Finally endHost{[&]{DestroyWindow(host);}};
    state.dpi=GetDpiForWindow(host);if(!state.dpi)state.dpi=96;
    state.dark=isDark();state.width=width(rows);
    MONITORINFO monitor{sizeof monitor};
    GetMonitorInfoW(MonitorFromPoint(pt,MONITOR_DEFAULTTONEAREST),&monitor);
    int areaWidth=monitor.rcWork.right-monitor.rcWork.left;
    if(areaWidth>0)state.width=std::min(state.width,std::max(100,MulDiv(areaWidth-16,96,state.dpi)));
    HIGHCONTRASTW hc{sizeof hc};
    if(SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof hc,&hc,0)&&!(hc.dwFlags&HCF_HIGHCONTRASTON))
        try{state.canvas=std::make_unique<Canvas>();}catch(...){}
    const auto panel=palette(state.dark).panel;
    HBRUSH bg=state.canvas?CreateSolidBrush(RGB((panel>>16)&255,(panel>>8)&255,panel&255)):nullptr;
    Finally deleteBrush{[&]{if(bg)DeleteObject(bg);}};
    HMENU menu=CreatePopupMenu();if(!menu)return 0;
    Finally endMenu{[&]{DestroyMenu(menu);}};
    MENUINFO mi{sizeof mi};mi.fMask=MIM_STYLE|MIM_MAXHEIGHT;mi.dwStyle=MNS_NOCHECK;
    int areaHeight=monitor.rcWork.bottom-monitor.rcWork.top;
    mi.cyMax=UINT(std::min(MulDiv(480,state.dpi,96),std::max(80,areaHeight-16)));
    if(bg){mi.fMask|=MIM_BACKGROUND;mi.hbrBack=bg;}
    SetMenuInfo(menu,&mi);
    state.entries.resize(rows.size());
    for(size_t i=0;i<rows.size();++i){
        const auto& row=rows[i];auto& e=state.entries[i];e.row=&row;
        e.name=row.label+(row.detail.empty()?L"":L" · "+row.detail);
        e.accessible={MSAA_MENU_SIG,DWORD(e.name.size()),e.name.data()};
        auto plain=nativeLabel(row);
        MENUITEMINFOW item{sizeof item};item.fMask=MIIM_FTYPE|MIIM_ID|MIIM_STATE;
        item.wID=row.id;item.fState=row.id?MFS_ENABLED:MFS_DISABLED;
        if(state.canvas){
            item.fMask|=MIIM_DATA;item.fType=MFT_OWNERDRAW;item.dwItemData=reinterpret_cast<ULONG_PTR>(&e);
        }else if(row.kind==Kind::Divider)item.fType=MFT_SEPARATOR;
        else{item.fMask|=MIIM_STRING;item.dwTypeData=plain.data();}
        if(!InsertMenuItemW(menu,UINT(i),TRUE,&item))return 0;
    }
    HWND previous=GetForegroundWindow();
    SetForegroundWindow(host);
    UINT flags=TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY;
    if(!animationsEnabled())flags|=TPM_NOANIMATION;
    if(track)track(host);
    Finally untrack{[&]{if(track)track(nullptr);}};
    int choice=TrackPopupMenuEx(menu,flags,pt.x,pt.y,host,nullptr);
    PostMessageW(host,WM_NULL,0,0);
    if(previous&&previous!=host&&IsWindow(previous)&&GetForegroundWindow()==host)SetForegroundWindow(previous);
    return choice;
}
} // namespace tn::flyout
