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
vector<Share> nativeShares(const vector<DriveShare>& rows){
    vector<Share> out;
    for(const auto& e:rows)out.push_back({wide(e.name),wide(driveShareKey(e)),wide(e.path)});
    return out;
}
struct FolderStamp {
    wstring chosen,path;
    DWORD volume{},high{},low{};
    static FolderStamp read(const wstring& chosen){
        Handle dir(CreateFileW(chosen.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                              nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        require(dir&&GetFileInformationByHandle(dir,&info)&&(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY),
            tr(L"请选择本机文件夹。",L"Choose a local folder."));
        wchar_t finalPath[32768]{};
        auto n=GetFinalPathNameByHandleW(dir,finalPath,DWORD(std::size(finalPath)),FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
        require(n&&n<std::size(finalPath),tr(L"无法确认本机文件夹。",L"Could not verify the local folder."));
        wstring path(finalPath,n);
        require(path.starts_with(LR"(\\?\)")&&path.size()>=7&&path[5]==L':'&&path[6]==L'\\',
            tr(L"不能转发网络盘。",L"Network drives cannot be reshared here."));
        path.erase(0,4);
        const auto drive=GetDriveTypeW(path.substr(0,3).c_str());
        require(drive==DRIVE_FIXED||drive==DRIVE_REMOVABLE,tr(L"不能转发网络盘。",L"Network drives cannot be reshared here."));
        return {chosen,path,info.dwVolumeSerialNumber,info.nFileIndexHigh,info.nFileIndexLow};
    }
    void verify()const{
        auto fresh=read(chosen);
        require(fresh.path==path&&fresh.volume==volume&&fresh.high==high&&fresh.low==low,
            tr(L"文件夹已变更，请重新选择。",L"Folder changed. Choose it again."));
    }
};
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
wstring denied(bool publish) {
    return publish ? msg(L"这台电脑还不能共享文件夹。",
                         L"This computer cannot share folders yet.")
                   : msg(L"这台电脑还不能访问共享文件夹。",
                         L"This computer cannot access shared folders yet.");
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
    if(mask&&!SetWindowRgn(w,mask,FALSE))DeleteObject(mask);
}
LRESULT CALLBACK shapeFieldProc(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    if(m==WM_NCDESTROY)RemoveWindowSubclass(w,shapeFieldProc,id);
    if(m==WM_SIZE || m==WM_DPICHANGED_AFTERPARENT){
        auto result=DefSubclassProc(w,m,wp,lp);shapeField(w);
        if(GetDlgCtrlID(w)==TD_WEBDAV_URL||GetDlgCtrlID(w)==TD_PATH||GetDlgCtrlID(w)==TD_NAME){
            RECT r{};GetClientRect(w,&r);int dpi=GetDpiForWindow(w);
            r.left+=MulDiv(4,dpi,96);r.right-=MulDiv(4,dpi,96);
            r.top+=MulDiv(7,dpi,96);r.bottom-=MulDiv(2,dpi,96);
            SendMessageW(w,EM_SETRECTNP,0,(LPARAM)&r);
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
    void apply(HWND h) {
        HIGHCONTRASTW a{sizeof a};
        hc = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof a, &a, 0) && (a.dwFlags & HCF_HIGHCONTRASTON);
        // Monochrome, without islands of inverse color. System high contrast wins.
        BOOL dark = !hc && visual::isDark();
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
                if(mono)SendDlgItemMessageW(h,TD_WEBDAV_URL,WM_SETFONT,(WPARAM)mono,TRUE);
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
                auto back=hc?GetSysColor(COLOR_WINDOW):rgb((p->CtlID==TD_EMPTY||p->CtlID==TD_NET_HINT||p->CtlID==TD_LABEL||p->CtlID==TD_EDITOR_HINT)?c.panel:c.bg);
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
                wstring caption=text;
                if(p->CtlID==TD_NET_HINT)caption=wstring(L"WebDAV · ")+ui::share::accessEnabled.get();
                DrawTextW(dc,caption.c_str(),-1,&r,DT_LEFT|DT_WORDBREAK|DT_EDITCONTROL|DT_NOPREFIX);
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
            COLORREF bg = rgb(id==TD_NAME?c.bg:(id==TD_WEBDAV_URL||field||id==TD_LIST||id==TD_PATH)?c.panel:c.bg);
            SetTextColor(dc, rgb(id == TD_INTRO ? c.accent : id == TD_NET_HINT || id == TD_PATH || id == TD_EMPTY ? c.muted : c.ink));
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
    string scope,session;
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

    string scope,session;
    Backend shown = Backend::Unavailable;
    vector<Share> shares;
    struct Draft {int action;wstring old,name,path,identity;string scope,session;Backend backend;std::optional<FolderStamp> folder={};};
    std::optional<Draft> draft;
    RECT card{},addressSlot{},nameSlot{};
    int hotRow=-1,hotAction=0;
    int pressAction=0,pressRow=-1;
    wstring pressIdentity;
    string pressScope,pressSession;
    void (*copyText)(HWND,const wstring&)=putClipboard;
    std::shared_ptr<Result> job;
#ifdef TN_RESIZE_TEST
    int fixtureAction=0;
    wstring fixtureOld,fixtureRow,fixtureName,fixturePath,fixtureFolder;
#endif
};
void set(HWND h, int id, const wchar_t *text) {
    auto child=GetDlgItem(h,id);
    if(!child)return;
    // A fresh editable draft must reset the native undo history.
    wchar_t current[256]{};
    if(id!=TD_NAME&&wcslen(text)<std::size(current)-1){
        GetWindowTextW(child,current,std::size(current));
        if(wcscmp(current,text)==0)return;
    }
    SetWindowTextW(child,text);
    InvalidateRect(child,nullptr,FALSE);
}
void layout(HWND h,State &s) {
    if(!s.size.cx)return;
    RECT area{},unit{0,0,1000,1000};GetClientRect(h,&area);MapDialogRect(h,&unit);
    if(!unit.right||!unit.bottom)return;
    int width=MulDiv(area.right,1000,unit.right);
    bool wide=width>=402,has=!s.shares.empty();s.look.wide=wide;
    bool narrow=MulDiv(area.right,96,GetDpiForWindow(h))<440;
    RECT client{};GetClientRect(GetAncestor(h,GA_ROOT),&client);
    bool compact=MulDiv(client.right,96,GetDpiForWindow(h))<ui::compactBelow;
    int insetPx=MulDiv(compact?ui::compactInset:ui::inset,GetDpiForWindow(h),96);
    int x=MulDiv(insetPx,1000,unit.right),body=std::max(60,width-2*x),end=x+body;
    bool changed=false;
    auto put=[&](int id,int l,int t,int w,int ht){RECT r{l,t,l+w,t+ht};MapDialogRect(h,&r);
        auto child=GetDlgItem(h,id);RECT old{};GetWindowRect(child,&old);MapWindowPoints(nullptr,h,(POINT*)&old,2);
        if(!EqualRect(&old,&r)){changed=true;SetWindowPos(child,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,
            SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOCOPYBITS|SWP_NOREDRAW);}};
    auto show=[&](int id,bool visible){auto child=GetDlgItem(h,id);if(bool(GetWindowLongPtrW(child,GWL_STYLE)&WS_VISIBLE)!=visible){
        changed=true;SetWindowPos(child,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW|
            (visible?SWP_SHOWWINDOW:SWP_HIDEWINDOW));}};
    const RECT oldAddress=s.addressSlot,oldCard=s.card;
    bool guide=s.guide();s.card={};s.addressSlot={};s.nameSlot={};bool prior=GetPropW(h,L"TailNova.SetupOnly")!=nullptr;
    if(guide!=prior){if(guide)SetPropW(h,L"TailNova.SetupOnly",(HANDLE)1);else RemovePropW(h,L"TailNova.SetupOnly");}
    show(TD_SETUP_NOTE,guide);show(TD_CONSOLE,guide);
    const auto dpi=GetDpiForWindow(h);
    auto finishLayout=[&](int height){
        if(prior!=guide || (int)(INT_PTR)GetPropW(h,L"TailNova.DriveHeight")!=height){
            SetPropW(h,L"TailNova.DriveHeight",(HANDLE)(INT_PTR)height);
            PostMessageW(GetAncestor(h,GA_ROOT),TN_DRIVE_REMEASURE,0,0);
        }
        if(changed){
            RECT dirty=area;
            if(EqualRect(&oldAddress,&s.addressSlot)){
                dirty.top=s.addressSlot.bottom;
                if(!IsRectEmpty(&s.card)&&EqualRect(&oldCard,&s.card))
                    dirty.top=s.card.top;
            }
            RedrawWindow(h,&dirty,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
        }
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
    const bool editor=s.mayShare&&s.draft.has_value();
    const bool rename=editor&&s.draft->action==TD_RENAME;
    const bool removing=editor&&s.draft->action==TD_REMOVE;
    const bool adding=editor&&!rename&&!removing;
    const bool invalid=(adding||rename)&&GetWindowTextLengthW(GetDlgItem(h,TD_EDITOR_HINT))>0;
    show(TD_TITLE,adding);show(TD_MESSAGE,!rename);
    show(TD_EDITOR_HINT,invalid);
    for(int id:{TD_RULE,TD_INTRO,TD_CONSOLE,TD_POLICY,TD_RAIL_CAP,TD_KICKER,TD_PRODUCT,IDCANCEL,TD_OWN,TD_RENAME,TD_REMOVE})show(id,false);
    for(int id:{TD_PATH,TD_CONFIRM_EDIT,TD_CANCEL_EDIT})show(id,editor);
    show(TD_LABEL,adding||removing);show(TD_NAME,editor&&!removing);
    show(TD_EMPTY,s.mayShare&&!has&&!editor);show(TD_LIST,s.mayShare&&has);
    show(TD_SHARE,s.mayShare&&!adding);
    for(int id:{TD_NET_HINT,TD_WEBDAV_URL,TD_COPY_WEBDAV})show(id,s.mayAccess);
    const auto dx=[&](int n){return MulDiv(MulDiv(n,dpi,96),1000,unit.right);};
    const auto dy=[&](int n){return MulDiv(MulDiv(n,dpi,96),1000,unit.bottom);};
    const int cardLeft=x,cardRight=end;
    const int bh=dy(36),gap=dy(8),buttonW=std::min(body,dx(chinese?112:126));
    int y=dy(2);
    x=cardLeft+dx(14);end=cardRight-dx(14);body=end-x;
    if(s.mayAccess){
        const int copyWidth=dx(chinese?102:132);
        bool split=body<copyWidth+dx(238);
        int top=y;
        y+=dy(10);
        const int details=split?body:body-copyWidth-dx(8);
        put(TD_NET_HINT,x,y,details,dy(24));
        put(TD_WEBDAV_URL,x-dx(4),y+dy(19),details+dx(4),dy(details<dx(210)?46:30));
        if(split){
            y+=dy(details<dx(210)?70:54);
            put(TD_COPY_WEBDAV,end-copyWidth,y,copyWidth,bh);
            y+=bh+gap;
        }else{
            put(TD_COPY_WEBDAV,end-copyWidth,y+dy(6),copyWidth,bh);
            y+=dy(58);
        }
        s.addressSlot={cardLeft,top,cardRight,y};MapDialogRect(h,&s.addressSlot);
    }
    x=cardLeft;end=cardRight;body=end-x;
    if(s.mayShare){
        if(s.mayAccess)y+=dy(16);
        if(adding)put(TD_TITLE,x,y,body,bh);
        else put(TD_SHARE,end-buttonW,y,buttonW,bh);
        y+=bh+dy(10);
    }
    int listTop=y;
    x+=dx(12);end-=dx(12);body=std::max(1,end-x);
    if(adding)y+=gap;
    auto hint=[&]{
        wchar_t value[512]{};GetDlgItemTextW(h,TD_EDITOR_HINT,value,512);
        HDC dc=GetDC(h);auto previous=s.look.body?SelectObject(dc,s.look.body):nullptr;
        RECT measured{0,0,MulDiv(body,unit.right,1000),0};
        DrawTextW(dc,value,-1,&measured,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
        if(previous)SelectObject(dc,previous);
        ReleaseDC(h,dc);
        int height=std::max(dy(24),MulDiv(measured.bottom+MulDiv(8,dpi,96),1000,unit.bottom));
        put(TD_EDITOR_HINT,x,y,body,height);y+=height+gap;
    };
    auto nameField=[&](int left,int top,int width,int height){
        s.nameSlot={left,top,left+width,top+height};MapDialogRect(h,&s.nameSlot);
        put(TD_NAME,left+dx(6),top+dy(2),std::max(1,width-dx(12)),height-dy(4));
    };
    auto buttons=[&](int right,int top,int available,int height){
        int cancel=dx(rename||removing?66:84),save=dx(rename?66:removing?(chinese?116:164):chinese?104:124);
        if(available<cancel+save+dx(8)){
            if(adding){
                put(TD_CANCEL_EDIT,right-available,top,available,height);
                put(TD_CONFIRM_EDIT,right-available,top+height+gap,available,height);
                return 2*height+gap;
            }
            cancel=removing?std::min(cancel,(available-dx(8))/3):(available-dx(8))/2;
            save=available-dx(8)-cancel;
        }
        put(TD_CANCEL_EDIT,right-save-dx(8)-cancel,top,cancel,height);
        put(TD_CONFIRM_EDIT,right-save,top,save,height);
        return height;
    };
    if(adding){
        int pathHeight=dy(narrow&&s.draft->path.size()>28?54:30);
        put(TD_PATH,x,y,body,pathHeight);y+=pathHeight+dy(4);
        put(TD_LABEL,x,y,body,dy(24));y+=dy(24);
        const bool inlineSave=body>=dx(416);
        int actions=inlineSave?dx(chinese?208:228):0;
        nameField(x,y,body-actions,bh);
        if(inlineSave)buttons(end,y,actions,bh);
        y+=bh+dy(4);
        if(invalid)hint();
        if(!inlineSave)y+=buttons(end,y,body,bh)+gap;
    }
    if(s.mayShare&&has){
        RECT view{};GetClientRect(GetAncestor(h,GA_ROOT),&view);
        x=cardLeft+dx(5);end=cardRight-dx(5);body=end-x;
        int bodyPx=MulDiv(body,unit.right,1000);
        bool stack=DriveSurface::stackActions(float(MulDiv(bodyPx,96,dpi)-18));
        int row=stack?96:64,rowPx=MulDiv(row,dpi,96);
        auto list=GetDlgItem(h,TD_LIST);
        if((int)SendMessageW(list,LB_GETITEMHEIGHT,0,0)!=rowPx)SendMessageW(list,LB_SETITEMHEIGHT,0,rowPx);
        int count=std::clamp(int(view.bottom)/(2*rowPx),1,int(std::min<size_t>(5,s.shares.size())));
        int listHeight=MulDiv(count*rowPx+MulDiv(4,dpi,96),1000,unit.bottom);
        y+=dy(4);put(TD_LIST,x,y,body,listHeight);
        if(rename||removing){
            // The list clips against the editor controls above it in Z order.
            // Locate it by the captured share, even after scrolling or a resize.
            auto it=std::find_if(s.shares.begin(),s.shares.end(),[&](auto& e){return e.line==s.draft->identity;});
            require(it!=s.shares.end());
            int index=int(it-s.shares.begin()),top=int(SendMessageW(list,LB_GETTOPINDEX,0,0));
            if(index<top||index>=top+count)SendMessageW(list,LB_SETTOPINDEX,std::max(0,index-count+1),0);
            RECT item{};
            require(SendMessageW(list,LB_GETITEMRECT,index,(LPARAM)&item)!=LB_ERR);
            RECT client{};GetClientRect(list,&client);
            MapWindowPoints(list,h,(POINT*)&item,2);
            int left=x+dx(51),right=x+MulDiv(client.right,1000,unit.right)-dx(8);
            int t=MulDiv(item.top,1000,unit.bottom);
            int fieldWidth=right-left-(stack?0:dx(rename?152:chinese?202:250));
            if(rename)nameField(left,t+dy(4),fieldWidth,dy(32));
            else put(TD_LABEL,left,t+dy(6),fieldWidth,dy(24));
            put(TD_PATH,left,t+dy(rename?36:30),fieldWidth,dy(24));
            buttons(right,t+dy(stack?60:rename?4:16),right-(stack?x+dx(6):left),dy(32));
        }
        y+=listHeight+dy(4);
    }else if(s.mayShare&&!editor){
        int height=dy(narrow?100:76);
        put(TD_EMPTY,x,y,body,height);y+=height;
    }
    if(s.mayShare){
        s.card={cardLeft,listTop,cardRight,y};MapDialogRect(h,&s.card);
        y+=dy(16);
    }
    y+=gap;
    int notice=narrow?31:17;
    // Reuse the status line for validation. Opening a row must not
    // change the scroll range or toggle the rail at the viewport edge.
    if(rename&&invalid){
        int start=y;hint();y=std::max(y,start+notice);notice=0;
    }else if(!rename)put(TD_MESSAGE,x,y+2,body,notice);
    RECT extent{0,0,1,y+notice+7};MapDialogRect(h,&extent);
    int dip=MulDiv(extent.bottom,96,GetDpiForWindow(h));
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
         wstring expectedRow = {},std::optional<FolderStamp> folder={}) {
    if (s.job)
        return;
    auto r = s.job = std::make_shared<Result>();
    static std::atomic<UINT_PTR> serial{0};r->token=++serial;
    KillTimer(h,1);
    if(action==TD_REFRESH)r->reading=true;
    auto shown = s.shown;
    auto shownScope = s.scope;auto shownSession=s.session;
    if(action!=TD_REFRESH||!s.capsKnown){
        busy(h,true);
        set(h,TD_MESSAGE,action==TD_REFRESH?ui::share::checking.get():tr(L"处理中…",L"Working…"));
    }
#ifdef TN_RESIZE_TEST
    if(s.fixture){s.fixtureAction=action;s.fixtureOld=old;s.fixtureRow=expectedRow;s.fixtureName=name;s.fixturePath=path;return;}
#endif
    std::thread([=] {
        Finally complete{[&]{r->done=true;PostMessageW(h,TN_DRIVE_DONE,r->token,0);}};
        try {
            auto kind = activeBackend();
            r->kind = kind;
            r->reading = true;
            require(kind!=Backend::Unavailable);
            DriveClient client;
            DriveSnapshot result;
            if(action== TD_REFRESH)result=client.snapshot();
            else {
                require(kind==shown&&!shownScope.empty(),
                    tr(L"服务已切换，请刷新。",L"Backend changed. Refresh first."));
                DriveMutation mutation{action==TD_SHARE?DriveAction::Add:action==TD_RENAME?DriveAction::Rename:DriveAction::Stop,
                    utf8(old),utf8(name),utf8(path),utf8(expectedRow)};
                result=client.mutate(shownScope,shownSession,mutation,[&]{if(action==TD_SHARE){require(folder.has_value());folder->verify();}});
            }
            r->scope=result.scope;r->session=result.session;r->capsKnown=result.known;
            r->access=result.access;r->share=result.share;r->listed=result.listed;
            r->shares=nativeShares(result.shares);r->note=std::move(result.note);
        } catch (const wstring &e) {
            r->note = e;
        } catch (const Error& e) {
            if(e.hasMessage())r->note=e.why;
            else r->note=msg(L"无法访问 Taildrive，请检查服务及权限。",L"Cannot access Taildrive. Check the service and permissions.");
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
LRESULT CALLBACK folderInput(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    HWND parent=GetParent(w);auto s=(State*)GetWindowLongPtrW(parent,DWLP_USER);
    if(s&&s->draft&&(m==WM_VSCROLL||m==WM_MOUSEWHEEL))return 0;
    auto chosen=[&]{return int(SendMessageW(w,LB_GETCURSEL,0,0));};
    auto clear=[&]{if(s){s->pressAction=0;s->pressRow=-1;s->pressIdentity.clear();s->pressScope.clear();}};
    if(s&&m==WM_KEYDOWN&&(wp==VK_F2||wp==VK_DELETE)){
        if(!(lp&(1LL<<30))&&IsWindowEnabled(w)&&!s->job&&!s->draft&&s->mayShare&&chosen()>=0)
            SendMessageW(parent,WM_COMMAND,wp==VK_F2?TD_RENAME:TD_REMOVE,0);
        return 0;
    }
    if(s&&(m==WM_MOUSEMOVE||m==WM_MOUSELEAVE||m==LB_RESETCONTENT||m==WM_ENABLE||m==WM_MOUSEWHEEL||m==WM_VSCROLL)){
        POINT p{(short)LOWORD(lp),(short)HIWORD(lp)};
        int row=m==WM_MOUSEMOVE?folderAt(w,p):-1;
        int action=row>=0?folderActionAt(w,p,row):0;
        if(row>=0&&s->hotRow<0){
            TRACKMOUSEEVENT track{sizeof track,TME_LEAVE,w,0};TrackMouseEvent(&track);
        }
        if(m==WM_MOUSEMOVE&&(action||s->hotAction))SetCursor(LoadCursor(nullptr,action?IDC_HAND:IDC_ARROW));
        if(s->hotRow!=row||s->hotAction!=action){
            auto invalidateRow=[&](int index){
                RECT bounds{};
                if(index>=0&&SendMessageW(w,LB_GETITEMRECT,index,(LPARAM)&bounds)!=LB_ERR)
                    InvalidateRect(w,&bounds,FALSE);
            };
            invalidateRow(s->hotRow);
            if(row!=s->hotRow)invalidateRow(row);
            s->hotRow=row;s->hotAction=action;
        }
    }
    if(s&&m==WM_LBUTTONDOWN){
        clear();POINT p{(short)LOWORD(lp),(short)HIWORD(lp)};int row=folderAt(w,p);
        if(IsWindowEnabled(w)&&!s->job&&s->mayShare&&row>=0&&size_t(row)<s->shares.size()){
            s->pressAction=folderActionAt(w,p,row);s->pressRow=row;
            s->pressIdentity=s->shares[row].line;s->pressScope=s->scope;s->pressSession=s->session;
        }
    }
    if(s&&m==WM_LBUTTONUP){
        POINT p{(short)LOWORD(lp),(short)HIWORD(lp)};int row=folderAt(w,p),action=folderActionAt(w,p,row);
        bool execute=IsWindowEnabled(w)&&!s->job&&s->mayShare&&action&&action==s->pressAction&&
            row==s->pressRow&&row==chosen()&&row>=0&&size_t(row)<s->shares.size()&&
            s->pressIdentity==s->shares[row].line&&s->pressScope==s->scope&&s->pressSession==s->session;
        clear();auto result=DefSubclassProc(w,m,wp,lp);
        if(execute)SendMessageW(parent,WM_COMMAND,action,0);
        return result;
    }
    if(s&&(m==WM_CANCELMODE||m==WM_CAPTURECHANGED||m==WM_KILLFOCUS||m==WM_MOUSELEAVE||
        (m==WM_ENABLE&&!wp)||m==LB_RESETCONTENT))clear();
    if(m==WM_NCDESTROY)RemoveWindowSubclass(w,folderInput,id);
    return DefSubclassProc(w,m,wp,lp);
}
void paintField(HWND h,State& s,HDC dc,RECT slot,bool focused){
    if(IsRectEmpty(&slot)||s.look.hc)return;
    SelectObject(dc,GetStockObject(DC_BRUSH));SelectObject(dc,GetStockObject(DC_PEN));
    SetDCBrushColor(dc,Look::rgb(s.look.c.bg));
    SetDCPenColor(dc,Look::rgb(focused?s.look.c.focus:s.look.c.line));
    int radius=MulDiv(18,GetDpiForWindow(h),96);
    RoundRect(dc,slot.left,slot.top,slot.right,slot.bottom,radius,radius);
}
void drawFolder(HWND h,State& s,const DRAWITEMSTRUCT& d){
    if(s.draft&&s.draft->action!=TD_SHARE&&d.itemID<s.shares.size()&&
       s.shares[d.itemID].line==s.draft->identity){
        if(!s.look.hc&&s.look.surface&&!s.look.noHardware)try{
            s.look.surface->fileRow(h,d,s.look.c,L"",L"",0,true);
        }catch(...){s.look.noHardware=true;}
        if(s.draft->action==TD_REMOVE)return;
        // The list owns the border around the overlaid name field.
        auto slot=s.nameSlot;MapWindowPoints(h,d.hwndItem,(POINT*)&slot,2);
        int saved=SaveDC(d.hDC);
        paintField(h,s,d.hDC,slot,GetFocus()==GetDlgItem(h,TD_NAME));
        RestoreDC(d.hDC,saved);return;
    }
    if(!s.look.hc&&!s.look.noHardware&&d.itemID<s.shares.size())try{
        if(!s.look.surface)s.look.surface=std::make_unique<DriveSurface>();
        auto& item=s.shares[d.itemID];
        s.look.surface->fileRow(h,d,s.look.c,item.name,item.path,s.hotRow==int(d.itemID)?s.hotAction:0);return;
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
        float wd=dip(r.right-r.left),ht=dip(r.bottom-r.top);bool stack=ht>80;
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
    if(restoreFocus)SetFocus(GetDlgItem(h,action==TD_SHARE?TD_SHARE:TD_LIST));
}
bool validateDraft(HWND h,State& s,const wchar_t* name,bool opening=false){
    bool valid=goodName(name);
    const wchar_t* hint=valid?L"":tr(L"请输入小写英文名称，可含数字、空格、下划线和括号。",L"Use lowercase letters, digits, spaces, underscores or parentheses.");
    auto button=GetDlgItem(h,TD_CONFIRM_EDIT);
    if(bool(IsWindowEnabled(button))!=valid)EnableWindow(button,valid);
    wchar_t current[512]{};GetDlgItemTextW(h,TD_EDITOR_HINT,current,512);
    if(opening||wcscmp(hint,current)!=0){set(h,TD_EDITOR_HINT,hint);layout(h,s);}
    return valid;
}
void openDraft(HWND h,State& s,State::Draft draft){
    s.draft=std::move(draft);
    if(s.draft->action==TD_REMOVE){
        set(h,TD_LABEL,s.draft->old.c_str());
        set(h,TD_PATH,s.draft->path.c_str());
        set(h,TD_CONFIRM_EDIT,ui::share::confirmStop.get());
        set(h,TD_CANCEL_EDIT,tr(L"取消",L"Cancel"));
        layout(h,s);busy(h,false);
        SendMessageW(GetAncestor(h,GA_ROOT),TN_DRIVE_REMEASURE,TD_CANCEL_EDIT,0);
        SetFocus(GetDlgItem(h,TD_CANCEL_EDIT));
        return;
    }
    bool rename=s.draft->action==TD_RENAME;
    if(!rename)set(h,TD_TITLE,tr(L"添加共享文件夹",L"Add shared folder"));
    set(h,TD_PATH,s.draft->path.c_str());set(h,TD_LABEL,tr(L"共享名称",L"Share name"));
    set(h,TD_NAME,s.draft->name.c_str());
    set(h,TD_CONFIRM_EDIT,rename?tr(L"保存",L"Save"):tr(L"开始共享",L"Start sharing"));
    set(h,TD_CANCEL_EDIT,tr(L"取消",L"Cancel"));
    busy(h,false);validateDraft(h,s,s.draft->name.c_str(),true);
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
            set(h,TD_RAIL_CAP,tr(L"共享空间",L"SHARING"));
            set(h,TD_KICKER,tr(L"共享空间   /   TAILDRIVE",L"WORKSPACE   /   TAILDRIVE"));
            set(h,TD_PRODUCT,L"Taildrive");set(h,TD_SETUP_NOTE,ui::share::setupNote.get());
            if (chinese) {
                SetWindowTextW(h, L"TailNova · 共享文件夹");
                for (auto [id, txt] : {std::pair<int, const wchar_t *>{TD_OWN, L"本机共享目录"},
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
            createPolicyEditor(h);set(h,TD_POLICY,policyText().c_str());
            if(!s->capsKnown)set(h,TD_MESSAGE,ui::share::checking.get());
            SetWindowSubclass(GetDlgItem(h,TD_LIST),folderInput,1,0);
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
            if(!IsRectEmpty(&s->card)||!IsRectEmpty(&s->addressSlot)){
                SelectObject(dc,GetStockObject(DC_BRUSH));SelectObject(dc,GetStockObject(DC_PEN));
                SetDCBrushColor(dc,Look::rgb(s->look.c.panel));SetDCPenColor(dc,Look::rgb(s->look.c.line));
                int radius=MulDiv(20,GetDpiForWindow(h),96);
                for(auto r:{s->card,s->addressSlot})if(!IsRectEmpty(&r))RoundRect(dc,r.left,r.top,r.right,r.bottom,radius,radius);
                paintField(h,*s,dc,s->nameSlot,GetFocus()==GetDlgItem(h,TD_NAME));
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
            else if(wp==2||wp==3){SendDlgItemMessageW(h,TD_LIST,LB_SETCURSEL,lp,0);SendMessageW(h,WM_COMMAND,wp==2?TD_RENAME:TD_REMOVE,0);}
            else SendMessageW(h,WM_COMMAND,TD_CANCEL_EDIT,0);
            return TRUE;
        }
#endif
        if((m==WM_SHOWWINDOW||m==TN_DRIVE_VISIBILITY) && !s->fixture){
            if(m==TN_DRIVE_VISIBILITY)s->pageVisible=wp!=0;
            if(!wp)KillTimer(h,1);
            else if(s->pageVisible&&!s->workspace()&&!s->job&&GetForegroundWindow()==GetAncestor(h,GA_ROOT))
                SetTimer(h,1,60000,nullptr);
            if(m==TN_DRIVE_VISIBILITY)return TRUE;
        }
        if(m==TN_DRIVE_CHECK || (m==WM_TIMER && wp==1)){
            if(m==WM_TIMER&&(!IsWindowVisible(h)||GetForegroundWindow()!=GetAncestor(h,GA_ROOT)||s->workspace())){KillTimer(h,1);return TRUE;}
            if(!s->fixture&&s->pageVisible&&IsWindowVisible(h)&&!s->job&&!s->draft&&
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
                s->shown = r->kind;
                s->scope = r->scope;s->session=r->session;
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
            set(h, TD_MESSAGE, r->reading&&!s->capsKnown&&r->note.empty()?ui::share::permissionsUnknown.get():r->note.c_str());
            layout(h,*s);
            if(!s->fixture&&s->pageVisible&&!s->workspace()&&IsWindowVisible(h)&&GetForegroundWindow()==GetAncestor(h,GA_ROOT))SetTimer(h,1,60000,nullptr);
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
        if (m == WM_SETTINGCHANGE || m == WM_THEMECHANGED){
            s->look.apply(h);
            layout(h,*s);
        }
        if (m != WM_COMMAND)
            return s->look.paint(h, m, wp, lp);
        int commandId=LOWORD(wp),notification=HIWORD(wp);
        bool editControl=commandId==TD_NAME||commandId==TD_PATH||commandId==TD_WEBDAV_URL||commandId==TD_POLICY;
        bool actionControl=commandId==TD_SHARE||commandId==TD_CONFIRM_EDIT||commandId==TD_CANCEL_EDIT||commandId==TD_COPY_WEBDAV;
        if(commandId==TD_NAME&&notification==EN_CHANGE&&s->draft&&!s->job&&GetFocus()==GetDlgItem(h,TD_NAME)){
            wchar_t name[130]{};GetDlgItemTextW(h,TD_NAME,name,130);
            validateDraft(h,*s,name);return TRUE;
        }
        if(commandId==TD_NAME&&(notification==EN_SETFOCUS||notification==EN_KILLFOCUS))
        {
            auto target=s->draft&&s->draft->action==TD_RENAME?GetDlgItem(h,TD_LIST):h;
            auto slot=s->nameSlot;
            MapWindowPoints(h,target,(POINT*)&slot,2);
            InvalidateRect(target,&slot,TRUE);
        }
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
            if(!s->capsKnown||!s->mayShare||s->scope.empty()||s->scope!=s->draft->scope||s->session!=s->draft->session||s->shown!=s->draft->backend){
                closeDraft(h,*s);fail(tr(L"连接或权限已变化，请刷新。",L"Connection or permissions changed. Refresh first."));
            }
            if(s->draft->action==TD_REMOVE){
                auto draft=*s->draft;
                closeDraft(h,*s,false);
                run(h,*s,TD_REMOVE,draft.old,L"",L"",draft.identity);
                return TRUE;
            }
            wchar_t name[130]{};GetDlgItemTextW(h,TD_NAME,name,130);
            if(!validateDraft(h,*s,name)){SetFocus(GetDlgItem(h,TD_NAME));return TRUE;}
            auto draft=*s->draft;
            if(draft.action==TD_RENAME&&draft.old==name){closeDraft(h,*s);return TRUE;}
            closeDraft(h,*s,false);
            run(h,*s,draft.action,draft.old,name,draft.path,draft.identity,draft.folder);return TRUE;
        }
        if(id==TD_SHARE||id==TD_RENAME||id==TD_REMOVE){
            if(s->draft)return TRUE;
            if(s->scope.empty())fail(tr(L"连接尚未就绪，请刷新。",L"Connection is not ready. Refresh first."));
            const auto observed=s->scope;const auto session=s->session;const auto backend=s->shown;
            if(id==TD_SHARE){
                wstring path;
                try{
#ifdef TN_RESIZE_TEST
                    if(s->fixture&&!s->fixtureFolder.empty())path=s->fixtureFolder;
                    else if(s->fixture)return TRUE;
                    else
#endif
                    path=localFolder(h);
                }catch(const Error&){fail(tr(L"Windows 未能打开系统文件夹选择器。",L"Windows could not open its folder picker."));}
                if(path.empty())return TRUE;
                if(s->job||!s->capsKnown||!s->mayShare||s->scope!=observed||s->session!=session||s->shown!=backend)
                    fail(tr(L"连接或权限已变化，请刷新。",L"Connection or permissions changed. Refresh first."));
                std::optional<FolderStamp> stamp;
#ifdef TN_RESIZE_TEST
                if(!s->fixture)
#endif
                {stamp=FolderStamp::read(path);path=stamp->path;}
                openDraft(h,*s,{TD_SHARE,L"",guessName(path),path,L"",observed,session,backend,std::move(stamp)});
                return TRUE;
            }
            if(old.empty()||idx<0||size_t(idx)>=s->shares.size())fail(tr(L"请先选择共享文件夹。",L"Select a local share first."));
            const auto item=s->shares[idx];
            if(id==TD_RENAME)openDraft(h,*s,{TD_RENAME,item.name,item.name,item.path,item.line,observed,session,backend});
            else openDraft(h,*s,{TD_REMOVE,item.name,L"",item.path,item.line,observed,session,backend});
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
#include "../../tests/desktop/windows/sharing-ui.inc"
#endif
HWND createDrivePage(HWND parent,std::shared_ptr<void>& storage,bool fixture,HINSTANCE resources){
    auto state=std::make_shared<State>();state->fixture=fixture;if(fixture){state->capsKnown=state->mayShare=state->mayAccess=true;state->copyText=[](HWND,const wstring&){};}state->resources=resources?resources:GetModuleHandleW(nullptr);
    HWND page=CreateDialogParamW(state->resources,MAKEINTRESOURCEW(TD_DIALOG),parent,dialog,(LPARAM)state.get());
    if(page)storage=std::move(state);
    return page;
}
} // namespace tn
