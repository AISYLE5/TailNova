// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include "../common/workspace.hpp"
#include "../common/drive.hpp"
#include "../common/local_http.hpp"
#include "../common/status-events.hpp"
#include "taildrive_ids.h"
#include "focus-cues.hpp"
#include "visual.hpp"
#include "flyout.hpp"
#include "taildrive-tutorial.hpp"
#include <atomic>
#include <commctrl.h>
#include <richedit.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <memory>
#include <shobjidl.h>
#include <thread>

namespace tn {
namespace {
wstring msg(const wchar_t *zh, const wchar_t *en) { return tr(zh, en); }
void fail(wstring error) { throw error; }
bool goodName(const wstring &n) {return validShareName(utf8(n));}
struct Share {
    wstring name, line, path;
    bool operator==(const Share&)const=default;
};
vector<Share> listedShares() {
    auto response=localRequest(localHttpRequest("GET",driveSharesPath),nowMs()+5000);
    vector<Share> out;
    for(auto& e:parseDriveShares(response)){
        // Canonical record identity includes the access username, not a
        // whitespace-padded human-readable CLI row.
        auto key=driveJsonString(e.name)+driveJsonString(e.path)+driveJsonString(e.who);
        out.push_back({wide(e.name),wide(key),wide(e.path)});
    }
    return out;
}
void editShare(int action,const wstring& old,const wstring& name,const wstring& path) {
    string method,body;unsigned expected=204;
    if(action==TD_SHARE){
        method="PUT";expected=201;
        body="{\"name\":"+driveJsonString(utf8(name))+",\"path\":"+driveJsonString(utf8(path))+"}";
    }else if(action==TD_RENAME){
        method="POST";body="["+driveJsonString(utf8(old))+","+driveJsonString(utf8(name))+"]";
    }else {method="DELETE";body=utf8(old);}
    localRequest(localHttpRequest(method,driveSharesPath,body),nowMs()+5000,expected);
}
wstring localFolder(HWND w) {
    ComPtr<IFileOpenDialog> f;
    check(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)));
    DWORD options = 0;
    check(f->GetOptions(&options));
    check(f->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST));
    f->SetTitle(tr(L"选择要共享的本机目录", L"Choose a local folder to share"));
    auto hr = f->Show(w);
    if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return {};
    check(hr);
    ComPtr<IShellItem> item;
    check(f->GetResult(&item));
    PWSTR p = nullptr;
    check(item->GetDisplayName(SIGDN_FILESYSPATH, &p));
    wstring path = p;
    CoTaskMemFree(p);
    if (path.size() < 3 || path[1] != L':' || path[2] != L'\\')
        fail(msg(L"请选择本机文件夹。", L"Choose a local folder."));
    auto type = GetDriveTypeW(path.substr(0, 3).c_str());
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE)
        fail(msg(L"不能转发网络盘。", L"Network drives cannot be reshared here."));
    return path;
}
Network driveState(Backend k) {
    require(k!=Backend::Unavailable);
    auto n=parseStatus(localRequest(localHttpRequest("GET","/localapi/v0/status?peers=false"),nowMs()+5000));
    if (n.backend != "Running" || n.identity.empty())
        fail(msg(L"网络服务未连接或已切换。", L"Backend disconnected or changed."));
    return n;
}
wstring denied(bool publish) {
    return publish ? msg(L"这台电脑还不能共享文件夹。",
                         L"This computer cannot share folders yet.")
                   : msg(L"这台电脑还不能访问共享文件夹。",
                         L"This computer cannot access shared folders yet.");
}
void requireDrive(const Network &n, bool publishing) {
    if (!n.driveCapsKnown)
        fail(msg(L"内核未返回本机 Taildrive 权限；请刷新或检查当前核心版本。",
                 L"The core did not report this device's Taildrive permissions. Refresh or check the core "
                 L"version."));
    if (publishing ? !n.driveShare : !n.driveAccess)
        fail(denied(publishing));
}
#include "drive-surface.inc"
// Use the system RichEdit renderer for per-range colours. Keep the resource's
// plain read-only edit in place if the system component cannot be loaded.
bool isPolicyRich(HWND w){wchar_t name[32]{};return GetClassNameW(w,name,32)&&!_wcsicmp(name,L"RICHEDIT50W");}
void createPolicyEditor(HWND h){
    static auto library=LoadLibraryExW(L"msftedit.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    HWND old=GetDlgItem(h,TD_POLICY);if(!old||!library)return;
    DWORD style=(DWORD)GetWindowLongPtrW(old,GWL_STYLE);
    HWND rich=CreateWindowExW(0,L"RICHEDIT50W",L"",style,0,0,1,1,h,nullptr,GetModuleHandleW(nullptr),nullptr);
    if(!rich)return;
    SetWindowPos(rich,old,0,0,1,1,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    DestroyWindow(old);SetWindowLongPtrW(rich,GWLP_ID,TD_POLICY);
    SendMessageW(rich,EM_AUTOURLDETECT,0,0);
}
void stylePolicy(HWND w,COLORREF bg,COLORREF ink){
    if(!w||!isPolicyRich(w))return;
    CHARRANGE saved{};POINT scroll{};SendMessageW(w,EM_EXGETSEL,0,(LPARAM)&saved);
    SendMessageW(w,EM_GETSCROLLPOS,0,(LPARAM)&scroll);
    SendMessageW(w,EM_SETBKGNDCOLOR,0,bg);
    auto paint=[&](LONG start,LONG end,COLORREF color,bool underline){
        CHARRANGE span{start,end};SendMessageW(w,EM_EXSETSEL,0,(LPARAM)&span);
        CHARFORMAT2W f{};f.cbSize=sizeof f;f.dwMask=CFM_COLOR|CFM_UNDERLINE;
        f.crTextColor=color;f.dwEffects=underline?CFE_UNDERLINE:0;
        SendMessageW(w,EM_SETCHARFORMAT,SCF_SELECTION,(LPARAM)&f);
    };
    paint(0,-1,ink,false);
    SendMessageW(w,EM_EXSETSEL,0,(LPARAM)&saved);SendMessageW(w,EM_SETSCROLLPOS,0,(LPARAM)&scroll);
    SendMessageW(w,EM_SETMODIFY,FALSE,0);
}
// Keep the native edit/list semantics (IME, clipboard, UIA, keyboard), but
// strip the dialog-template sunken edge and clip the field to the new shape.
void shapeField(HWND w){
    RECT r{};GetWindowRect(w,&r);int rad=MulDiv(23,GetDpiForWindow(w),96);
    if(r.right<=r.left+2||r.bottom<=r.top+2)return;
    HRGN mask=CreateRoundRectRgn(0,0,r.right-r.left+1,r.bottom-r.top+1,rad,rad);
    if(mask&&!SetWindowRgn(w,mask,TRUE))DeleteObject(mask);
}
LRESULT CALLBACK shapeFieldProc(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    if(m==WM_NCDESTROY)RemoveWindowSubclass(w,shapeFieldProc,id);
    if(m==WM_SIZE || m==WM_DPICHANGED_AFTERPARENT){
        auto result=DefSubclassProc(w,m,wp,lp);shapeField(w);
        if(GetDlgCtrlID(w)==TD_WEBDAV_URL||GetDlgCtrlID(w)==TD_PATH||GetDlgCtrlID(w)==TD_NAME){
            RECT r{};GetClientRect(w,&r);int dpi=GetDpiForWindow(w);
            r.left+=MulDiv(4,dpi,96);r.right-=MulDiv(4,dpi,96);
            r.top+=MulDiv(7,dpi,96);r.bottom-=MulDiv(2,dpi,96);
            SendMessageW(w,EM_SETRECT,0,(LPARAM)&r);
        }
        return result;
    }
    return DefSubclassProc(w,m,wp,lp);
}
void modernField(HWND w,bool contrast){
    if(contrast){
        RemoveWindowSubclass(w,shapeFieldProc,1);SetWindowRgn(w,nullptr,TRUE);
    }else SetWindowSubclass(w,shapeFieldProc,1,0);
    LONG_PTR style=GetWindowLongPtrW(w,GWL_STYLE),ex=GetWindowLongPtrW(w,GWL_EXSTYLE);
    LONG_PTR next=contrast?style|WS_BORDER:style&~WS_BORDER;
    LONG_PTR ext=ex&~(WS_EX_CLIENTEDGE|WS_EX_STATICEDGE);
    if(next!=style||ext!=ex){
        SetWindowLongPtrW(w,GWL_STYLE,next);SetWindowLongPtrW(w,GWL_EXSTYLE,ext);
        SetWindowPos(w,nullptr,0,0,0,0,SWP_FRAMECHANGED|SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
    if(!contrast)shapeField(w);
    int id=GetDlgCtrlID(w),gap=MulDiv(12,GetDpiForWindow(w),96);
    if(id==TD_POLICY)SendMessageW(w,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(gap,gap));
}
struct Look {
    visual::Color c = visual::day;
    HFONT body{}, heading{}, title{},mono{};
    bool wide = false;
    std::unique_ptr<DriveSurface> surface;
    bool noHardware=false;
    bool hc = false;
    ~Look() {
        if(mono)DeleteObject(mono);
        if (title) DeleteObject(title);
        if (heading) DeleteObject(heading);
        if (body) DeleteObject(body);
    }
    void apply(HWND h, int previewMode = -1) {
        HIGHCONTRASTW a{sizeof a};
        hc = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof a, &a, 0) && (a.dwFlags & HCF_HIGHCONTRASTON);
        // Monochrome, without islands of inverse color. System high contrast wins.
        BOOL dark = !hc && (previewMode < 0 ? visual::isDark() : previewMode != 0);
        c=visual::palette(dark!=FALSE);
        DwmSetWindowAttribute(h,20,&dark,sizeof dark);
        for(int id:{TD_LIST,TD_WEBDAV_URL,TD_NAME,TD_PATH,TD_POLICY})if(HWND field=GetDlgItem(h,id)){
            SetWindowTheme(field,hc?nullptr:dark?L"DarkMode_Explorer":L"Explorer",nullptr);
            modernField(field,hc);
        }
        if (!body) {
            LOGFONTW f{};
            if (GetObjectW((HFONT)SendMessageW(h, WM_GETFONT, 0, 0), sizeof f, &f)) {
                lstrcpynW(f.lfFaceName, chinese ? L"Microsoft YaHei UI" : L"Segoe UI", LF_FACESIZE);
                f.lfQuality = CLEARTYPE_QUALITY;
                body = CreateFontIndirectW(&f);
                if (body)
                    for (HWND child = GetWindow(h, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
                        SendMessageW(child, WM_SETFONT, (WPARAM)body, TRUE);
                LOGFONTW fixed=f;lstrcpynW(fixed.lfFaceName,L"Consolas",LF_FACESIZE);mono=CreateFontIndirectW(&fixed);
                if(mono)SendDlgItemMessageW(h,TD_POLICY,WM_SETFONT,(WPARAM)mono,TRUE);
                f.lfHeight = MulDiv(f.lfHeight, 3, 2);
                f.lfWeight = FW_SEMIBOLD;
                heading = CreateFontIndirectW(&f);
                f.lfHeight = MulDiv(f.lfHeight, 4, 3);
                title = CreateFontIndirectW(&f);
            }
        }
        if (title) SendDlgItemMessageW(h, TD_TITLE, WM_SETFONT, (WPARAM)title, TRUE);
        if(heading)SendDlgItemMessageW(h,TD_OWN,WM_SETFONT,(WPARAM)heading,TRUE);
        stylePolicy(GetDlgItem(h,TD_POLICY),hc?GetSysColor(COLOR_WINDOW):rgb(c.panel),
                    hc?GetSysColor(COLOR_WINDOWTEXT):rgb(c.ink));
        RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    }
    static COLORREF rgb(unsigned v) { return RGB(v >> 16, v >> 8, v); }
    INT_PTR paint(HWND h, UINT m, WPARAM wp, LPARAM lp) {
        if (m == WM_DRAWITEM) {
            auto *p = (DRAWITEMSTRUCT *)lp;
            if (p && !hc && !noHardware && (p->CtlType==ODT_STATIC || p->CtlType==ODT_BUTTON)) {
                try {
                    if (!surface) surface=std::make_unique<DriveSurface>();
                    surface->draw(h,*p,c);
                    return TRUE;
                } catch (...) { surface.reset(); noHardware=true; } // Keep native/remote-session fallback usable.
            }
            if(p && ((p->CtlType==ODT_STATIC && p->CtlID!=TD_RULE) || p->CtlID==TD_CONSOLE)){
                RECT r=p->rcItem;HDC dc=p->hDC;int saved=SaveDC(dc);
                auto back=hc?GetSysColor(COLOR_WINDOW):rgb((p->CtlID==TD_TITLE||p->CtlID==TD_EMPTY||p->CtlID==TD_HINT||p->CtlID==TD_NET_HINT||p->CtlID==TD_FORM_TITLE||p->CtlID==TD_LABEL||p->CtlID==TD_EDITOR_HINT)?c.panel:c.bg);
                SetDCBrushColor(dc,back);FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
                SetBkMode(dc,TRANSPARENT);SetTextColor(dc,hc?GetSysColor(COLOR_WINDOWTEXT):rgb(c.ink));
                auto font=p->CtlID==TD_TITLE && title?title:body;
                if(font)SelectObject(dc,font);
                wchar_t text[768]{};GetWindowTextW(p->hwndItem,text,768);
                HFONT linkFont=nullptr;
                if(p->CtlID==TD_CONSOLE && font){
                    LOGFONTW lf{};if(GetObjectW(font,sizeof(lf),&lf)){
                        lf.lfUnderline=TRUE;linkFont=CreateFontIndirectW(&lf);if(linkFont)SelectObject(dc,linkFont);
                    }
                }
                DrawTextW(dc,text,-1,&r,DT_LEFT|DT_WORDBREAK|DT_EDITCONTROL|DT_NOPREFIX);
                if(p->CtlID==TD_CONSOLE&&desktopFocusCue(p->hwndItem,p->itemState,hc))DrawFocusRect(dc,&r);
                RestoreDC(dc,saved);if(linkFont)DeleteObject(linkFont);return TRUE;
            }
            if (p && p->CtlType == ODT_STATIC && p->CtlID == TD_RULE) {
                auto brush=CreateSolidBrush(hc ? GetSysColor(COLOR_WINDOWTEXT) : rgb(c.line));
                FillRect(p->hDC,&p->rcItem,brush); DeleteObject(brush); return TRUE;
            }
            if (!p || p->CtlType != ODT_BUTTON)
                return FALSE;
            HDC dc = p->hDC;
            bool disabled = p->itemState & ODS_DISABLED, down = p->itemState & ODS_SELECTED;
            COLORREF fg=hc?GetSysColor(disabled?COLOR_GRAYTEXT:COLOR_BTNTEXT):rgb(disabled?c.muted:c.ink);
            COLORREF fill=hc?GetSysColor(COLOR_BTNFACE):rgb((p->CtlID==TD_SHARE||p->CtlID==TD_CONFIRM_EDIT)&&!disabled?c.button:down?c.tint:c.bg);
            if(!hc&&(p->CtlID==TD_SHARE||p->CtlID==TD_CONFIRM_EDIT)&&!disabled)fg=rgb(c.onButton);
            RECT r = p->rcItem;
            int saved = SaveDC(dc);
            SetDCBrushColor(dc, hc ? GetSysColor(COLOR_BTNFACE) : rgb(p->CtlID==TD_SHARE||p->CtlID==TD_COPY_WEBDAV||p->CtlID==TD_CONFIRM_EDIT||p->CtlID==TD_CANCEL_EDIT?c.panel:c.bg));
            FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
            SelectObject(dc, GetStockObject(DC_PEN));
            SelectObject(dc, GetStockObject(DC_BRUSH));
            SetDCPenColor(dc,
                          hc ? GetSysColor(COLOR_WINDOWTEXT) : rgb(c.line));
            SetDCBrushColor(dc, fill);
            int radius = MulDiv(12, GetDpiForWindow(h), 96);
            RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, fg);
            wchar_t text[120]{};
            GetWindowTextW(p->hwndItem, text, 120);
            DrawTextW(dc, text, -1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
            if (desktopFocusCue(p->hwndItem,p->itemState,hc)) {
                InflateRect(&r, -3, -3);
                DrawFocusRect(dc, &r);
            }
            RestoreDC(dc, saved);
            return TRUE;
        }
        if (!hc && (m == WM_CTLCOLORDLG || m == WM_CTLCOLORSTATIC || m == WM_CTLCOLORLISTBOX ||
                    m == WM_CTLCOLOREDIT)) {
            int id = lp ? GetDlgCtrlID((HWND)lp) : 0;
            bool field = m==WM_CTLCOLOREDIT || id==TD_POLICY;
            auto dc = (HDC)wp;
            COLORREF bg = rgb((id==TD_WEBDAV_URL||id==TD_PATH||id==TD_NAME)?c.bg:(field||id==TD_LIST)?c.panel:c.bg);
            SetTextColor(dc, rgb(id == TD_INTRO ? c.accent : id == TD_HINT || id == TD_NET_HINT || id == TD_EMPTY ? c.muted : c.ink));
            SetBkColor(dc, bg);
            SetDCBrushColor(dc, bg);
            return (INT_PTR)GetStockObject(DC_BRUSH);
        }
        return FALSE;
    }
};
wstring guessName(const wstring &p) {
    auto n = p.substr(p.find_last_of(L"\\/") + 1);
    for (auto &c : n)
        if (c >= L'A' && c <= L'Z')
            c += L'a' - L'A';
    return goodName(n) ? n : L"";
}
wstring policyText(){
    wstring result;
    for(auto c:wide(tutorial::document())){
        if(c==L'\n')result+=L'\r';
        result+=c;
    }
    return result;
}
// Keep standard edit-control mouse, keyboard, Copy and context-menu handling.
// Classic multiline EDIT does not implement Ctrl+A consistently.
LRESULT CALLBACK policyKeys(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    if(m==WM_CHAR && wp==1){
        GETTEXTLENGTHEX len{GTL_NUMCHARS,1200};auto end=isPolicyRich(w)?SendMessageW(w,EM_GETTEXTLENGTHEX,(WPARAM)&len,0):-1;
        SendMessageW(w,EM_SETSEL,0,end);return 0;
    }
    if(m==WM_CONTEXTMENU && isPolicyRich(w)){
        CHARRANGE sel{};SendMessageW(w,EM_EXGETSEL,0,(LPARAM)&sel);
        flyout::Rows commands;
        if(sel.cpMin!=sel.cpMax)commands.push_back({1,flyout::Kind::Copy,tr(L"复制",L"Copy"),L"Ctrl+C"});
        commands.push_back({2,flyout::Kind::SelectAll,tr(L"全选",L"Select all"),L"Ctrl+A"});
        POINT p{(short)LOWORD(lp),(short)HIWORD(lp)};
        if(p.x==-1 && p.y==-1){GetCaretPos(&p);ClientToScreen(w,&p);}
        auto command=flyout::show(w,p,commands);
        if(command==1)SendMessageW(w,WM_COPY,0,0);
        if(command==2)SendMessageW(w,EM_SETSEL,0,(LPARAM)tutorial::document().size());
        return 0;
    }
    if(m==WM_NCDESTROY)RemoveWindowSubclass(w,policyKeys,id);
    return DefSubclassProc(w,m,wp,lp);
}
struct Result {
    string scope;
    std::atomic<bool> done{false};
    UINT_PTR token=0;
    Backend kind = Backend::Unavailable;
    vector<Share> shares;
    wstring note;
    bool listed = false, reading = false, capsKnown = false, access = false, share = false;
};
struct State {
    bool pageVisible=false;
    bool fixture = false, capsKnown = false, mayShare = false, mayAccess = false;
    bool guide() const {return capsKnown && !mayShare && !mayAccess;}
    bool workspace() const {return capsKnown && (mayShare || mayAccess);}
    Look look;
    HINSTANCE resources{};
    SIZE size{}, outer{};

    string scope;
    Backend shown = Backend::Unavailable;
    vector<Share> shares;
    struct Draft {int action;wstring old,name,path,identity;string scope;Backend backend;};
    std::optional<Draft> draft;
    RECT card{},addressSlot{},nameSlot{},pathSlot{};
    int pressAction=0,pressRow=-1;
    wstring pressIdentity;
    string pressScope;
    void (*copyText)(HWND,const wstring&)=putClipboard;
    std::shared_ptr<Result> job;
#ifdef TN_RESIZE_TEST
    int fixtureAction=0;
    wstring fixtureOld,fixtureRow,fixtureName,fixturePath,fixtureFolder;
#endif
};
void set(HWND h, int id, const wchar_t *text) {
    SetDlgItemTextW(h, id, text);
    InvalidateRect(GetDlgItem(h,id),nullptr,FALSE);
}
void layout(HWND h,State &s) {
    if(!s.size.cx)return;
    RECT area{},unit{0,0,1000,1000};GetClientRect(h,&area);MapDialogRect(h,&unit);
    if(!unit.right||!unit.bottom)return;
    int width=MulDiv(area.right,1000,unit.right);
    bool wide=width>=402,has=!s.shares.empty();s.look.wide=wide;
    bool narrow=MulDiv(area.right,96,GetDpiForWindow(h))<440;
    int insetPx=MulDiv(narrow?12:24,GetDpiForWindow(h),96);
    int x=MulDiv(insetPx,1000,unit.right),body=std::max(60,width-2*x),end=x+body;
    bool changed=false;
    auto put=[&](int id,int l,int t,int w,int ht){RECT r{l,t,l+w,t+ht};MapDialogRect(h,&r);
        auto child=GetDlgItem(h,id);RECT old{};GetWindowRect(child,&old);MapWindowPoints(nullptr,h,(POINT*)&old,2);
        if(!EqualRect(&old,&r)){changed=true;SetWindowPos(child,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,
            SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOCOPYBITS|SWP_NOREDRAW);}};
    auto show=[&](int id,bool visible){auto child=GetDlgItem(h,id);if(bool(GetWindowLongPtrW(child,GWL_STYLE)&WS_VISIBLE)!=visible){
        changed=true;SetWindowPos(child,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW|
            (visible?SWP_SHOWWINDOW:SWP_HIDEWINDOW));}};
    bool guide=s.guide();s.card={};s.addressSlot={};s.nameSlot={};s.pathSlot={};bool prior=GetPropW(h,L"TailNova.SetupOnly")!=nullptr;
    if(guide!=prior){if(guide)SetPropW(h,L"TailNova.SetupOnly",(HANDLE)1);else RemovePropW(h,L"TailNova.SetupOnly");}
    show(TD_SETUP_NOTE,guide);show(TD_CONSOLE,guide);
    const auto dpi=GetDpiForWindow(h);
    auto finishLayout=[&](int height){
        if(prior!=guide || (int)(INT_PTR)GetPropW(h,L"TailNova.DriveHeight")!=height){
            SetPropW(h,L"TailNova.DriveHeight",(HANDLE)(INT_PTR)height);
            PostMessageW(GetAncestor(h,GA_ROOT),TN_DRIVE_REMEASURE,0,0);
        }
        if(changed)RedrawWindow(h,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
    };
    // Unknown permissions (including the first check) are not a denied policy.
    if(!s.capsKnown){
        for(HWND child=GetWindow(h,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
            show(GetDlgCtrlID(child),GetDlgCtrlID(child)==TD_MESSAGE);
        int notice=MulDiv(MulDiv(narrow?78:54,dpi,96),1000,unit.bottom);
        put(TD_MESSAGE,x,8,body,notice);RECT ext{0,0,1,notice+16};MapDialogRect(h,&ext);
        finishLayout(MulDiv(ext.bottom,96,dpi));return;
    }
    // Allow the literal address to wrap at the narrowest window sizes.
    auto urlHeight=MulDiv(MulDiv(narrow?52:34,dpi,96),1000,unit.bottom);
    if(guide){
        for(HWND child=GetWindow(h,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)){
            int id=GetDlgCtrlID(child);if(id!=TD_SETUP_NOTE && id!=TD_CONSOLE && id!=TD_POLICY)show(id,false);
        }
        show(TD_POLICY,true);
        int textWidth=MulDiv(body,unit.right,1000);
        HDC dc=GetDC(h);auto font=(HFONT)SendDlgItemMessageW(h,TD_SETUP_NOTE,WM_GETFONT,0,0);
        auto prev=font?SelectObject(dc,font):nullptr;RECT measured{0,0,textWidth,0};
        DrawTextW(dc,ui::share::setupNote.get(),-1,&measured,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
        if(prev)SelectObject(dc,prev);
        ReleaseDC(h,dc);
        int copyH=MulDiv(measured.bottom+MulDiv(16,dpi,96),1000,unit.bottom);
        int y=8;put(TD_SETUP_NOTE,x,y,body,copyH);y+=copyH;
        put(TD_CONSOLE,x,y,body,urlHeight);y+=urlHeight+4;
        RECT frame{};GetClientRect(GetAncestor(h,GA_ROOT),&frame);
        int visible=MulDiv(std::max(1L,frame.bottom-MulDiv(54,dpi,96)),1000,unit.bottom);
        int codeH=std::max(95,visible-y-10);put(TD_POLICY,x,y,body,codeH);
        RECT ext{0,0,1,y+codeH+10};MapDialogRect(h,&ext);int height=MulDiv(ext.bottom,96,dpi);
        finishLayout(height);return;
    }
    // The single workspace shows exactly what this device may do. A user
    // with both capabilities sees the local shares and WebDAV copy together;
    // no navigation tabs or hidden second page are involved.
    show(TD_TITLE,true);show(TD_MESSAGE,true);
    for(int id:{TD_RULE,TD_INTRO,TD_CONSOLE,TD_POLICY,TD_RAIL_CAP,TD_KICKER,TD_PRODUCT,IDCANCEL,TD_OWN,TD_RENAME,TD_REMOVE})show(id,false);
    bool editor=s.mayShare&&s.draft.has_value();
    for(int id:{TD_FORM_TITLE,TD_PATH,TD_LABEL,TD_NAME,TD_EDITOR_HINT,TD_CONFIRM_EDIT,TD_CANCEL_EDIT})show(id,editor);
    show(TD_HINT,s.mayShare&&has);show(TD_EMPTY,s.mayShare&&!has);show(TD_LIST,s.mayShare&&has);show(TD_SHARE,s.mayShare&&!editor);
    show(TD_NET_HINT,s.mayAccess);show(TD_WEBDAV_URL,s.mayAccess);show(TD_COPY_WEBDAV,s.mayAccess);
    const int cardLeft=x,cardRight=end;
    const auto dx=[&](int n){return MulDiv(MulDiv(n,dpi,96),1000,unit.right);};
    const auto dy=[&](int n){return MulDiv(MulDiv(n,dpi,96),1000,unit.bottom);};
    x+=dx(12);end-=dx(12);body=std::max(1,end-x);
    const int bh=dy(38),gap=dy(8),buttonW=std::min(body,dx(chinese?122:142));
    int y=dy(12);
    if(s.mayShare&&!editor&&body>=dx(315)){
        put(TD_TITLE,x,y,std::max(1,body-buttonW-dx(8)),bh);
        put(TD_SHARE,end-buttonW,y,buttonW,bh);y+=bh+gap;
    }else{
        put(TD_TITLE,x,y,body,bh);y+=bh;
        if(s.mayShare&&!editor){put(TD_SHARE,x,y,buttonW,bh);y+=bh;}
        y+=gap;
    }
    if(editor){
        const auto field=[&](int id,RECT& slot,int height){
            slot={x,y,end,y+height};MapDialogRect(h,&slot);
            put(id,x+dx(8),y+dy(4),std::max(1,body-dx(16)),std::max(1,height-dy(8)));y+=height;
        };
        put(TD_FORM_TITLE,x,y,body,dy(27));y+=dy(29);
        field(TD_PATH,s.pathSlot,dy(narrow&&s.draft->path.size()>35?62:42));y+=gap;
        put(TD_LABEL,x,y,body,dy(24));y+=dy(24);
        field(TD_NAME,s.nameSlot,bh);y+=gap;
        wchar_t hint[512]{};GetDlgItemTextW(h,TD_EDITOR_HINT,hint,512);
        HDC textDC=GetDC(h);auto previous=s.look.body?SelectObject(textDC,s.look.body):nullptr;
        RECT measured{0,0,MulDiv(body,unit.right,1000),0};DrawTextW(textDC,hint,-1,&measured,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
        if(previous)SelectObject(textDC,previous);
        ReleaseDC(h,textDC);
        int hintH=std::max(dy(26),MulDiv(measured.bottom+MulDiv(12,dpi,96),1000,unit.bottom));
        put(TD_EDITOR_HINT,x,y,body,hintH);y+=hintH+gap;
        int confirmW=std::min(body,dx(chinese?112:132)),cancelW=std::min(body,dx(90));
        if(body>=confirmW+cancelW+dx(8)){
            put(TD_CANCEL_EDIT,end-confirmW-cancelW-dx(8),y,cancelW,bh);
            put(TD_CONFIRM_EDIT,end-confirmW,y,confirmW,bh);y+=bh;
        }else{
            put(TD_CANCEL_EDIT,x,y,body,bh);y+=bh+gap;
            put(TD_CONFIRM_EDIT,x,y,body,bh);y+=bh;
        }
        y+=dy(18);
    }
    if(s.mayAccess){
        // The address is a tool row directly below the shared-folder heading,
        // then the native share list follows. Stack only at narrow widths.
        const int copyWidth=std::min(body,dx(chinese?118:138)),labelH=dy(24);
        put(TD_NET_HINT,x,y,body,labelH);y+=labelH;
        auto placeAddress=[&](int w,int height){
            RECT slot{x,y,x+w,y+height};MapDialogRect(h,&slot);s.addressSlot=slot;
            put(TD_WEBDAV_URL,x+dx(8),y+dy(4),std::max(1,w-dx(16)),std::max(1,height-dy(8)));
        };
        if(body>copyWidth+dx(240)+dx(8)){
            placeAddress(body-copyWidth-dx(8),bh);
            put(TD_COPY_WEBDAV,end-copyWidth,y,copyWidth,bh);y+=bh;
        }else{
            placeAddress(body,dy(50));y+=dy(50)+gap;
            put(TD_COPY_WEBDAV,x,y,body,bh);y+=bh;
        }
        y+=gap;
    }
    if(s.mayShare){
        RECT view{};GetClientRect(GetAncestor(h,GA_ROOT),&view);
        int bodyPx=MulDiv(body,unit.right,1000),row=DriveSurface::stackActions(float(MulDiv(bodyPx,96,dpi)-18))?94:72;
        int rowPx=MulDiv(row,dpi,96);auto list=GetDlgItem(h,TD_LIST);
        if((int)SendMessageW(list,LB_GETITEMHEIGHT,0,0)!=rowPx)SendMessageW(list,LB_SETITEMHEIGHT,0,rowPx);
        int wanted=std::max(1,(int)std::min<size_t>(s.shares.size(),5))*dy(row)+2;
        int listHeight=std::max(dy(row),std::min(wanted,std::max(dy(row),MulDiv(view.bottom,1000,unit.bottom)/2)));
        put(TD_LIST,x,y,body,listHeight);put(TD_EMPTY,x,y,body,dy(72));
        y+=(has?listHeight:dy(72))+gap;
        if(has){put(TD_HINT,x,y,body,dy(narrow?42:25));y+=dy(narrow?42:25)+gap;}
    }
    y+=dy(6);
    RECT card{cardLeft,dy(2),cardRight,y};MapDialogRect(h,&card);s.card=card;
    int notice=narrow?31:17;put(TD_MESSAGE,x,y+2,body,notice);
    RECT extent{0,0,1,y+notice+7};MapDialogRect(h,&extent);
    int dip=MulDiv(extent.bottom,96,GetDpiForWindow(h));
    // Only changed geometry/visibility needs a full repaint, especially when
    // the setup guide is already visible and a background check completes.
    finishLayout(dip);

}
void busy(HWND h, bool yes) {
    auto s=(State*)GetWindowLongPtrW(h,DWLP_USER);
    bool editor=s&&s->draft.has_value();
    EnableWindow(GetDlgItem(h,TD_COPY_WEBDAV),!yes);
    for(int id:{TD_LIST,TD_SHARE})EnableWindow(GetDlgItem(h,id),!yes&&!editor);
    for(int id:{TD_NAME,TD_PATH,TD_CONFIRM_EDIT,TD_CANCEL_EDIT})EnableWindow(GetDlgItem(h,id),!yes&&editor);
    bool selected = SendDlgItemMessageW(h, TD_LIST, LB_GETCURSEL, 0, 0) != LB_ERR;
    for (int id : {TD_RENAME, TD_REMOVE})
        EnableWindow(GetDlgItem(h, id), !yes && selected);
}
void run(HWND h, State &s, int action, wstring old = {}, wstring name = {}, wstring path = {},
         wstring expectedRow = {}) {
    if (s.job)
        return;
    auto r = s.job = std::make_shared<Result>();
    static std::atomic<UINT_PTR> serial{0};r->token=++serial;
    KillTimer(h,1);
    if(action==TD_REFRESH)r->reading=true;
    auto shown = s.shown;
    auto shownScope = s.scope;
    busy(h, true);
    set(h, TD_MESSAGE, action==TD_REFRESH&&!s.capsKnown?ui::share::checking.get():tr(L"处理中…", L"Working…"));
#ifdef TN_RESIZE_TEST
    if(s.fixture){s.fixtureAction=action;s.fixtureOld=old;s.fixtureRow=expectedRow;s.fixtureName=name;s.fixturePath=path;return;}
#endif
    std::thread([=] {
        Finally complete{[&]{r->done=true;PostMessageW(h,TN_DRIVE_DONE,r->token,0);}};
        try {
            auto kind = activeBackend();
            r->kind = kind;
            r->reading = true;
            auto n = driveState(kind);
            r->scope = n.identity;
            r->capsKnown = n.driveCapsKnown;
            r->access = n.driveAccess;
            r->share = n.driveShare;
            if(action==TD_REFRESH && (!n.driveCapsKnown||!n.driveShare)){return;}
            requireDrive(n,true);
            if (action != TD_REFRESH) {
                if (kind != shown || r->scope != shownScope)
                    fail(msg(L"服务已切换，请刷新。", L"Backend changed. Refresh first."));
                auto before = listedShares();
                bool exists = false;
                for (auto &e : before) {
                    if (e.name == old && e.line==expectedRow)
                        exists = true;
                    if ((action == TD_SHARE || action == TD_RENAME) && e.name == name)
                        fail(msg(L"共享名已被使用。", L"That share name is already in use."));
                }
                if (action != TD_SHARE && !exists)
                    fail(msg(L"共享已不存在。", L"Share no longer exists."));
                auto fresh=driveState(kind);requireDrive(fresh,true);
                if (fresh.identity != shownScope)
                    fail(msg(L"账号已切换，请刷新。", L"Account changed. Refresh first."));
                editShare(action,old,name,path);
            }
            r->shares = listedShares();
            auto final=driveState(kind);
            if (final.identity!=r->scope||!final.driveCapsKnown||!final.driveShare){r->capsKnown=r->access=r->share=false;r->scope.clear();
                fail(msg(L"账号或权限已切换，请刷新。",L"Account or permissions changed. Refresh first."));}
            r->access=final.driveAccess;
            r->listed = true;
            r->note = msg(L"自带内核", L"Bundled core") +
                      L" · " + std::to_wstring(r->shares.size()) +
                      msg(L" 个我共享的文件夹", L" local shares");
        } catch (const wstring &e) {
            r->note = e;
        } catch (...) {
            r->note = msg(L"无法访问 Taildrive，请检查服务及权限。",
                          L"Cannot access Taildrive. Check the service and permissions.");
        }
    }).detach();
}
// A list row owns its menu; changing the selection is never an action by itself.
int folderAt(HWND list,POINT pt){
    auto hit=SendMessageW(list,LB_ITEMFROMPOINT,0,MAKELPARAM(pt.x,pt.y));if(HIWORD(hit))return -1;
    RECT row{};int i=LOWORD(hit);return SendMessageW(list,LB_GETITEMRECT,i,(LPARAM)&row)!=LB_ERR&&PtInRect(&row,pt)?i:-1;
}
int folderActionAt(HWND w,POINT p,int row){
    RECT r{};if(row<0||SendMessageW(w,LB_GETITEMRECT,row,(LPARAM)&r)==LB_ERR)return 0;
    int dpi=GetDpiForWindow(w);auto dip=[&](int n){return float(n)*96/dpi;};
    float x=dip(p.x-r.left),y=dip(p.y-r.top),width=dip(r.right-r.left),height=dip(r.bottom-r.top);
    auto contains=[&](visual::Rect q){return x>=q.left&&x<q.right&&y>=q.top&&y<q.bottom;};
    return contains(DriveSurface::renameBox(width,height))?TD_RENAME:contains(DriveSurface::stopBox(width,height))?TD_REMOVE:0;
}
LRESULT CALLBACK folderKeys(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    HWND parent=GetParent(w);auto s=(State*)GetWindowLongPtrW(parent,DWLP_USER);
    auto chosen=[&]{return int(SendMessageW(w,LB_GETCURSEL,0,0));};
    auto clear=[&]{if(s){s->pressAction=0;s->pressRow=-1;s->pressIdentity.clear();s->pressScope.clear();}};
    if(s&&m==WM_LBUTTONDOWN){
        TRACKMOUSEEVENT track{sizeof track,TME_LEAVE,w,0};TrackMouseEvent(&track);
        clear();POINT p{(short)LOWORD(lp),(short)HIWORD(lp)};int row=folderAt(w,p);
        if(IsWindowEnabled(w)&&!s->job&&s->mayShare&&row>=0&&size_t(row)<s->shares.size()){
            s->pressAction=folderActionAt(w,p,row);s->pressRow=row;
            s->pressIdentity=s->shares[row].line;s->pressScope=s->scope;
        }
    }
    if(s&&m==WM_LBUTTONUP){
        POINT p{(short)LOWORD(lp),(short)HIWORD(lp)};int row=folderAt(w,p),action=folderActionAt(w,p,row);
        bool execute=IsWindowEnabled(w)&&!s->job&&s->mayShare&&action&&action==s->pressAction&&
            row==s->pressRow&&row==chosen()&&row>=0&&size_t(row)<s->shares.size()&&
            s->pressIdentity==s->shares[row].line&&s->pressScope==s->scope;
        clear();auto result=DefSubclassProc(w,m,wp,lp);
        if(execute)SendMessageW(parent,WM_COMMAND,action,0);
        return result;
    }
    if(s&&(m==WM_CANCELMODE||m==WM_CAPTURECHANGED||m==WM_KILLFOCUS||m==WM_MOUSELEAVE||
        (m==WM_ENABLE&&!wp)||m==LB_RESETCONTENT))clear();
    if(m==WM_KEYDOWN && (wp==VK_F2||wp==VK_DELETE)&&chosen()>=0&&IsWindowEnabled(w)){
        if(!(lp&(1LL<<30)))SendMessageW(parent,WM_COMMAND,wp==VK_F2?TD_RENAME:TD_REMOVE,0);
        return 0;
    }
    if(m==WM_NCDESTROY)RemoveWindowSubclass(w,folderKeys,id);
    return DefSubclassProc(w,m,wp,lp);
}
void drawFolder(HWND h,State& s,const DRAWITEMSTRUCT& d){
    if(!s.look.hc&&!s.look.noHardware&&d.itemID<s.shares.size())try{
        if(!s.look.surface)s.look.surface=std::make_unique<DriveSurface>();
        auto& item=s.shares[d.itemID];
        s.look.surface->fileRow(h,d,s.look.c,item.name,item.path);return;
    }catch(...){s.look.surface.reset();s.look.noHardware=true;}
    HDC dc=d.hDC;int saved=SaveDC(dc);const RECT r=d.rcItem;auto px=[&](int n){return MulDiv(n,GetDpiForWindow(h),96);};
    bool sel=d.itemState&ODS_SELECTED,hc=s.look.hc;auto c=s.look.c;
    COLORREF bg=hc?GetSysColor(sel?COLOR_HIGHLIGHT:COLOR_WINDOW):Look::rgb(sel?c.tint:c.panel);
    COLORREF ink=hc?GetSysColor(sel?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT):Look::rgb(c.ink);
    auto brush=CreateSolidBrush(bg);FillRect(dc,&r,brush);DeleteObject(brush);
    if(d.itemID<s.shares.size()){
        const auto& item=s.shares[d.itemID];SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ink);
        auto pen=CreatePen(PS_SOLID,std::max(1,px(1)),ink);SelectObject(dc,pen);SelectObject(dc,GetStockObject(NULL_BRUSH));
        auto dip=[&](int n){return float(n)*96/GetDpiForWindow(h);};
        float wd=dip(r.right-r.left),ht=dip(r.bottom-r.top);bool stack=DriveSurface::stackActions(wd);
        auto asRect=[&](visual::Rect q){return RECT{r.left+px(int(q.left)),r.top+px(int(q.top)),r.left+px(int(q.right)),r.top+px(int(q.bottom))};};
        RECT rename=asRect(DriveSurface::renameBox(wd,ht)),stop=asRect(DriveSurface::stopBox(wd,ht));
        int x=r.left+px(12),y=stack?r.top+px(21):(r.top+r.bottom)/2-px(7);
        POINT glyph[]={{x,y},{x+px(7),y},{x+px(10),y+px(3)},{x+px(19),y+px(3)},{x+px(19),y+px(14)},{x,y+px(14)},{x,y}};
        Polyline(dc,glyph,7);RECT name{r.left+px(44),r.top+px(4),stack?r.right-px(12):rename.left-px(8),r.top+px(29)};
        if(s.look.heading)SelectObject(dc,s.look.heading);
        DrawTextW(dc,item.name.c_str(),-1,&name,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        if(s.look.body)SelectObject(dc,s.look.body);
        SetTextColor(dc,hc?ink:Look::rgb(c.muted));
        RECT path{name.left,r.top+px(27),name.right,stack?rename.top-px(2):r.bottom-px(4)};
        DrawTextW(dc,item.path.c_str(),-1,&path,DT_SINGLELINE|DT_VCENTER|DT_PATH_ELLIPSIS|DT_NOPREFIX);
        auto action=[&](RECT q,const wchar_t* label,bool danger){
            SetDCBrushColor(dc,hc?GetSysColor(COLOR_BTNFACE):Look::rgb(c.bg));SelectObject(dc,GetStockObject(DC_BRUSH));
            SetDCPenColor(dc,hc?GetSysColor(COLOR_WINDOWTEXT):Look::rgb(c.line));SelectObject(dc,GetStockObject(DC_PEN));
            RoundRect(dc,q.left,q.top,q.right,q.bottom,px(8),px(8));
            SetTextColor(dc,hc?GetSysColor(COLOR_BTNTEXT):Look::rgb(danger?c.bad:c.ink));
            DrawTextW(dc,label,-1,&q,DT_SINGLELINE|DT_VCENTER|DT_CENTER|DT_NOPREFIX);
        };
        action(rename,ui::share::rename.get(),false);action(stop,ui::share::stop.get(),true);
        if(d.itemState&ODS_FOCUS && desktopFocusCue(d.hwndItem,d.itemState,hc))DrawFocusRect(dc,&r);
        SetDCPenColor(dc,hc?ink:Look::rgb(c.line));SelectObject(dc,GetStockObject(DC_PEN));
        MoveToEx(dc,r.left+px(4),r.bottom-1,nullptr);LineTo(dc,r.right-px(4),r.bottom-1);RestoreDC(dc,saved);DeleteObject(pen);return;
    }
    RestoreDC(dc,saved);
}
// Inline editor owns only a draft. Publishing/rename still passes the existing
// LocalAPI permission, identity, canonical record and duplicate-name checks.
void closeDraft(HWND h,State& s,bool restoreFocus=true){
    if(!s.draft)return;
    int action=s.draft->action;
    s.draft.reset();layout(h,s);busy(h,bool(s.job));
    if(restoreFocus)SendMessageW(GetAncestor(h,GA_ROOT),TN_DRIVE_REMEASURE,0,0);
    if(restoreFocus&&!s.fixture&&s.pageVisible)PostMessageW(h,TN_DRIVE_CHECK,0,0);
    if(restoreFocus)SetFocus(GetDlgItem(h,action==TD_RENAME?TD_LIST:TD_SHARE));
}
const wchar_t* sharePermissionHint(){
    return tr(L"谁可查看或修改由网络管理员设置，本机无法列出完整名单。",L"Your network administrator sets who can view or edit. This PC cannot show the complete list.");
}
void openDraft(HWND h,State& s,State::Draft draft){
    s.draft=std::move(draft);
    bool rename=s.draft->action==TD_RENAME;
    set(h,TD_FORM_TITLE,rename?tr(L"重命名共享",L"Rename share"):tr(L"添加共享文件夹",L"Add shared folder"));
    set(h,TD_PATH,s.draft->path.c_str());set(h,TD_LABEL,tr(L"共享名称",L"Share name"));
    set(h,TD_NAME,s.draft->name.c_str());
    set(h,TD_EDITOR_HINT,sharePermissionHint());
    set(h,TD_CONFIRM_EDIT,rename?tr(L"保存",L"Save"):tr(L"开始共享",L"Start sharing"));
    set(h,TD_CANCEL_EDIT,tr(L"取消",L"Cancel"));
    layout(h,s);busy(h,false);
    SendMessageW(GetAncestor(h,GA_ROOT),TN_DRIVE_REMEASURE,TD_NAME,0);
    SetFocus(GetDlgItem(h,TD_NAME));SendDlgItemMessageW(h,TD_NAME,EM_SETSEL,0,-1);
}
LRESULT CALLBACK draftKeys(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    if(m==WM_KEYDOWN&&(wp==VK_RETURN||wp==VK_ESCAPE)){
        if(!(lp&(1LL<<30)))SendMessageW(GetParent(w),WM_COMMAND,wp==VK_RETURN?TD_CONFIRM_EDIT:TD_CANCEL_EDIT,0);
        return 0;
    }
    if(m==WM_CHAR&&wp==1){SendMessageW(w,EM_SETSEL,0,-1);return 0;}
    if(m==WM_CHAR&&(wp==13||wp==27))return 0;
    if(m==WM_GETDLGCODE&&(wp==VK_RETURN||wp==VK_ESCAPE))return DefSubclassProc(w,m,wp,lp)|DLGC_WANTMESSAGE;
    if(m==WM_NCDESTROY)RemoveWindowSubclass(w,draftKeys,id);
    return DefSubclassProc(w,m,wp,lp);
}
INT_PTR CALLBACK dialog(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto *s = (State *)GetWindowLongPtrW(h, DWLP_USER);
    try {
        if(m==WM_MEASUREITEM && wp==TD_LIST){((MEASUREITEMSTRUCT*)lp)->itemHeight=MulDiv(57,GetDpiForWindow(h),96);return TRUE;}
        if(m==WM_DRAWITEM && wp==TD_LIST && s){drawFolder(h,*s,*(DRAWITEMSTRUCT*)lp);return TRUE;}
        if (m == WM_INITDIALOG) {
            s = (State *)lp;
            SetWindowLongPtrW(h, DWLP_USER, lp);
            if (!s->resources)
                s->resources = GetModuleHandleW(nullptr);
            set(h,TD_TITLE,ui::share::folders.get());
            set(h,TD_RAIL_CAP,tr(L"共享空间",L"SHARING"));
            set(h,TD_KICKER,tr(L"共享空间   /   TAILDRIVE",L"WORKSPACE   /   TAILDRIVE"));
            set(h,TD_PRODUCT,L"Taildrive");set(h,TD_SETUP_NOTE,ui::share::setupNote.get());
            if (chinese) {
                SetWindowTextW(h, L"TailNova · 共享文件夹");
                for (auto [id, txt] : {std::pair<int, const wchar_t *>{TD_OWN, L"本机共享目录"},
                                       {TD_TITLE, ui::share::folders.get()},
                                       {TD_HINT, L"只有你主动选择的目录才会出现在这里。"},
                                       {TD_EMPTY, L"尚未共享任何文件夹"},
                                       {TD_SHARE, L"选择文件夹…"},
                                       {TD_RENAME, L"重命名"},
                                       {TD_REMOVE, L"停止共享"},
                                       {TD_INTRO, L"首次设置"},
                                       {TD_CONSOLE,ui::share::policyUrl},
                                       {IDCANCEL, L"关闭"}})
                    set(h, id, txt);
            }
            for(auto [id, label]: {std::pair<int,ui::Label>{TD_SHARE,ui::share::add},{TD_COPY_WEBDAV,ui::share::copyWebdav},
                {TD_RENAME,ui::share::rename},{TD_REMOVE,ui::share::stop},{TD_INTRO,ui::share::firstRun}})set(h,id,label.get());
            set(h,TD_CONSOLE,ui::share::policyUrl);set(h,TD_NET_HINT,ui::share::webdavLabel.get());set(h,TD_WEBDAV_URL,ui::share::webdavAddress);set(h,TD_EMPTY,ui::share::noFolders.get());
            set(h,TD_HINT,(wstring(ui::share::stopHint.get())+L"  ·  F2 / Del").c_str());
            createPolicyEditor(h);set(h,TD_POLICY,policyText().c_str());
            if(!s->capsKnown)set(h,TD_MESSAGE,ui::share::checking.get());
            SetWindowSubclass(GetDlgItem(h,TD_LIST),folderKeys,1,0);
            SetWindowSubclass(GetDlgItem(h,TD_POLICY),policyKeys,1,0);
            SetWindowSubclass(GetDlgItem(h,TD_WEBDAV_URL),policyKeys,1,0);
            SetWindowSubclass(GetDlgItem(h,TD_PATH),policyKeys,1,0);
            SetWindowSubclass(GetDlgItem(h,TD_NAME),draftKeys,2,0);
            SendDlgItemMessageW(h,TD_NAME,EM_SETLIMITTEXT,128,0);
            RECT rc;
            GetClientRect(h, &rc);
            s->size = {rc.right, rc.bottom};
            GetWindowRect(h, &rc);
            s->outer = {rc.right - rc.left, rc.bottom - rc.top};
            s->look.apply(h);
            layout(h,*s);
            busy(h, false);
            // Parent sends TN_DRIVE_CHECK after making the page visible.
            return TRUE;
        }
        if (!s)
            return FALSE;
        if (m == WM_ERASEBKGND && !s->look.hc) {
            HDC dc=(HDC)wp;RECT pane{};GetClientRect(h,&pane);
            int saved=SaveDC(dc);SetDCBrushColor(dc,Look::rgb(s->look.c.bg));FillRect(dc,&pane,(HBRUSH)GetStockObject(DC_BRUSH));
            if(!IsRectEmpty(&s->card)){
                SelectObject(dc,GetStockObject(DC_BRUSH));SelectObject(dc,GetStockObject(DC_PEN));
                SetDCBrushColor(dc,Look::rgb(s->look.c.panel));SetDCPenColor(dc,Look::rgb(s->look.c.line));
                int radius=MulDiv(24,GetDpiForWindow(h),96);
                RoundRect(dc,s->card.left,s->card.top,s->card.right,s->card.bottom,radius,radius);
                for(auto slot:{s->addressSlot,s->nameSlot,s->pathSlot})if(!IsRectEmpty(&slot)){SetDCBrushColor(dc,Look::rgb(s->look.c.bg));
                    int radius=MulDiv(18,GetDpiForWindow(h),96);
                    RoundRect(dc,slot.left,slot.top,slot.right,slot.bottom,radius,radius);
                }
            }
            RestoreDC(dc,saved);return TRUE;
        }
        if (m == WM_SIZE) {
            layout(h, *s);
            return TRUE;
        }
        if (m == WM_GETMINMAXINFO && s->outer.cx) {
            auto *v = (MINMAXINFO *)lp;
            RECT min{0,0,295,355}; MapDialogRect(h,&min);
            v->ptMinTrackSize = {min.right+s->outer.cx-s->size.cx,min.bottom+s->outer.cy-s->size.cy};
            return TRUE;
        }
#ifdef TN_RESIZE_TEST
        if(m==TN_DRIVE_FIXTURE_ROWS && s->fixture){
            s->shares.clear();SendDlgItemMessageW(h,TD_LIST,LB_RESETCONTENT,0,0);
            if(wp){s->scope="fixture";s->shares={{L"photos",L"photos  D:\\Media\\Photos",L"D:\\Media\\Photos"},
                              {L"projects",L"projects  D:\\Work\\Projects",L"D:\\Work\\Projects"}};
                for(auto& e:s->shares){auto visible=e.name+L"  "+e.path;SendDlgItemMessageW(h,TD_LIST,LB_ADDSTRING,0,(LPARAM)visible.c_str());}}
            layout(h,*s);return TRUE;
        }
        if(m==TN_DRIVE_FIXTURE_EDIT && s->fixture){
            s->scope="fixture";s->fixtureFolder=L"D:\\Media\\new folder";
            if(wp==1)SendMessageW(h,WM_COMMAND,TD_SHARE,0);
            else if(wp==2){SendDlgItemMessageW(h,TD_LIST,LB_SETCURSEL,0,0);SendMessageW(h,WM_COMMAND,TD_RENAME,0);}
            else SendMessageW(h,WM_COMMAND,TD_CANCEL_EDIT,0);
            return TRUE;
        }
        if(m==TN_DRIVE_FIXTURE_POLICY && s->fixture){
            s->capsKnown=true;s->mayAccess=bool(wp&1);s->mayShare=bool(wp&2);if(!s->mayShare)closeDraft(h,*s,false);if(lp)s->look.apply(h,lp==1?1:0);layout(h,*s);return TRUE;
        }
#endif
        if((m==WM_SHOWWINDOW||m==TN_DRIVE_VISIBILITY) && !s->fixture){
            if(m==TN_DRIVE_VISIBILITY)s->pageVisible=wp!=0;
            if(!wp){KillTimer(h,1);closeDraft(h,*s,false);}
            else if(s->pageVisible&&!s->workspace()&&!s->job)SetTimer(h,1,8000,nullptr);
            if(m==TN_DRIVE_VISIBILITY)return TRUE;
        }
        if(m==TN_DRIVE_CHECK || (m==WM_TIMER && wp==1)){
            if(m==WM_TIMER&&!IsWindowVisible(h)){KillTimer(h,1);return TRUE;}
            if(!s->fixture&&!s->job&&!s->draft&&
               (m==TN_DRIVE_CHECK||(!s->workspace()&&IsWindowVisible(h)&&GetForegroundWindow()==GetAncestor(h,GA_ROOT))))
                run(h,*s,TD_REFRESH);
            return TRUE;
        }
        if (m == TN_DRIVE_DONE && s->job && s->job->token==wp && s->job->done) {
            auto r = std::move(s->job);
            if (r->reading) {
                s->capsKnown = r->capsKnown;
                s->mayShare = r->share;
                s->mayAccess = r->access;
                set(h,TD_TITLE,ui::share::folders.get());
                s->shown = r->kind;
                s->scope = r->scope;
                set(h, TD_NET_HINT,
                    r->capsKnown && !r->access
                        ? tr(L"本机尚未开通共享访问。",
                             L"Shared folder access is not enabled on this PC.")
                        : tr(L"WebDAV 地址",L"WebDAV address"));
                if(!r->listed)r->shares.clear();
                if(s->shares!=r->shares){
                    int top=(int)SendDlgItemMessageW(h,TD_LIST,LB_GETTOPINDEX,0,0);
                    int selected=(int)SendDlgItemMessageW(h,TD_LIST,LB_GETCURSEL,0,0);
                    wstring selectedIdentity=selected>=0&&size_t(selected)<s->shares.size()?s->shares[selected].line:L"";
                    s->shares=std::move(r->shares);
                    SendDlgItemMessageW(h,TD_LIST,WM_SETREDRAW,FALSE,0);
                    SendDlgItemMessageW(h,TD_LIST,LB_RESETCONTENT,0,0);
                    for(auto& e:s->shares){auto visible=e.name+L"  "+e.path;SendDlgItemMessageW(h,TD_LIST,LB_ADDSTRING,0,(LPARAM)visible.c_str());}
                    auto same=std::find_if(s->shares.begin(),s->shares.end(),[&](const Share& share){return share.line==selectedIdentity;});
                    if(same!=s->shares.end())SendDlgItemMessageW(h,TD_LIST,LB_SETCURSEL,same-s->shares.begin(),0);
                    if(!s->shares.empty())SendDlgItemMessageW(h,TD_LIST,LB_SETTOPINDEX,std::min(top,int(s->shares.size())-1),0);
                    SendDlgItemMessageW(h,TD_LIST,WM_SETREDRAW,TRUE,0);
                    InvalidateRect(GetDlgItem(h,TD_LIST),nullptr,TRUE);
                }
            }
            busy(h, false);
            set(h,TD_COPY_WEBDAV,ui::share::copyWebdav.get());
            if (r->reading && !r->listed)
                set(h, TD_EMPTY,
                    r->capsKnown && !r->share
                        ? tr(L"这台电脑尚未开通文件夹共享", L"Folder sharing is not enabled on this computer")
                        : tr(L"无法读取我共享的文件夹", L"Could not load local shares"));
            else if (r->listed)
                set(h, TD_EMPTY, ui::share::noFolders.get());
            set(h, TD_MESSAGE, r->reading&&!s->capsKnown?ui::share::permissionsUnknown.get():r->note.c_str());
            layout(h,*s);
            if(!s->fixture&&s->pageVisible&&!s->workspace()&&IsWindowVisible(h))SetTimer(h,1,8000,nullptr);
            return TRUE;
        }
        if (m == WM_CLOSE || (m == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
            if (s->job) {
                MessageBeep(MB_ICONINFORMATION);
                return TRUE;
            }
            KillTimer(h, 1);
            if(s->draft)closeDraft(h,*s);
            else SetFocus(GetAncestor(h,GA_ROOT));
            return TRUE;
        }
        if (m == WM_SETTINGCHANGE || m == WM_THEMECHANGED)
            s->look.apply(h);
        if (m != WM_COMMAND)
            return s->look.paint(h, m, wp, lp);
        int commandId=LOWORD(wp),notification=HIWORD(wp);
        bool editControl=commandId==TD_NAME||commandId==TD_PATH||commandId==TD_WEBDAV_URL||commandId==TD_POLICY;
        bool actionControl=commandId==TD_SHARE||commandId==TD_CONFIRM_EDIT||commandId==TD_CANCEL_EDIT||commandId==TD_COPY_WEBDAV;
        if((editControl&&notification==EN_SETFOCUS)||(actionControl&&notification==BN_SETFOCUS)||(commandId==TD_LIST&&notification==LBN_SETFOCUS)){
            SendMessageW(GetAncestor(h,GA_ROOT),TN_DRIVE_REMEASURE,commandId,0);return TRUE;
        }
        if((editControl&&notification)||(actionControl&&notification!=BN_CLICKED))return FALSE;
        if (LOWORD(wp) == TD_CONSOLE) {
            if ((INT_PTR)ShellExecuteW(h, L"open", ui::share::policyUrl, nullptr, nullptr, SW_SHOWNORMAL) <= 32)
                set(h, TD_MESSAGE, (wstring(tr(L"请在浏览器打开：", L"Open in your browser: ")) + ui::share::policyUrl).c_str());
            return TRUE;
        }
        if (s->job)
            return FALSE;
        int id = LOWORD(wp);
        int idx = (int)SendDlgItemMessageW(h, TD_LIST, LB_GETCURSEL, 0, 0);
        wstring old = idx >= 0 && idx < (int)s->shares.size() ? s->shares[idx].name : L"";
        if (id == TD_LIST && HIWORD(wp) == LBN_SELCHANGE) {
            busy(h, false);
            return TRUE;
        }
        const bool localAction=id==TD_SHARE||id==TD_RENAME||id==TD_REMOVE;
        const bool remoteAction=id==TD_COPY_WEBDAV;
        if((localAction&&(!s->capsKnown||!s->mayShare))||(remoteAction&&(!s->capsKnown||!s->mayAccess))){
            set(h,TD_MESSAGE,denied(localAction).c_str());return TRUE;
        }
        if(remoteAction){
            s->copyText(h,ui::share::webdavAddress);
            set(h,TD_MESSAGE,ui::share::webdavCopied.get());
            set(h,TD_COPY_WEBDAV,tr(L"已复制",L"Copied"));
            return TRUE;
        }
        if (id == TD_REFRESH) {
            if(!s->draft)run(h, *s, id);
            return TRUE;
        }
        if(id==TD_CANCEL_EDIT){closeDraft(h,*s);return TRUE;}
        if(id==TD_CONFIRM_EDIT){
            if(!s->draft)return TRUE;
            if(!s->capsKnown||!s->mayShare||s->scope.empty()||s->scope!=s->draft->scope||s->shown!=s->draft->backend){
                closeDraft(h,*s);fail(tr(L"连接或权限已变化，请刷新。",L"Connection or permissions changed. Refresh first."));
            }
            wchar_t name[130]{};GetDlgItemTextW(h,TD_NAME,name,130);
            if(!goodName(name)){
                set(h,TD_EDITOR_HINT,(wstring(tr(L"请输入小写英文名称，可含数字、空格、下划线和括号。",L"Use lowercase letters, digits, spaces, underscores or parentheses."))+L"\n"+sharePermissionHint()).c_str());
                layout(h,*s);SetFocus(GetDlgItem(h,TD_NAME));return TRUE;
            }
            auto draft=*s->draft;
            if(draft.action==TD_RENAME&&draft.old==name){closeDraft(h,*s);return TRUE;}
            closeDraft(h,*s,false);
            run(h,*s,draft.action,draft.old,name,draft.path,draft.identity);return TRUE;
        }
        if(id==TD_SHARE||id==TD_RENAME||id==TD_REMOVE){
            if(s->draft)return TRUE;
            if(s->scope.empty())fail(tr(L"连接尚未就绪，请刷新。",L"Connection is not ready. Refresh first."));
            const auto observed=s->scope;const auto backend=s->shown;
            if(id==TD_SHARE){
                wstring path;
                try{
#ifdef TN_RESIZE_TEST
                    if(s->fixture&&!s->fixtureFolder.empty())path=s->fixtureFolder;
                    else if(s->fixture&&!GetEnvironmentVariableW(L"TN_TEST_SHELL_PICKER",nullptr,0))return TRUE;
                    else
#endif
                    path=localFolder(h);
                }catch(const Error&){fail(tr(L"Windows 未能打开系统文件夹选择器。",L"Windows could not open its folder picker."));}
                if(path.empty())return TRUE;
                if(s->job||!s->capsKnown||!s->mayShare||s->scope!=observed||s->shown!=backend)
                    fail(tr(L"连接或权限已变化，请刷新。",L"Connection or permissions changed. Refresh first."));
                openDraft(h,*s,{TD_SHARE,L"",guessName(path),path,L"",observed,backend});
                return TRUE;
            }
            if(old.empty()||idx<0||size_t(idx)>=s->shares.size())fail(tr(L"请先选择共享文件夹。",L"Select a local share first."));
            const auto item=s->shares[idx];
            if(id==TD_RENAME)openDraft(h,*s,{TD_RENAME,item.name,item.name,item.path,item.line,observed,backend});
            else run(h,*s,id,item.name,L"",L"",item.line);
            return TRUE;
        }
    } catch (const wstring &e) {
        set(h, TD_MESSAGE, e.c_str());
    } catch (...) {
        set(h, TD_MESSAGE, tr(L"操作未完成。", L"Operation did not complete."));
    }
    return FALSE;
}
} // namespace
#ifdef TN_RESIZE_TEST
#define require(test) do{if(!(test)){std::fprintf(stderr,"Taildrive fixture failed at line %d: %s\n",__LINE__,#test);::tn::require(false);}}while(0)
void testTaildriveManager(const wstring &fixture) {
    // Share and access are separate. A feature on a peer, a missing cap map or
    // the mere existence of a login must not grant access to shared folders.
    for (int mask = 0; mask < 8; ++mask) {
        Network net;
        net.driveCapsKnown = bool(mask & 4);
        net.driveShare = bool(mask & 2);
        net.driveAccess = bool(mask & 1);
        for (bool publish : {false, true}) {
            bool allowed = false;
            try {
                requireDrive(net, publish);
                allowed = true;
            } catch (const wstring &) {
            }
            require(allowed == (net.driveCapsKnown && (publish ? net.driveShare : net.driveAccess)));
        }
    }
    require(goodName(L"docs 2026") && !goodName(L"docs/file") && !goodName(L" wrong"));
    auto v=parseDriveShares(R"([{"name":"sets 2","path":"C:\\Data","who":"user"}])");
    require(v.size()==1&&v[0].name=="sets 2"&&v[0].path=="C:\\Data"&&v[0].who=="user");
    require(parseDriveShares("null").empty());
    require(statusNotification(R"({"PeersRemoved":["n1"],"OutgoingFiles":[]})"));
    require(!sessionNotification(R"({"PeersRemoved":["n1"],"OutgoingFiles":[]})"));
    require(sessionNotification(R"({"SessionID":"session","OutgoingFiles":[]})"));
    require(!statusNotification(R"({"OutgoingFiles":[],"State":null})"));

    require(driveJsonString("C:\\資料")=="\"C:\\\\資料\"");
    wchar_t exe[32768];
    require(GetModuleFileNameW(nullptr, exe, 32768) > 0);
    wstring file = exe;
    file.resize(file.find_last_of(L"\\/") + 1);
    file += L"TailNova.exe";
    auto module = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
    require(module);
    Finally free{[&] { FreeLibrary(module); }};
    HWND fixtureHost=CreateWindowW(L"STATIC",L"Fixture",WS_OVERLAPPEDWINDOW,0,0,960,720,nullptr,nullptr,nullptr,nullptr);
    require(fixtureHost);Finally releaseHost{[&]{DestroyWindow(fixtureHost);}};ShowWindow(fixtureHost,SW_SHOWNOACTIVATE);
    State s;
    s.fixture = true;
    static wstring copiedWebdav;
    copiedWebdav.clear();
    s.copyText=[](HWND,const wstring& text){copiedWebdav=text;};
    s.resources = (HINSTANCE)module;
    HWND h = CreateDialogParamW(module, MAKEINTRESOURCEW(TD_DIALOG), fixtureHost, dialog, (LPARAM)&s);
    require(h);
    Finally finish{[&] { DestroyWindow(h); }};
    HWND policy=GetDlgItem(h,TD_POLICY);
    require(GetDlgItem(h,TD_CONSOLE) && policy);
    auto childShown=[&](int id){return (GetWindowLongPtrW(GetDlgItem(h,id),GWL_STYLE)&WS_VISIBLE)!=0;};
    auto noGuide=[&]{require(!childShown(TD_POLICY)&&!childShown(TD_SETUP_NOTE)&&!childShown(TD_CONSOLE)&&!GetPropW(h,L"TailNova.SetupOnly"));};
    auto notice=[&]{wchar_t b[256]{};GetDlgItemTextW(h,TD_MESSAGE,b,256);return wstring(b);};
    // Exercise actual completion and layout messages without a live backend.
    noGuide();require(childShown(TD_MESSAGE)&&!childShown(TD_SHARE)&&notice()==ui::share::checking.get());
    UINT_PTR testToken=1000;
    auto complete=[&](bool known,bool publish,bool access){
        s.job=std::make_shared<Result>();s.job->token=++testToken;s.job->reading=true;s.job->capsKnown=known;
        s.job->share=publish;s.job->access=access;s.job->listed=known&&publish;s.job->done=true;
        SendMessageW(h,TN_DRIVE_DONE,s.job->token-1,0);require(bool(s.job));
        SendMessageW(h,TN_DRIVE_DONE,s.job->token,0);require(!s.job);
    };
    complete(true,true,true);noGuide();require(childShown(TD_SHARE));
    for(int pass=0;pass<3;++pass){
        SendMessageW(h,WM_SIZE,0,0);noGuide();complete(true,true,true);noGuide();
    }
    complete(false,false,false);noGuide();require(childShown(TD_MESSAGE)&&!childShown(TD_SHARE)&&notice()==ui::share::permissionsUnknown.get());
    complete(true,false,false);require(childShown(TD_POLICY)&&childShown(TD_CONSOLE)&&GetPropW(h,L"TailNova.SetupOnly"));
    ValidateRect(h,nullptr);layout(h,s);RECT dirty{};require(!GetUpdateRect(h,&dirty,FALSE));
    complete(true,true,true);noGuide();require(childShown(TD_SHARE));
    wchar_t txt[4096]{},cls[32]{};GetWindowTextW(policy,txt,4096);GetClassNameW(policy,cls,32);
    auto style=GetWindowLongPtrW(policy,GWL_STYLE);
    require(isPolicyRich(policy) && (style&ES_READONLY) && (style&ES_MULTILINE) &&
            (style&WS_TABSTOP));
    auto canon=[](wstring v){v.erase(std::remove(v.begin(),v.end(),L'\r'),v.end());return v;};
    require(canon(policyText())==canon(txt));
    auto checkColors=[&](bool dark){
        s.look.apply(h,dark?1:0);const auto text=tutorial::document();
        auto normal=s.look.hc?GetSysColor(COLOR_WINDOWTEXT):Look::rgb(s.look.c.ink);
        auto colorAt=[&](LONG offset){CHARRANGE span{offset,offset+1};SendMessageW(policy,EM_EXSETSEL,0,(LPARAM)&span);
            CHARFORMAT2W f{};f.cbSize=sizeof f;SendMessageW(policy,EM_GETCHARFORMAT,SCF_SELECTION,(LPARAM)&f);return f.crTextColor;};
        auto token=text.find("\"rw\"");require(token!=text.npos&&colorAt((LONG)token)==normal);
    };
    checkColors(false);checkColors(true);s.look.apply(h);SendMessageW(policy,EM_SETSEL,0,0);
    s.capsKnown=true;s.mayShare=s.mayAccess=false;layout(h,s);
    for (int id : {TD_SHARE, TD_COPY_WEBDAV}) {
        SendMessageW(h, WM_COMMAND, id, 0);
        wchar_t text[256]{};
        GetDlgItemTextW(h, TD_MESSAGE, text, 256);
        require(wstring(text) == denied(id == TD_SHARE) && !s.job && copiedWebdav.empty());
    }
    s.capsKnown=s.mayShare=s.mayAccess=true;layout(h,s);
    require(GetDlgItem(h, TD_SHARE) && GetDlgItem(h, TD_COPY_WEBDAV) && GetDlgItem(h, TD_LIST) && s.size.cx > 0);
    if (GetEnvironmentVariableW(L"TN_TEST_SHELL_PICKER", nullptr, 0)) {
        // Capture the real controls before interacting, without switching desktops.
        SetDlgItemTextW(h, TD_MESSAGE,
                        tr(L"自带内核 · 0 个我共享的文件夹", L"Bundled core · 0 local shares"));
        for (int view : {0,1,2}) {
            int mode = view == 1 ? 1 : 0;
            if (view == 2) {
                // The production root owns the scrollbar. Resize its viewport as well as the child page.
    SetWindowPos(fixtureHost,nullptr,0,0,380,270,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    MINMAXINFO bounds{}; SendMessageW(h,WM_GETMINMAXINFO,0,(LPARAM)&bounds);
                SetWindowPos(h,nullptr,0,0,bounds.ptMinTrackSize.x,bounds.ptMinTrackSize.y,SWP_NOMOVE|SWP_NOZORDER);
            }
            s.look.apply(h, mode);
            require(s.look.hc || (s.look.c.bg == (mode ? visual::night.bg : visual::day.bg) && s.look.c.button == (mode ? visual::night.button : visual::day.button)));
            ShowWindow(h, SW_SHOWNOACTIVATE);
            UpdateWindow(h);
            RECT rc{};
            GetClientRect(h, &rc);
            auto screen = GetDC(h);
            auto dc = CreateCompatibleDC(screen);
            auto bitmap = CreateCompatibleBitmap(screen, rc.right, rc.bottom);
            require(dc && bitmap);
            auto prev = SelectObject(dc, bitmap);
            require(PrintWindow(h, dc, PW_CLIENTONLY));
            // Confirm the navigation is actually drawn, not just geometrically visible.
            if(!s.look.hc) {
                RECT nav{};GetWindowRect(GetDlgItem(h,TD_COPY_WEBDAV),&nav);
                MapWindowPoints(HWND_DESKTOP,h,(POINT*)&nav,2);
                unsigned inkPixels=0;
                for(int y=nav.top+3;y<nav.bottom-3;++y)for(int x=nav.left+3;x<nav.right-3;++x){
                    auto value=GetPixel(dc,x,y);
                    if(value!=CLR_INVALID && (mode?GetRValue(value)>155:GetRValue(value)<95))++inkPixels;
                }
                require(inkPixels>45);
            }
            SelectObject(dc, prev);
            DeleteDC(dc);
            ReleaseDC(h, screen);
            Payload png;
            png.bitmap = {bitmap, [](void *p) { DeleteObject(p); }};
            encodeImage(png);
            Handle file(CreateFileW((fixture + (view == 2 ? L"\\taildrive-compact.png" : mode ? L"\\taildrive-dark.png" : L"\\taildrive-light.png")).c_str(), GENERIC_WRITE, 0, nullptr,
                                    CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
            require(file);
            writeAll(file, png.png.data(), png.png.size());
        }
        s.look.apply(h);
    }
    require(!childShown(TD_NAME) && !IsWindowEnabled(GetDlgItem(h, TD_REMOVE)));
    require(guessName(L"D:\\OTHER\\BT") == L"bt" && guessName(L"C:\\中文").empty());
    // Drive the real parent button and the actual Shell picker. Cancel, so neither
    // the fixture nor the user's account can publish a folder or change any drive.
    if (GetEnvironmentVariableW(L"TN_TEST_SHELL_PICKER", nullptr, 0)) {
        struct Watch {
            HWND owner;
            bool saw = false;
            DWORD start;
        };
        Watch watch{h, false, GetTickCount()};
        SetPropW(h, L"TailNova.PickerTest", (HANDLE)&watch);
        auto timer = SetTimer(h, 55, 60, [](HWND owner, UINT, UINT_PTR, DWORD now) {
            auto *w = (Watch *)GetPropW(owner, L"TailNova.PickerTest");
            EnumThreadWindows(
                GetCurrentThreadId(),
                [](HWND d, LPARAM arg) -> BOOL {
                    auto *w = (Watch *)arg;
                    if (GetWindow(d,GW_OWNER)!=w->owner && GetWindow(d,GW_OWNER)!=GetAncestor(w->owner,GA_ROOT))
                        return TRUE;
                    wchar_t title[180]{};
                    GetWindowTextW(d, title, 180);
                    if (wstring(title) == tr(L"选择要共享的本机目录", L"Choose a local folder to share")) {
                        w->saw = true;
                        PostMessageW(d, WM_COMMAND, IDCANCEL, 0);
                    } else if (GetTickCount() - w->start > 6000)
                        PostMessageW(d, WM_CLOSE, 0, 0);
                    return TRUE;
                },
                (LPARAM)w);
            (void)now;
        });
        require(timer);
        s.scope="fixture";SendDlgItemMessageW(h, TD_SHARE, BM_CLICK, 0, 0);
        KillTimer(h, timer);
        RemovePropW(h, L"TailNova.PickerTest");
        require(watch.saw && !s.job);
    }
    // Inline add is the original page, with address and list retained.
    s.scope="fixture";s.fixtureFolder=L"D:\\OTHER\\BT";
    SendMessageW(h,WM_COMMAND,TD_SHARE,0);
    require(s.draft&&s.draft->action==TD_SHARE&&childShown(TD_NAME)&&childShown(TD_WEBDAV_URL));
    require(GetParent(GetDlgItem(h,TD_NAME))==h&&!s.job&&!GetPropW(h,L"TailNova.FormMin"));
    require(IsWindowEnabled(GetDlgItem(h,TD_COPY_WEBDAV)));
    SendMessageW(h,WM_COMMAND,TD_COPY_WEBDAV,0);
    require(copiedWebdav==ui::share::webdavAddress&&s.draft&&!s.job);
    wchar_t value[130]{};GetDlgItemTextW(h,TD_NAME,value,130);require(wstring(value)==L"bt");
    SetDlgItemTextW(h,TD_NAME,L"D:\\OTHER\\BT");
    SendMessageW(h,WM_COMMAND,TD_CONFIRM_EDIT,0);require(s.draft&&!s.job);
    SendMessageW(GetDlgItem(h,TD_NAME),WM_KEYDOWN,VK_ESCAPE,0);require(!s.draft&&!s.job&&!childShown(TD_NAME));
    SendMessageW(h,WM_COMMAND,TD_SHARE,0);SetDlgItemTextW(h,TD_NAME,L"sample");
    s.scope="changed";SendMessageW(h,WM_COMMAND,TD_CONFIRM_EDIT,0);require(!s.draft&&!s.job);
    s.scope="fixture";SendMessageW(h,WM_COMMAND,TD_SHARE,0);SetDlgItemTextW(h,TD_NAME,L"sample");
    SendMessageW(GetDlgItem(h,TD_NAME),WM_KEYDOWN,VK_RETURN,0);
    require(!s.draft&&s.job&&s.fixtureAction==TD_SHARE&&s.fixtureName==L"sample"&&s.fixturePath==L"D:\\OTHER\\BT");
    s.job.reset();busy(h,false);
    SendMessageW(h,TN_DRIVE_FIXTURE_ROWS,TRUE,0);SendMessageW(h,TN_DRIVE_FIXTURE_EDIT,2,0);
    require(s.draft&&s.draft->action==TD_RENAME&&childShown(TD_LIST)&&childShown(TD_WEBDAV_URL));
    SetDlgItemTextW(h,TD_NAME,L"renamed");SendMessageW(h,WM_COMMAND,TD_CONFIRM_EDIT,0);
    require(!s.draft&&s.job&&s.fixtureAction==TD_RENAME&&s.fixtureOld==s.shares[0].name&&s.fixtureRow==s.shares[0].line&&s.fixtureName==L"renamed");
    s.job.reset();busy(h,false);SendMessageW(h,TN_DRIVE_FIXTURE_ROWS,FALSE,0);
    // Confirm the production editor consumes input in the current top-level
    // window. This probes the form only; it never invokes the sharing backend.
    ShowWindow(h,SW_SHOWNOACTIVATE);
    s.capsKnown=true;s.mayShare=s.mayAccess=false;layout(h,s);
    const auto content=policyText();
    // Check the native hit map for two lines and select that exact range without
    // grabbing the user's physical pointer (RichEdit polls it during a drag).
    SetFocus(policy);SendMessageW(policy,EM_SETSEL,0,0);SendMessageW(policy,EM_SCROLLCARET,0,0);
    POINT scrollTop{};SendMessageW(policy,EM_SETSCROLLPOS,0,(LPARAM)&scrollTop);
    auto charAt=[&](LONG pos){POINTL p{};SendMessageW(policy,EM_POSFROMCHAR,(WPARAM)&p,pos);
        return (LONG)SendMessageW(policy,EM_CHARFROMPOS,0,(LPARAM)&p);};
    CHARRANGE sample{charAt(0),charAt(24)};require(sample.cpMin==0 && sample.cpMax>=20);
    SendMessageW(policy,EM_EXSETSEL,0,(LPARAM)&sample);
    DWORD lo=0,hi=0;SendMessageW(policy,EM_GETSEL,(WPARAM)&lo,(LPARAM)&hi);require(lo==0 && hi>=20);
    SendMessageW(policy,WM_CHAR,1,0);
    SendMessageW(policy,EM_GETSEL,(WPARAM)&lo,(LPARAM)&hi);require(lo==0 && hi==tutorial::document().size());
    SendMessageW(policy,WM_CHAR,L'x',0);GetWindowTextW(policy,txt,4096);require(canon(content)==canon(txt));
    SendMessageW(policy,EM_SETSEL,0,0);
    s.mayShare=s.mayAccess=true;layout(h,s);
    if (GetEnvironmentVariableW(L"TN_TEST_TAILDRIVE_READONLY", nullptr, 0)) {
        // Exercise the actual read-only refresh path against an explicitly opted-in
        // local daemon; never copy to the system clipboard or change a share.
        auto current = driveState(activeBackend());
        SendMessageW(h,WM_COMMAND,TD_REFRESH,0);
        require(bool(s.job));
        auto deadline = GetTickCount64() + 20000;
        while (!s.job->done && GetTickCount64() < deadline)
            Sleep(25);
        require(s.job->done && s.job->scope == current.identity);
        SendMessageW(h,TN_DRIVE_DONE,s.job->token,0);
        require(!s.job);
        if (current.driveCapsKnown && !current.driveShare) {
            wchar_t text[200]{};
            GetDlgItemTextW(h, TD_EMPTY, text, 200);
            require(wstring(text) == tr(L"这台电脑尚未开通文件夹共享", L"Folder sharing is not enabled on this computer"));
        }
        if (current.driveCapsKnown && !current.driveAccess) {
            wchar_t text[200]{};
            GetDlgItemTextW(h, TD_NET_HINT, text, 200);
            require(wstring(text) == tr(L"本机尚未开通共享访问。", L"Shared folder access is not enabled on this PC."));
        }
    }
    s.capsKnown=s.mayShare=s.mayAccess=true;layout(h,s);
    auto visible=[&](int id){return (GetWindowLongPtrW(GetDlgItem(h,id),GWL_STYLE)&WS_VISIBLE)!=0;};
    require(visible(TD_COPY_WEBDAV)&&visible(TD_WEBDAV_URL)&&visible(TD_SHARE)&&(visible(TD_EMPTY)||visible(TD_LIST)));
    HWND address=GetDlgItem(h,TD_WEBDAV_URL);
    require((GetWindowLongPtrW(address,GWL_STYLE)&(ES_READONLY|WS_TABSTOP))==(ES_READONLY|WS_TABSTOP));
    wchar_t url[80]{};GetWindowTextW(address,url,80);require(wstring(url)==L"http://100.100.100.100:8080/");
    SendMessageW(address,WM_CHAR,L'x',0);GetWindowTextW(address,url,80);require(wstring(url)==ui::share::webdavAddress);
    SendMessageW(h,WM_COMMAND,TD_COPY_WEBDAV,0);
    require(copiedWebdav==ui::share::webdavAddress&&!s.job&&notice()==ui::share::webdavCopied.get());
    auto measure=[&](int id){RECT r{};GetWindowRect(GetDlgItem(h,id),&r);return r;};
    RECT field=measure(TD_WEBDAV_URL),button=measure(TD_COPY_WEBDAV),message=measure(TD_MESSAGE);
    require((field.bottom<=button.top||field.right<=button.left)&&button.bottom<=message.top);
    // Real owner-drawn row hit targets dispatch an immediate, isolated stop
    // operation with the canonical record. No second form, shell or backend.
    SendMessageW(h,TN_DRIVE_FIXTURE_ROWS,TRUE,0);
    HWND rows=GetDlgItem(h,TD_LIST);SendMessageW(rows,LB_SETCURSEL,0,0);
    RECT item{};require(SendMessageW(rows,LB_GETITEMRECT,0,(LPARAM)&item)!=LB_ERR);
    int rowDpi=GetDpiForWindow(rows);auto dip=[&](int n){return float(n)*96/rowDpi;};
    auto stopAction=DriveSurface::stopBox(dip(item.right-item.left),dip(item.bottom-item.top));
    int sx=item.left+int((stopAction.left+stopAction.right)*rowDpi/192),sy=item.top+int((stopAction.top+stopAction.bottom)*rowDpi/192);
    require(folderActionAt(rows,{sx,sy},0)==TD_REMOVE);
    // Releasing over the stop action without its matching press must not
    // remove anything, and dragging there from the name lane must not either.
    SendMessageW(rows,WM_LBUTTONUP,0,MAKELPARAM(sx,sy));require(!s.job);
    SendMessageW(rows,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(item.left+10,item.top+10));
    SendMessageW(rows,WM_LBUTTONUP,0,MAKELPARAM(sx,sy));require(!s.job);
    SendMessageW(rows,WM_KEYDOWN,VK_DELETE,1LL<<30);require(!s.job);
    SendMessageW(rows,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(sx,sy));
    SendMessageW(rows,WM_LBUTTONUP,0,MAKELPARAM(sx,sy));
    require(s.job&&s.fixtureAction==TD_REMOVE&&s.fixtureOld==s.shares[0].name&&s.fixtureRow==s.shares[0].line);
    require(!s.draft&&!IsWindowEnabled(rows)&&!IsWindowEnabled(GetDlgItem(h,TD_SHARE)));
    auto pending=s.job;SendMessageW(h,WM_COMMAND,TD_REMOVE,0);require(s.job==pending);
    s.job.reset();busy(h,false);SendMessageW(h,TN_DRIVE_FIXTURE_ROWS,FALSE,0);
    auto root=GetAncestor(h,GA_ROOT);
    desktopInputCue(root,WM_LBUTTONDOWN);require(!desktopFocusCue(GetDlgItem(h,TD_COPY_WEBDAV),ODS_FOCUS));
    desktopInputCue(root,WM_KEYDOWN);require(desktopFocusCue(GetDlgItem(h,TD_COPY_WEBDAV),ODS_FOCUS|ODS_NOFOCUSRECT));
    desktopInputCue(root,WM_LBUTTONDOWN);
    s.mayAccess=false;layout(h,s);require(visible(TD_SHARE)&&!visible(TD_WEBDAV_URL)&&!visible(TD_COPY_WEBDAV));
    s.mayAccess=true;s.mayShare=false;layout(h,s);require(!visible(TD_SHARE)&&visible(TD_WEBDAV_URL)&&visible(TD_COPY_WEBDAV));
    s.mayShare=true;layout(h,s);
    // The production root owns the scrollbar. Resize its viewport as well as the child page.
    SetWindowPos(fixtureHost,nullptr,0,0,380,270,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    MINMAXINFO bounds{}; SendMessageW(h,WM_GETMINMAXINFO,0,(LPARAM)&bounds);
    SetWindowPos(h,nullptr,0,0,bounds.ptMinTrackSize.x,bounds.ptMinTrackSize.y,SWP_NOMOVE|SWP_NOZORDER);
    RECT a,b;GetWindowRect(GetDlgItem(h,TD_LIST),&a);
    auto checkBlocks=[&]{
        require(!visible(TD_INTRO)&&!visible(TD_RULE)&&!visible(TD_POLICY)&&!visible(TD_CONSOLE)&&!visible(TD_SETUP_NOTE));
        auto entry=measure(visible(TD_LIST)?TD_LIST:TD_EMPTY),message=measure(TD_MESSAGE);require(entry.bottom<=message.top);
    };
    checkBlocks();
    SetWindowPos(fixtureHost,nullptr,0,0,960,720,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    SetWindowPos(h, nullptr, 0, 0, s.outer.cx + 100, s.outer.cy + 70,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    GetWindowRect(GetDlgItem(h, TD_LIST), &b);
    require(s.look.wide && b.right>b.left && b.bottom>b.top);checkBlocks();
}
#undef require
#endif
HWND createDrivePage(HWND parent,std::shared_ptr<void>& storage,bool fixture,HINSTANCE resources){
    auto state=std::make_shared<State>();state->fixture=fixture;if(fixture){state->capsKnown=state->mayShare=state->mayAccess=true;state->copyText=[](HWND,const wstring&){};}state->resources=resources?resources:GetModuleHandleW(nullptr);
    HWND page=CreateDialogParamW(state->resources,MAKEINTRESOURCEW(TD_DIALOG),parent,dialog,(LPARAM)state.get());
    if(page)storage=std::move(state);
    return page;
}
} // namespace tn
