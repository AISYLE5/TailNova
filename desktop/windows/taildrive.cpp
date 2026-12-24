// SPDX-License-Identifier: BSD-3-Clause
#include "modern-prompt.hpp"
#include "process.hpp"
#include "../common/workspace.hpp"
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
#include <sstream>
#include <thread>
#include <winnetwk.h>

namespace tn {
namespace {
constexpr wchar_t rootUNC[] = LR"(\\100.100.100.100@8080\DavWWWRoot)";
wstring msg(const wchar_t *zh, const wchar_t *en) { return tr(zh, en); }
void fail(wstring error) { throw error; }
wstring osError(DWORD code) {
    wchar_t *b = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                       FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, code, 0, (wchar_t *)&b, 0, nullptr);
    wstring s = b ? b : L"";
    LocalFree(b);
    return std::to_wstring(code) + L": " + s;
}
wstring quoted(const wstring &s) {
    wstring r = L"\"";
    size_t n = 0;
    for (auto ch : s) {
        if (ch == L'\\') {
            ++n;
            continue;
        }
        r.append(n * (ch == L'"' ? 2 : 1), L'\\');
        n = 0;
        if (ch == L'"')
            r += L'\\';
        r += ch;
    }
    r.append(2 * n, L'\\');
    return r + L"\"";
}
bool goodName(const wstring &n) {
    return !n.empty() && n.size() <= 128 && n.front() != L' ' && n.back() != L' ' &&
           n.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789_() ") == wstring::npos;
}
wstring command(Backend kind, const PathList &parts) {
    if (kind == Backend::Unavailable || activeBackend() != kind)
        fail(msg(L"网络服务已切换或不可用，请刷新。", L"Backend changed or unavailable. Refresh first."));
    wstring args = L"drive";
    for (const auto &p : parts)
        args += L" " + quoted(p);
    auto exe =
        kind == Backend::Private ? cli() : known(FOLDERID_ProgramFilesX64) + L"\\Tailscale\\tailscale.exe";
    auto child = launch(exe, args, false, true);
    child.input.close();
    string bytes;
    const auto deadline = GetTickCount64() + 14000;
    for (;;) {
        DWORD n = 0;
        if (!PeekNamedPipe(child.output, nullptr, 0, nullptr, &n, nullptr))
            break;
        if (n) {
            char buf[4096];
            DWORD got = 0;
            if (!ReadFile(child.output, buf, std::min<DWORD>(sizeof buf, n), &got, nullptr))
                break;
            bytes.append(buf, got);
            if (bytes.size() > 1024 * 1024)
                fail(L"Taildrive: output too large");
        } else if (WaitForSingleObject(child.process, 25) == WAIT_OBJECT_0) {
            DWORD last = 0;
            if (!PeekNamedPipe(child.output, nullptr, 0, nullptr, &last, nullptr) || !last)
                break;
        }
        if (GetTickCount64() > deadline)
            fail(msg(L"服务响应超时。", L"Service timed out."));
    }
    DWORD code = 1;
    if (WaitForSingleObject(child.process, 1000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(child.process, &code))
        fail(L"Taildrive: timeout");
    if (code)
        fail(bytes.empty() ? msg(L"请检查网络服务、Taildrive 策略和本机权限。",
                                 L"Check your connection, Taildrive policy and local permissions.")
                           : wide(bytes.substr(0, 750)));
    return wide(bytes);
}
struct Share {
    wstring name, line, path;
    bool operator==(const Share&)const=default;
};
vector<Share> parse(const wstring &src) {
    std::wistringstream in(src);
    wstring row;
    std::getline(in, row);
    std::getline(in, row);
    auto width = row.find_first_not_of(L'-');
    if (width == wstring::npos || width < 4 || row.substr(width, 4) != L"    ")
        fail(L"Taildrive: unexpected share list");
    const size_t pathStart=width+4;
    size_t pathEnd=row.find_first_not_of(L'-',pathStart);
    if(pathEnd==row.npos||pathEnd<=pathStart)pathEnd=row.size();
    vector<Share> out;
    while (std::getline(in, row)) {
        if (!row.empty() && row.back() == L'\r')
            row.pop_back();
        if (row.empty())
            continue;
        auto n = row.substr(0, width);
        while (!n.empty() && n.back() == L' ')
            n.pop_back();
        if (!goodName(n))
            fail(L"Taildrive: invalid share list");
        if(row.size()<=pathStart)fail(L"Taildrive: invalid share path");
        // Go's fmt width counts Unicode code points, not UTF-16 code units.
        size_t end=pathStart;
        for(size_t i=0;i<pathEnd-pathStart && end<row.size();++i){
            auto c=row[end++];if(c>=0xd800&&c<=0xdbff&&end<row.size()&&row[end]>=0xdc00&&row[end]<=0xdfff)++end;
        }
        wstring path=row.substr(pathStart,end-pathStart);
        while(!path.empty()&&path.back()==L' ')path.pop_back();
        out.push_back({n, row, path});
    }
    return out;
}
bool isTaildriveRoot(wstring unc) {
    while (!unc.empty() && unc.back() == L'\\')
        unc.pop_back();
    return !_wcsicmp(unc.c_str(), rootUNC) || !_wcsicmp(unc.c_str(), LR"(\\100.100.100.100@8080)");
}
bool owned(const wstring &d) {
    wchar_t b[512];
    DWORD n = 512;
    return WNetGetConnectionW(d.c_str(), b, &n) == NO_ERROR && isTaildriveRoot(b);
}
bool letter(const wstring &d) { return d.size() == 2 && d[0] >= L'A' && d[0] <= L'Z' && d[1] == L':'; }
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
    auto n = status();
    if (n.backend != "Running" || n.identity.empty() || n.official != (k == Backend::Official))
        fail(msg(L"网络服务未连接或已切换。", L"Backend disconnected or changed."));
    return n;
}
string scopeOf(Backend k) { return driveState(k).identity; }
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
// SCM enforces the current user's local permissions. Do not change startup type,
// bypass a disabled service, or elevate the full application.
void requestWebClientStart(HWND owner) {
    // The only elevated command is a fixed Windows service start. No user text,
    // environment-provided executable, shell, or token enters this path.
    wchar_t dir[MAX_PATH]{};
    auto len = GetSystemDirectoryW(dir, MAX_PATH);
    if (!len || len >= MAX_PATH)
        fail(msg(L"无法定位 Windows 系统目录。", L"Cannot locate the Windows system directory."));
    wstring path = wstring(dir) + L"\\sc.exe";
    if (modernPrompt(
            owner,
            tr(L"映射网络盘需要启动 Windows WebClient 服务。是否请求 Windows 管理员确认？不会改变启动类型。",
               L"Mapping this drive requires starting Windows WebClient. Ask Windows for administrator "
               L"approval? Its startup type will not change."),
            L"TailNova · WebClient", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
        fail(msg(L"未启动 WebClient。", L"WebClient was not started."));
    auto hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
        fail(osError(hr));
    Finally com{[&] {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }};
    SHELLEXECUTEINFOW ex{sizeof(ex)};
    ex.hwnd = owner;
    ex.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    ex.lpVerb = L"runas";
    ex.lpFile = path.c_str();
    ex.lpParameters = L"start WebClient";
    ex.lpDirectory = dir;
    ex.nShow = SW_HIDE;
    if (!ShellExecuteExW(&ex)) {
        auto error = GetLastError();
        fail(osError(error));
    }
    if (!ex.hProcess)
        fail(msg(L"未收到 WebClient 启动结果。", L"No result from WebClient service start."));
    Handle proc(ex.hProcess);
    if (WaitForSingleObject(proc, 10000) != WAIT_OBJECT_0)
        fail(msg(L"WebClient 启动超时。", L"WebClient service start timed out."));
    DWORD ec;
    if (!GetExitCodeProcess(proc, &ec))
        fail(osError(GetLastError()));
    if (ec && ec != ERROR_SERVICE_ALREADY_RUNNING)
        fail(osError(ec));
}
void webClient(HWND owner) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm)
        fail(osError(GetLastError()));
    Finally closeScm{[&] { CloseServiceHandle(scm); }};
    SC_HANDLE query = OpenServiceW(scm, L"WebClient", SERVICE_QUERY_STATUS);
    if (!query)
        fail(msg(L"无法查询 Windows WebClient：", L"Cannot query Windows WebClient: ") +
             osError(GetLastError()));
    Finally closeQuery{[&] { CloseServiceHandle(query); }};
    SERVICE_STATUS state{};
    auto read = [&] {
        if (!QueryServiceStatus(query, &state))
            fail(osError(GetLastError()));
        return state.dwCurrentState;
    };
    if (read() == SERVICE_RUNNING)
        return;
    if (state.dwCurrentState == SERVICE_STOPPED) {
        SC_HANDLE start = OpenServiceW(scm, L"WebClient", SERVICE_START);
        if (!start) {
            auto e = GetLastError();
            if (e != ERROR_ACCESS_DENIED)
                fail(osError(e));
            requestWebClientStart(owner);
        } else {
            Finally closeStart{[&] { CloseServiceHandle(start); }};
            if (!StartServiceW(start, 0, nullptr)) {
                auto e = GetLastError();
                if (e == ERROR_ACCESS_DENIED)
                    requestWebClientStart(owner);
                else if (e != ERROR_SERVICE_ALREADY_RUNNING)
                    fail(osError(e));
            }
        }
    }
    auto end = GetTickCount64() + 5000;
    while (read() == SERVICE_START_PENDING && GetTickCount64() < end)
        Sleep(100);
    if (state.dwCurrentState != SERVICE_RUNNING)
        fail(msg(L"WebClient 尚未运行，请检查系统服务后重试。",
                 L"WebClient is not running. Check Windows services and retry."));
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
        auto result=DefSubclassProc(w,m,wp,lp);shapeField(w);return result;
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
    if(id==TD_NAME || id==TD_POLICY)SendMessageW(w,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(gap,gap));
}
struct Look {
    visual::Color c = visual::day;
    HFONT body{}, heading{}, title{},mono{};
    bool remote = false, wide = false, mounts = false;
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
        for(int id:{TD_LIST,TD_ITEMS,TD_NAME,TD_POLICY})if(HWND field=GetDlgItem(h,id)){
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
        if (heading)
            for (int id : {TD_OWN, TD_NETWORK})
                SendDlgItemMessageW(h, id, WM_SETFONT, (WPARAM)heading, TRUE);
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
                    surface->draw(h,*p,c,remote,mounts);
                    return TRUE;
                } catch (...) { surface.reset(); noHardware=true; } // Keep native/remote-session fallback usable.
            }
            if(p && ((p->CtlType==ODT_STATIC && p->CtlID!=TD_RULE) || p->CtlID==TD_CONSOLE)){
                RECT r=p->rcItem;HDC dc=p->hDC;int saved=SaveDC(dc);
                auto back=hc?GetSysColor(COLOR_WINDOW):rgb(c.bg);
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
            COLORREF fill=hc?GetSysColor(COLOR_BTNFACE):rgb(down?c.tint:c.panel);
            RECT r = p->rcItem;
            int saved = SaveDC(dc);
            SetDCBrushColor(dc, hc ? GetSysColor(COLOR_BTNFACE) : rgb(c.bg));
            FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
            SelectObject(dc, GetStockObject(DC_PEN));
            SelectObject(dc, GetStockObject(DC_BRUSH));
            SetDCPenColor(dc,
                          hc ? GetSysColor(COLOR_WINDOWTEXT) : rgb(c.line));
            SetDCBrushColor(dc, fill);
            int radius = MulDiv(12, GetDpiForWindow(h), 96);
            bool tab = p->CtlID == TD_LOCAL_TAB || p->CtlID == TD_REMOTE_TAB;
            if (tab) {
                bool active = remote == (p->CtlID == TD_REMOTE_TAB);
                if (active) {
                    auto mark=CreateSolidBrush(hc ? GetSysColor(COLOR_WINDOWTEXT) : rgb(c.ink));
                    RECT line{r.left,r.bottom-std::max(2,MulDiv(2,GetDpiForWindow(h),96)),r.right,r.bottom};
                    FillRect(dc,&line,mark); DeleteObject(mark);
                } else if (!hc) fg=rgb(c.muted);
            } else if(p->CtlID!=TD_MAP_LABEL || hc) RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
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
            bool field = m==WM_CTLCOLOREDIT || id==TD_NAME || id==TD_POLICY;
            auto dc = (HDC)wp;
            COLORREF bg = rgb(field ? c.panel : c.bg);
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
constexpr wchar_t activeForm[]=L"TailNova.DriveForm", formResult[]=L"TailNova.FormResult";
void doneForm(HWND h, int result){SetPropW(h,formResult,(HANDLE)(INT_PTR)result);}
void sizeForm(HWND h,HWND child){RECT r{};GetClientRect(h,&r);
    SetWindowPos(child,HWND_TOP,0,0,r.right,r.bottom,SWP_NOACTIVATE);}
INT_PTR inlineForm(HINSTANCE module,int resource,HWND parent,DLGPROC proc,LPARAM data){
    HWND f=CreateDialogParamW(module,MAKEINTRESOURCEW(resource),parent,proc,data);
    if(!f)return -1;
    SetPropW(parent,activeForm,f);
    for(HWND w=GetWindow(parent,GW_CHILD);w;w=GetWindow(w,GW_HWNDNEXT))if(w!=f)ShowWindow(w,SW_HIDE);
    // A form gets its own viewport, not the previous sharing page's scroll offset.
    // On very short screens only its actual minimum height must scroll.
    SetPropW(parent,L"TailNova.FormMin",(HANDLE)(INT_PTR)(resource==TD_EDIT?340:285));
    SendMessageW(GetAncestor(parent,GA_ROOT),TN_DRIVE_REMEASURE,0,0);
    sizeForm(parent,f);ShowWindow(f,SW_SHOWNOACTIVATE);
    HWND first=GetDlgItem(f,resource==TD_EDIT?TD_NAME:IDCANCEL);if(first && IsWindowVisible(first))SetFocus(first);else SetFocus(GetDlgItem(f,IDCANCEL));
    while(IsWindow(f)&&IsWindowVisible(parent)&&!GetPropW(f,formResult)){
        MSG m{};auto result=GetMessageW(&m,nullptr,0,0);
        if(result<=0){if(!result)PostQuitMessage((int)m.wParam);break;}
        desktopInputCue(GetAncestor(parent,GA_ROOT),m.message);
        if(m.message==WM_KEYDOWN&&m.wParam==VK_F5){SendMessageW(GetAncestor(parent,GA_ROOT),WM_KEYDOWN,VK_F5,m.lParam);continue;}
        if(m.message==WM_KEYDOWN&&GetKeyState(VK_CONTROL)<0&&m.wParam>=49&&m.wParam<49+ui::pageCount){SendMessageW(GetAncestor(parent,GA_ROOT),WM_COMMAND,80+m.wParam-49,0);continue;}
        if(!IsDialogMessageW(f,&m)){TranslateMessage(&m);DispatchMessageW(&m);}
    }
    auto result=IsWindow(f)?(INT_PTR)GetPropW(f,formResult):0;
    if(IsWindow(f))DestroyWindow(f);
    if(IsWindow(parent)){RemovePropW(parent,activeForm);RemovePropW(parent,L"TailNova.FormMin");
        SendMessageW(parent,WM_SIZE,0,0);SendMessageW(GetAncestor(parent,GA_ROOT),TN_DRIVE_REMEASURE,0,0);
        InvalidateRect(parent,nullptr,TRUE);}
    return result?result:IDCANCEL;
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
#include "drive-folders.inc"
struct NameForm {
    wstring path, name;
    bool rename;
    Look look;
    bool stop=false;
};
INT_PTR CALLBACK editName(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto *s = (NameForm *)GetWindowLongPtrW(h, DWLP_USER);
    if (m == WM_INITDIALOG) {
        s = (NameForm *)lp;
        SetWindowLongPtrW(h, DWLP_USER, lp);
        s->look.apply(h);
        SetWindowTextW(h, s->rename ? tr(L"重命名共享", L"Rename share")
                                    : tr(L"共享所选文件夹", L"Share selected folder"));
        SetDlgItemTextW(h,TD_FORM_TITLE,s->rename?tr(L"重命名共享",L"Rename share"):tr(L"共享文件夹",L"Share a folder"));
        SetDlgItemTextW(h, TD_PATH, s->path.c_str());
        SetDlgItemTextW(h, TD_LABEL, tr(L"共享名称", L"Share name"));
        SetDlgItemTextW(h, TD_HINT,
                        tr(L"谁可查看或修改由网络管理员设置，本机无法列出完整名单。",
                           L"Your network administrator sets who can view or edit. This PC cannot show the "
                           L"complete list."));
        SetDlgItemTextW(h, IDOK, s->rename ? tr(L"保存", L"Save") : tr(L"开始共享", L"Share"));
        SetDlgItemTextW(h, IDCANCEL, tr(L"取消", L"Cancel"));
        if(s->stop){
            SetDlgItemTextW(h,TD_FORM_TITLE,tr(L"停止共享？",L"Stop sharing?"));
            SetDlgItemTextW(h,TD_HINT,tr(L"目录和文件会保留在本机。",L"The folder and files remain on this computer."));
            SetDlgItemTextW(h,IDOK,tr(L"停止共享",L"Stop sharing"));
            ShowWindow(GetDlgItem(h,TD_NAME),SW_HIDE);ShowWindow(GetDlgItem(h,TD_LABEL),SW_HIDE);
            SetFocus(GetDlgItem(h,IDCANCEL));return FALSE;
        }
        SendDlgItemMessageW(h, TD_NAME, EM_SETLIMITTEXT, 128, 0);
        SetDlgItemTextW(h, TD_NAME, s->name.c_str());
        SetFocus(GetDlgItem(h, TD_NAME));
        SendDlgItemMessageW(h, TD_NAME, EM_SETSEL, 0, -1);
        return FALSE;
    }
    if (!s)
        return FALSE;
    if(m==WM_SIZE){
        RECT r{};GetClientRect(h,&r);int scale=GetDpiForWindow(h);
        auto px=[&](int n){return MulDiv(n,scale,96);};int x=px(26),w=std::max(px(145),int(r.right)-2*x);
        auto put=[&](int id,int left,int top,int width,int height){MoveWindow(GetDlgItem(h,id),left,px(top),width,px(height),TRUE);};
        put(TD_FORM_TITLE,x,23,w,43);put(TD_PATH,x,79,w,34);put(TD_LABEL,x,126,w,24);
        put(TD_NAME,x,153,w,34);put(TD_HINT,x,198,w,62);put(IDOK,x,272,px(99),40);put(IDCANCEL,x+px(110),272,px(99),40);
        return TRUE;
    }
    if (m == WM_SETTINGCHANGE || m == WM_THEMECHANGED) s->look.apply(h);
    if (m == WM_CLOSE || (m == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
        doneForm(h, IDCANCEL);
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(wp) == IDOK) {
        if(s->stop){doneForm(h,IDOK);return TRUE;}
        wchar_t n[130]{};
        GetDlgItemTextW(h, TD_NAME, n, 130);
        if (!goodName(n)) {
            SetDlgItemTextW(h, TD_HINT,
                            tr(L"请输入小写英文名称，可含数字、空格、下划线和括号。",
                               L"Use lowercase letters, digits, spaces, underscores or parentheses."));
            SetFocus(GetDlgItem(h, TD_NAME));
            MessageBeep(MB_ICONWARNING);
            return TRUE;
        }
        s->name = n;
        doneForm(h, IDOK);
        return TRUE;
    }
    return s->look.paint(h, m, wp, lp);
}
struct Result {
    string scope;
    std::atomic<bool> done{false};
    Backend kind = Backend::Unavailable;
    vector<Share> shares;
    wstring note;
    bool listed = false, reading = false, capsKnown = false, access = false, share = false;
    wstring openPath;
};
struct State {
    bool fixture = false, capsKnown = false, mayShare = false, mayAccess = false;
    ULONGLONG lastCheck=0;
    bool guide() const {return capsKnown && !mayShare && !mayAccess;}
    bool workspace() const {return capsKnown && (mayShare || mayAccess);}
    Look look;
    HINSTANCE resources{};
    SIZE size{}, outer{};

    string scope;
    Backend shown = Backend::Unavailable;
    vector<Share> shares;
    vector<wstring> letters;
    std::shared_ptr<Result> job;
};
void set(HWND h, int id, const wchar_t *text) {
    SetDlgItemTextW(h, id, text);
    InvalidateRect(GetDlgItem(h,id),nullptr,FALSE);
}
void drives(HWND h, State &s) {
    wchar_t previous[80]{}; GetDlgItemTextW(h, TD_DRIVES,previous,80);
    wstring current=wstring(previous).substr(0,2);
    s.letters.clear(); int keep=-1, oursIndex=-1, preferred=-1; DWORD used=GetLogicalDrives();
    for(int i=3;i<26;++i){
        wstring d(1,wchar_t(L'A'+i));d+=L':';bool mine=owned(d);
        if(!mine && (used&(1u<<i)))continue;
        int idx=(int)s.letters.size();
        s.letters.push_back(d+(mine?msg(L" · 已挂载",L" · mounted"):L""));
        if(d==current)keep=idx;
        if(mine && oursIndex<0)oursIndex=idx;
        if(i==19)preferred=idx;
    }
    int index=keep>=0?keep:oursIndex>=0?oursIndex:preferred>=0?preferred:0;
    set(h,TD_DRIVES,s.letters.empty()?tr(L"无可用盘符",L"No letters"):s.letters[index].c_str());
}
void chooseLetter(HWND h,State &s){
    if(s.letters.empty())return;
    flyout::Rows options;
    wchar_t selected[80]{};GetDlgItemTextW(h,TD_DRIVES,selected,80);
    for(size_t i=0;i<s.letters.size();++i)options.push_back({UINT(i+1),s.letters[i]==selected?flyout::Kind::Checked:flyout::Kind::Drive,s.letters[i],L""});
    RECT box{};GetWindowRect(GetDlgItem(h,TD_DRIVES),&box);
    int pick=flyout::show(h,{box.left,box.bottom},options);
    if(pick>0 && (size_t)pick<=s.letters.size())set(h,TD_DRIVES,s.letters[pick-1].c_str());
}
void layout(HWND h,State &s) {
    if(!s.size.cx)return;
    RECT area{},unit{0,0,1000,1000};GetClientRect(h,&area);MapDialogRect(h,&unit);
    if(!unit.right||!unit.bottom)return;
    int width=MulDiv(area.right,1000,unit.right);
    if(s.workspace()){if(!s.mayShare)s.look.remote=true;else if(!s.mayAccess)s.look.remote=false;}
    bool wide=width>=402,remote=s.look.remote,has=!s.shares.empty();s.look.wide=wide;
    bool narrow=MulDiv(area.right,96,GetDpiForWindow(h))<440;
    int insetPx=MulDiv(narrow?12:24,GetDpiForWindow(h),96);
    int x=MulDiv(insetPx,1000,unit.right),body=std::max(60,width-2*x),end=x+body;
    int setup;bool changed=false;
    auto put=[&](int id,int l,int t,int w,int ht){RECT r{l,t,l+w,t+ht};MapDialogRect(h,&r);
        auto child=GetDlgItem(h,id);RECT old{};GetWindowRect(child,&old);MapWindowPoints(nullptr,h,(POINT*)&old,2);
        if(!EqualRect(&old,&r)){changed=true;SetWindowPos(child,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,
            SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOCOPYBITS|SWP_NOREDRAW);}};
    auto show=[&](int id,bool visible){auto child=GetDlgItem(h,id);if(bool(GetWindowLongPtrW(child,GWL_STYLE)&WS_VISIBLE)!=visible){
        changed=true;SetWindowPos(child,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW|
            (visible?SWP_SHOWWINDOW:SWP_HIDEWINDOW));}};
    bool guide=s.guide();bool prior=GetPropW(h,L"TailNova.SetupOnly")!=nullptr;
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
    for(int id:{TD_TITLE,TD_MESSAGE})show(id,true);
    for(int id:{TD_RULE,TD_INTRO,TD_CONSOLE,TD_POLICY})show(id,false);
    show(TD_LOCAL_TAB,s.mayShare);show(TD_REMOTE_TAB,s.mayAccess);
    for(int id:{TD_RAIL_CAP,TD_KICKER,TD_PRODUCT,IDCANCEL})show(id,false);
    int half=std::min(94,(body-3)/2);
    put(TD_LOCAL_TAB,x,2,half,25);put(TD_REMOTE_TAB,s.mayShare?x+half+3:x,2,half,25);
    const auto dx=[&](int n){return MulDiv(MulDiv(n,dpi,96),1000,unit.right);};
    const auto dy=[&](int n){return MulDiv(MulDiv(n,dpi,96),1000,unit.bottom);};
    const int bh=dy(36),gap=dy(8),buttonW=std::min(body,dx(chinese?122:142)),mountW=std::min(body,dx(chinese?126:150));
    const int titleY=2+25+dy(12);
    show(TD_OWN,false);show(TD_NETWORK,false);show(TD_HINT,false);show(TD_NET_HINT,remote);
    show(TD_EMPTY,!remote&&!has);show(TD_LIST,!remote&&has);show(TD_SHARE,!remote);show(TD_OPEN,remote);
    show(TD_RENAME,false);show(TD_REMOVE,false);show(TD_MAP_LABEL,remote);
    const bool advanced=remote&&s.look.mounts;
    for(int id:{TD_DRIVES,TD_MOUNT,TD_UNMOUNT})show(id,advanced);
    put(TD_TITLE,x,titleY,remote?body:std::max(1,body-buttonW-gap),bh);
    put(TD_SHARE,end-buttonW,titleY,buttonW,bh);
    const int contentTop=titleY+bh+gap;
    RECT view{};GetClientRect(GetAncestor(h,GA_ROOT),&view);
    int rowPx=MulDiv(57,dpi,96);auto list=GetDlgItem(h,TD_LIST);
    if((int)SendMessageW(list,LB_GETITEMHEIGHT,0,0)!=rowPx)SendMessageW(list,LB_SETITEMHEIGHT,0,rowPx);
    int wanted=std::max(1,(int)std::min<size_t>(s.shares.size(),5))*dy(57)+2;
    int listHeight=std::max(dy(57),std::min(wanted,std::max(dy(57),MulDiv(view.bottom,1000,unit.bottom)/2)));
    put(TD_LIST,x,contentTop,body,listHeight);put(TD_EMPTY,x,contentTop,body,dy(72));
    const int netHintH=dy(narrow?38:23),browseY=contentTop+netHintH+gap;
    put(TD_NET_HINT,x,contentTop,body,netHintH);put(TD_OPEN,x,browseY,buttonW,bh);
    const int disclosureY=browseY+bh+gap;put(TD_MAP_LABEL,x,disclosureY,mountW,bh);
    int slot=std::min(76,(body-8)/3),toolsY=disclosureY+bh+gap;
    put(TD_DRIVES,x,toolsY,slot,21);put(TD_MOUNT,x+slot+4,toolsY,slot,21);put(TD_UNMOUNT,x+2*(slot+4),toolsY,slot,21);
    setup=(remote?(advanced?toolsY+21:disclosureY+bh):contentTop+(has?listHeight:dy(72)))+gap;
    int y=setup;
    int notice=narrow?31:17;put(TD_MESSAGE,x,y+2,body,notice);
    RECT extent{0,0,1,y+notice+7};MapDialogRect(h,&extent);
    int dip=MulDiv(extent.bottom,96,GetDpiForWindow(h));
    // Only changed geometry/visibility needs a full repaint, especially when
    // the setup guide is already visible and a background check completes.
    finishLayout(dip);

}
void busy(HWND h, bool yes) {
    for (int id : {TD_MOUNT, TD_OPEN, TD_UNMOUNT, TD_LIST, TD_DRIVES})
        EnableWindow(GetDlgItem(h, id), !yes);
    bool selected = SendDlgItemMessageW(h, TD_LIST, LB_GETCURSEL, 0, 0) != LB_ERR;
    for (int id : {TD_RENAME, TD_REMOVE})
        EnableWindow(GetDlgItem(h, id), !yes && selected);
}
void run(HWND h, State &s, int action, wstring old = {}, wstring name = {}, wstring path = {},
         wstring d = {},wstring expectedRow = {}) {
    if (s.job)
        return;
    auto r = s.job = std::make_shared<Result>();
    if(action==TD_REFRESH){r->reading=true;s.lastCheck=GetTickCount64();}
    auto shown = s.shown;
    auto shownScope = s.scope;
    busy(h, true);
    set(h, TD_MESSAGE, action==TD_REFRESH&&!s.capsKnown?ui::share::checking.get():tr(L"处理中…", L"Working…"));
    std::thread([=] {
        try {
            auto kind = activeBackend();
            r->kind = kind;
            if (action == TD_OPEN || action == TD_MOUNT || action == TD_UNMOUNT) {
                if (action != TD_OPEN && !letter(d))
                    fail(msg(L"请选择盘符。", L"Choose a drive letter."));
                if (action != TD_UNMOUNT) {
                    auto n = driveState(kind);
                    if (kind != shown || n.identity != shownScope)
                        fail(msg(L"服务已切换，请刷新。", L"Backend changed. Refresh first."));
                    if (action != TD_OPEN || n.driveCapsKnown)
                        requireDrive(n, false);
                    webClient(h);
                    if (scopeOf(kind) != shownScope)
                        fail(msg(L"账号已切换，请刷新。", L"Account changed. Refresh first."));
                    if (action == TD_OPEN) {
                        if (path.rfind(wstring(rootUNC) + L"\\", 0) != 0)
                            fail(msg(L"请选择共享文件夹。", L"Select a shared folder."));
                        r->openPath = path;
                        r->done = true;
                        return;
                    }
                    if (owned(d) || (GetLogicalDrives() & (1u << (d[0] - L'A'))))
                        fail(msg(L"盘符已占用。", L"Drive letter is already in use."));
                    NETRESOURCEW resource{};
                    resource.dwType = RESOURCETYPE_DISK;
                    resource.lpLocalName = (wchar_t *)d.c_str();
                    resource.lpRemoteName = (wchar_t *)rootUNC;
                    DWORD e = WNetAddConnection2W(&resource, nullptr, nullptr, CONNECT_TEMPORARY);
                    if (e)
                        fail(msg(L"无法挂载，请检查 Windows WebClient 与 Taildrive 策略。",
                                 L"Cannot mount. Check Windows WebClient and Taildrive policy.") +
                             L"\n" + osError(e));
                } else {
                    if (!owned(d))
                        fail(msg(L"不是 Taildrive 挂载。", L"This is not a Taildrive mount."));
                    DWORD e = WNetCancelConnection2W(d.c_str(), 0, FALSE);
                    if (e)
                        fail(osError(e));
                }
                r->note =
                    action == TD_MOUNT ? msg(L"已挂载：", L"Mounted: ") + d : msg(L"已卸载。", L"Unmounted.");
            } else {
                r->reading = true;
                auto n = driveState(kind);
                r->scope = n.identity;
                r->capsKnown = n.driveCapsKnown;
                r->access = n.driveAccess;
                r->share = n.driveShare;
                if(action==TD_REFRESH && (!n.driveCapsKnown||!n.driveShare)){r->done=true;return;}
                requireDrive(n,true);
                if (action != TD_REFRESH) {
                    if (kind != shown || r->scope != shownScope)
                        fail(msg(L"服务已切换，请刷新。", L"Backend changed. Refresh first."));
                    auto before = parse(command(kind, {L"list"}));
                    bool exists = false;
                    for (auto &e : before) {
                        if (e.name == old && e.line==expectedRow)
                            exists = true;
                        if ((action == TD_SHARE || action == TD_RENAME) && e.name == name)
                            fail(msg(L"共享名已被使用。", L"That share name is already in use."));
                    }
                    if (action != TD_SHARE && !exists)
                        fail(msg(L"共享已不存在。", L"Share no longer exists."));
                    if (scopeOf(kind) != shownScope)
                        fail(msg(L"账号已切换，请刷新。", L"Account changed. Refresh first."));
                    if (action == TD_SHARE)
                        command(kind, {L"share", name, path});
                    else if (action == TD_RENAME)
                        command(kind, {L"rename", old, name});
                    else
                        command(kind, {L"unshare", old});
                }
                r->shares = parse(command(kind, {L"list"}));
                if (scopeOf(kind) != r->scope)
                    fail(msg(L"账号已切换，请刷新。", L"Account changed. Refresh first."));
                r->listed = true;
                r->note = (kind == Backend::Official ? msg(L"官方 Tailscale", L"Official Tailscale")
                                                     : msg(L"自带内核", L"Bundled core")) +
                          L" · " + std::to_wstring(r->shares.size()) +
                          msg(L" 个我共享的文件夹", L" local shares");
            }
        } catch (const wstring &e) {
            r->note = e;
        } catch (...) {
            r->note = msg(L"无法访问 Taildrive，请检查服务及权限。",
                          L"Cannot access Taildrive. Check the service and permissions.");
        }
        r->done = true;
    }).detach();
}
// A list row owns its menu; changing the selection is never an action by itself.
int folderAt(HWND list,POINT pt){
    auto hit=SendMessageW(list,LB_ITEMFROMPOINT,0,MAKELPARAM(pt.x,pt.y));if(HIWORD(hit))return -1;
    RECT row{};int i=LOWORD(hit);return SendMessageW(list,LB_GETITEMRECT,i,(LPARAM)&row)!=LB_ERR&&PtInRect(&row,pt)?i:-1;
}
void folderMenu(HWND list,int row,POINT screen){
    HWND h=GetParent(list);auto s=(State*)GetWindowLongPtrW(h,DWLP_USER);
    if(!s||s->job||!s->mayShare||row<0||size_t(row)>=s->shares.size())return;
    const auto item=s->shares[row];const auto scope=s->scope;auto backend=s->shown;
    SendMessageW(list,LB_SETCURSEL,row,0);SetFocus(list);InvalidateRect(list,nullptr,FALSE);
    auto cmd=flyout::show(h,screen,{{TD_RENAME,flyout::Kind::Edit,ui::share::rename.get(),L"F2"},
                                     {TD_REMOVE,flyout::Kind::Stop,ui::share::stop.get(),L"Del"}});
    if((cmd!=TD_RENAME&&cmd!=TD_REMOVE)||!IsWindow(list)||s->job||scope!=s->scope||backend!=s->shown)return;
    if(size_t(row)>=s->shares.size()||s->shares[row].line!=item.line)return;
    SendMessageW(list,LB_SETCURSEL,row,0);SendMessageW(h,WM_COMMAND,cmd,0);
}
LRESULT CALLBACK folderKeys(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    auto chosen=[&]{return int(SendMessageW(w,LB_GETCURSEL,0,0));};
    if(m==WM_CONTEXTMENU){
        POINT p{(short)LOWORD(lp),(short)HIWORD(lp)};int i=-1;
        if(p.x==-1&&p.y==-1){i=chosen();RECT r{};if(i<0||SendMessageW(w,LB_GETITEMRECT,i,(LPARAM)&r)==LB_ERR)return 0;
            p={r.right-MulDiv(32,GetDpiForWindow(w),96),(r.top+r.bottom)/2};ClientToScreen(w,&p);
        }else{POINT local=p;ScreenToClient(w,&local);i=folderAt(w,local);}
        folderMenu(w,i,p);return 0;
    }
    if(m==WM_LBUTTONUP){
        POINT p{(short)LOWORD(lp),(short)HIWORD(lp)};int i=folderAt(w,p);RECT r{};GetClientRect(w,&r);
        if(i>=0&&chosen()==i&&p.x>=r.right-MulDiv(42,GetDpiForWindow(w),96)){
            auto result=DefSubclassProc(w,m,wp,lp);ClientToScreen(w,&p);folderMenu(w,i,p);return result;}
    }
    if(m==WM_KEYDOWN && (wp==VK_F2||wp==VK_DELETE)&&chosen()>=0){
        SendMessageW(GetParent(w),WM_COMMAND,wp==VK_F2?TD_RENAME:TD_REMOVE,0);return 0;
    }
    if(m==WM_NCDESTROY)RemoveWindowSubclass(w,folderKeys,id);
    return DefSubclassProc(w,m,wp,lp);
}
void drawFolder(HWND h,State& s,const DRAWITEMSTRUCT& d){
    if(!s.look.hc&&!s.look.noHardware&&d.itemID<s.shares.size())try{
        if(!s.look.surface)s.look.surface=std::make_unique<DriveSurface>();
        auto& item=s.shares[d.itemID];
        s.look.surface->fileRow(h,d,s.look.c,item.name,item.path,true);return;
    }catch(...){s.look.surface.reset();s.look.noHardware=true;}
    HDC dc=d.hDC;int saved=SaveDC(dc);const RECT r=d.rcItem;auto px=[&](int n){return MulDiv(n,GetDpiForWindow(h),96);};
    bool sel=d.itemState&ODS_SELECTED,hc=s.look.hc;auto c=s.look.c;
    COLORREF bg=hc?GetSysColor(sel?COLOR_HIGHLIGHT:COLOR_WINDOW):Look::rgb(sel?c.tint:c.bg);
    COLORREF ink=hc?GetSysColor(sel?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT):Look::rgb(c.ink);
    auto brush=CreateSolidBrush(bg);FillRect(dc,&r,brush);DeleteObject(brush);
    if(d.itemID<s.shares.size()){
        const auto& item=s.shares[d.itemID];SetBkMode(dc,TRANSPARENT);SetTextColor(dc,ink);
        auto pen=CreatePen(PS_SOLID,std::max(1,px(1)),ink);SelectObject(dc,pen);SelectObject(dc,GetStockObject(NULL_BRUSH));
        int x=r.left+px(12),y=(r.top+r.bottom)/2-px(7);
        POINT glyph[]={{x,y},{x+px(7),y},{x+px(10),y+px(3)},{x+px(19),y+px(3)},{x+px(19),y+px(14)},{x,y+px(14)},{x,y}};
        Polyline(dc,glyph,7);RECT name{r.left+px(44),r.top+px(4),r.right-px(44),r.top+px(29)};
        if(s.look.heading)SelectObject(dc,s.look.heading);
        DrawTextW(dc,item.name.c_str(),-1,&name,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        if(s.look.body)SelectObject(dc,s.look.body);
        SetTextColor(dc,hc?ink:Look::rgb(c.muted));
        RECT path{name.left,r.top+px(27),name.right,r.bottom-px(4)};
        DrawTextW(dc,item.path.c_str(),-1,&path,DT_SINGLELINE|DT_VCENTER|DT_PATH_ELLIPSIS|DT_NOPREFIX);
        SetDCBrushColor(dc,ink);SelectObject(dc,GetStockObject(DC_BRUSH));SelectObject(dc,GetStockObject(NULL_PEN));
        int cy=(r.top+r.bottom)/2;for(int k=-1;k<=1;++k){int cx=r.right-px(21)+k*px(5);Ellipse(dc,cx-px(1),cy-px(1),cx+px(2),cy+px(2));}
        if(d.itemState&ODS_FOCUS && desktopFocusCue(d.hwndItem,d.itemState,hc))DrawFocusRect(dc,&r);
        SetDCPenColor(dc,hc?ink:Look::rgb(c.line));SelectObject(dc,GetStockObject(DC_PEN));
        MoveToEx(dc,r.left+px(4),r.bottom-1,nullptr);LineTo(dc,r.right-px(4),r.bottom-1);RestoreDC(dc,saved);DeleteObject(pen);return;
    }
    RestoreDC(dc,saved);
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
                                       {TD_LOCAL_TAB, L"我共享的"}, {TD_REMOTE_TAB, L"共享给我的"},
                                       {TD_MAP_LABEL, L"网络驱动器选项"},
                                       {TD_HINT, L"只有你主动选择的目录才会出现在这里。"},
                                       {TD_EMPTY, L"尚未共享任何文件夹"},
                                       {TD_NET_HINT, L"点「浏览共享」选择电脑和文件夹。映射盘符是可选操作。"},
                                       {TD_SHARE, L"选择文件夹…"},
                                       {TD_RENAME, L"重命名"},
                                       {TD_REMOVE, L"停止共享"},
                                       {TD_INTRO, L"首次设置"},
                                       {TD_CONSOLE,ui::share::policyUrl},
                                       {TD_NETWORK, L"浏览其他设备"},
                                       {TD_MOUNT, L"映射盘符"},
                                       {TD_OPEN, L"浏览共享"},
                                       {TD_UNMOUNT, L"断开映射"},
                                       {IDCANCEL, L"关闭"}})
                    set(h, id, txt);
            }
            for(auto [id, label]: {std::pair<int,ui::Label>{TD_LOCAL_TAB,ui::share::local},{TD_REMOTE_TAB,ui::share::remote},
                {TD_SHARE,ui::share::add},{TD_OPEN,ui::share::browse},{TD_MAP_LABEL,ui::share::mounts},
                {TD_RENAME,ui::share::rename},{TD_REMOVE,ui::share::stop},{TD_INTRO,ui::share::firstRun}})set(h,id,label.get());
            set(h,TD_CONSOLE,ui::share::policyUrl);set(h,TD_NET_HINT,ui::share::networkHint.get());set(h,TD_EMPTY,ui::share::noFolders.get());
            createPolicyEditor(h);set(h,TD_POLICY,policyText().c_str());
            if(!s->capsKnown)set(h,TD_MESSAGE,ui::share::checking.get());
            SetWindowSubclass(GetDlgItem(h,TD_LIST),folderKeys,1,0);
            SetWindowSubclass(GetDlgItem(h,TD_POLICY),policyKeys,1,0);
            RECT rc;
            GetClientRect(h, &rc);
            s->size = {rc.right, rc.bottom};
            GetWindowRect(h, &rc);
            s->outer = {rc.right - rc.left, rc.bottom - rc.top};
            s->look.apply(h);
            layout(h,*s);
            busy(h, false);
            if (!s->fixture) {
                drives(h,*s);
                SetTimer(h, 1, 100, nullptr);
                run(h, *s, TD_REFRESH);
            }
            return TRUE;
        }
        if (!s)
            return FALSE;
        if (m == WM_ERASEBKGND && !s->look.hc) {
            HDC dc=(HDC)wp;RECT pane{};GetClientRect(h,&pane);
            int saved=SaveDC(dc);SetDCBrushColor(dc,Look::rgb(s->look.c.bg));FillRect(dc,&pane,(HBRUSH)GetStockObject(DC_BRUSH));
            RestoreDC(dc,saved);return TRUE;
        }
        if (m == WM_SIZE) {
            if(auto f=(HWND)GetPropW(h,activeForm)){sizeForm(h,f);return TRUE;}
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
            if(wp){s->shares={{L"photos",L"photos  D:\\Media\\Photos",L"D:\\Media\\Photos"},
                              {L"projects",L"projects  D:\\Work\\Projects",L"D:\\Work\\Projects"}};
                for(auto& e:s->shares)SendDlgItemMessageW(h,TD_LIST,LB_ADDSTRING,0,(LPARAM)e.line.c_str());}
            layout(h,*s);return TRUE;
        }
        if(m==TN_DRIVE_FIXTURE_POLICY && s->fixture){
            s->capsKnown=true;s->mayAccess=bool(wp&1);s->mayShare=bool(wp&2);layout(h,*s);return TRUE;
        }
#endif
        if(m==TN_DRIVE_CHECK || (m==WM_TIMER && !s->job && !s->fixture && !s->workspace() && GetTickCount64()-s->lastCheck>8000 &&
                IsWindowVisible(h) && GetForegroundWindow()==GetAncestor(h,GA_ROOT))){
            if(!s->fixture && !s->job && !GetPropW(h,activeForm))run(h,*s,TD_REFRESH);
            return TRUE;
        }
        if (m == WM_TIMER && s->job && s->job->done) {
            auto r = std::move(s->job);
            if (r->reading) {
                s->capsKnown = r->capsKnown;
                s->mayShare = r->share;
                s->mayAccess = r->access;
                if(s->workspace()){if(!s->mayShare)s->look.remote=true;else if(!s->mayAccess)s->look.remote=false;
                    set(h,TD_TITLE,s->look.remote?ui::share::networkFolders.get():ui::share::folders.get());}
                s->shown = r->kind;
                s->scope = r->scope;
                set(h, TD_NET_HINT,
                    r->capsKnown && !r->access
                        ? tr(L"本机尚未开通共享访问。",
                             L"Shared folder access is not enabled on this PC.")
                        : ui::share::networkHint.get());
                if(!r->listed)r->shares.clear();
                if(s->shares!=r->shares){
                    s->shares=std::move(r->shares);
                    SendDlgItemMessageW(h,TD_LIST,LB_RESETCONTENT,0,0);
                    for(auto& e:s->shares)SendDlgItemMessageW(h,TD_LIST,LB_ADDSTRING,0,(LPARAM)e.line.c_str());
                    InvalidateRect(GetDlgItem(h,TD_LIST),nullptr,TRUE);
                }
            }
            busy(h, false);
            if (r->reading && !r->listed)
                set(h, TD_EMPTY,
                    r->capsKnown && !r->share
                        ? tr(L"这台电脑尚未开通文件夹共享", L"Folder sharing is not enabled on this computer")
                        : tr(L"无法读取我共享的文件夹", L"Could not load local shares"));
            else if (r->listed)
                set(h, TD_EMPTY, ui::share::noFolders.get());
            drives(h,*s);
            set(h, TD_MESSAGE, r->reading&&!s->capsKnown?ui::share::permissionsUnknown.get():r->note.c_str());
            layout(h,*s);
            if (!r->openPath.empty() && (INT_PTR)ShellExecuteW(h, L"open", r->openPath.c_str(), nullptr,
                                                               nullptr, SW_SHOWNORMAL) <= 32)
                set(h, TD_MESSAGE, tr(L"无法打开 Taildrive。", L"Could not open Taildrive."));
            return TRUE;
        }
        if (m == WM_CLOSE || (m == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
            if (s->job) {
                MessageBeep(MB_ICONINFORMATION);
                return TRUE;
            }
            KillTimer(h, 1);
            if(auto form=(HWND)GetPropW(h,activeForm))doneForm(form,IDCANCEL);
            else SetFocus(GetAncestor(h,GA_ROOT));
            return TRUE;
        }
        if (m == WM_SETTINGCHANGE || m == WM_THEMECHANGED)
            s->look.apply(h);
        if (m != WM_COMMAND)
            return s->look.paint(h, m, wp, lp);
        if (LOWORD(wp) == TD_LOCAL_TAB || LOWORD(wp) == TD_REMOTE_TAB) {
            if(!s->workspace() || (LOWORD(wp)==TD_LOCAL_TAB?!s->mayShare:!s->mayAccess))return TRUE;
            s->look.remote = LOWORD(wp) == TD_REMOTE_TAB;
            set(h,TD_TITLE,s->look.remote?ui::share::networkFolders.get():ui::share::folders.get());
            layout(h,*s);
            return TRUE;
        }
        if(LOWORD(wp)==TD_MAP_LABEL){
            if(!s->workspace()||!s->mayAccess)return TRUE;
            s->look.mounts=!s->look.mounts;layout(h,*s);InvalidateRect(GetDlgItem(h,TD_MAP_LABEL),nullptr,TRUE);return TRUE;
        }
        if (LOWORD(wp) == TD_CONSOLE) {
            if ((INT_PTR)ShellExecuteW(h, L"open", ui::share::policyUrl, nullptr, nullptr, SW_SHOWNORMAL) <= 32)
                set(h, TD_MESSAGE, (wstring(tr(L"请在浏览器打开：", L"Open in your browser: ")) + ui::share::policyUrl).c_str());
            return TRUE;
        }
        if (s->job && LOWORD(wp) != TD_SHARE)
            return FALSE;
        int id = LOWORD(wp);
        if(id==TD_DRIVES){chooseLetter(h,*s);return TRUE;}
        int idx = (int)SendDlgItemMessageW(h, TD_LIST, LB_GETCURSEL, 0, 0);
        wstring old = idx >= 0 && idx < (int)s->shares.size() ? s->shares[idx].name : L"";
        if (id == TD_LIST && HIWORD(wp) == LBN_SELCHANGE) {
            busy(h, false);
            return TRUE;
        }
        const bool localAction=id==TD_SHARE||id==TD_RENAME||id==TD_REMOVE;
        const bool remoteAction=id==TD_OPEN||id==TD_MOUNT||id==TD_UNMOUNT;
        if((localAction&&(!s->capsKnown||!s->mayShare))||(remoteAction&&(!s->capsKnown||!s->mayAccess))){
            set(h,TD_MESSAGE,denied(localAction).c_str());return TRUE;
        }
        if (id == TD_REFRESH) {
            run(h, *s, id);
            return TRUE;
        }
        if (id == TD_SHARE || id == TD_RENAME || id == TD_REMOVE) {
            const wstring expectedRow=idx>=0 && size_t(idx)<s->shares.size()?s->shares[idx].line:L"";
            wstring n;
            if (id != TD_SHARE && old.empty())
                fail(msg(L"请先选择我共享的文件夹。", L"Select a local share first."));
            wstring p;
            if (id == TD_SHARE) {
                try {
                    p = localFolder(h);
                } catch (const Error &) {
                    auto error = tr(L"Windows 未能打开系统文件夹选择器。",
                                    L"Windows could not open its folder picker.");
                    modernPrompt(h, error, L"TailNova", MB_ICONERROR);
                    fail(error);
                }
                if (p.empty())
                    return TRUE;
            }
            if (id != TD_REMOVE) {
                const auto observed = s->scope;
                NameForm form{id == TD_SHARE ? p : old, id == TD_SHARE ? guessName(p) : old, id == TD_RENAME};
                INT_PTR answer =
                    inlineForm(s->resources,TD_EDIT,h,editName, (LPARAM)&form);
                if (answer == -1)
                    fail(osError(GetLastError()));
                if (answer != IDOK)
                    return TRUE;
                if (s->job || observed.empty() || s->scope != observed)
                    fail(msg(L"当前连接尚未就绪或已切换，请刷新后再共享。",
                             L"Connection is not ready or changed. Refresh and try again."));
                n = form.name;
            } else {
                auto observed=s->scope;
                NameForm form{old,L"",false};form.stop=true;
                if(inlineForm(s->resources,TD_EDIT,h,editName,(LPARAM)&form)!=IDOK)return TRUE;
                if(s->job||observed.empty()||s->scope!=observed)fail(msg(L"连接已变化，请刷新。",L"Connection changed. Refresh first."));
            }
            run(h, *s, id, old, n, p,L"",expectedRow);
            return TRUE;
        }
        if (id == TD_MOUNT || id == TD_UNMOUNT || id == TD_OPEN) {
            wchar_t b[80]{};
            GetDlgItemTextW(h, TD_DRIVES, b, 80);
            wstring d = wstring(b).substr(0, 2);
            wstring selected;
            if (id == TD_OPEN) {
                if (s->scope.empty())
                    fail(msg(L"请先连接网络，再点刷新。", L"Connect to your network, then refresh."));
                BrowseForm bform{s->shown, s->scope};
                auto result =
                    inlineForm(s->resources,TD_BROWSE,h,browseView, (LPARAM)&bform);
                if (result == -1)
                    fail(osError(GetLastError()));
                if (result != IDOK || bform.selected.empty())
                    return TRUE;
                selected = bform.selected;
            }
            run(h, *s, id, L"", L"", selected, d);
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
    // the mere existence of a login must not start a service or map a drive.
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
    require(letter(L"T:") && !letter(L"Z:/") && isTaildriveRoot(rootUNC) &&
            !isTaildriveRoot(wstring(rootUNC) + L"\\foreign"));
    auto v = parse(L"name      path       as\n------    -------    --\nsets 2    C:\\Data    \n");
    require(v.size() == 1 && v[0].name == L"sets 2");
    for (const wstring &p : {wstring(L"C:\\path with space\\"), wstring(L"ü #a & b"), wstring(L"x\"y")}) {
        int n = 0;
        auto cmd = L"test " + quoted(p);
        auto av = CommandLineToArgvW(cmd.c_str(), &n);
        require(av && n == 2 && p == av[1]);
        LocalFree(av);
    }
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
    auto browse=CreateDialogParamW(module,MAKEINTRESOURCEW(TD_BROWSE),fixtureHost,[](HWND,UINT,WPARAM,LPARAM)->INT_PTR{return FALSE;},0);
    require(browse && GetDlgItem(browse, TD_ITEMS));
    {
       BrowseForm f{Backend::Unavailable,"test"};Handle writer;
       require(CreatePipe(&f.child.output.h,&writer.h,nullptr,0));
       for (const string &frame: {string("list 1\nChoose a share\nMy movies\n"), string("empty 0\nNo visible shares\n")}) {
           writeAll(writer,frame.data(),frame.size());f.waiting=true;
           readBrowser(browse,f,[](const BrowseForm &){});
           require(!f.waiting && f.options.size()==(f.frame=="list"?1:0));
           require((IsWindowEnabled(GetDlgItem(browse,IDOK))!=FALSE)==(f.frame=="list"));
       }
    }
    for(auto size:{SIZE{280,285},SIZE{320,460},SIZE{950,360}}){
        auto dpi=GetDpiForWindow(browse);
        SetWindowPos(browse,nullptr,0,0,MulDiv(size.cx,dpi,96),MulDiv(size.cy,dpi,96),SWP_NOZORDER|SWP_NOACTIVATE);
        layoutBrowser(browse);int previous=0;RECT list{},client{};GetClientRect(browse,&client);
        GetWindowRect(GetDlgItem(browse,TD_ITEMS),&list);MapWindowPoints(nullptr,browse,(POINT*)&list,2);
        for(int id:{TD_BACK,IDOK,IDCANCEL}){RECT button{};GetWindowRect(GetDlgItem(browse,id),&button);MapWindowPoints(nullptr,browse,(POINT*)&button,2);
            require(button.left>=previous && button.right<=client.right && button.right>button.left &&
                    button.top>=list.bottom && button.bottom<=client.bottom);previous=button.right;}
    }
    DestroyWindow(browse);
    State s;
    s.fixture = true;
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
    auto complete=[&](bool known,bool publish,bool access){
        s.job=std::make_shared<Result>();s.job->reading=true;s.job->capsKnown=known;
        s.job->share=publish;s.job->access=access;s.job->listed=known&&publish;s.job->done=true;
        SendMessageW(h,WM_TIMER,1,0);require(!s.job);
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
    for (int id : {TD_SHARE, TD_OPEN, TD_MOUNT}) {
        SendMessageW(h, WM_COMMAND, id, 0);
        wchar_t text[256]{};
        GetDlgItemTextW(h, TD_MESSAGE, text, 256);
        require(wstring(text) == denied(id == TD_SHARE) && !s.job);
    }
    s.capsKnown=s.mayShare=s.mayAccess=true;layout(h,s);
    require(GetDlgItem(h, TD_SHARE) && GetDlgItem(h, TD_UNMOUNT) && GetDlgItem(h, TD_LIST) && s.size.cx > 0);
    if (GetEnvironmentVariableW(L"TN_TEST_SHELL_PICKER", nullptr, 0)) {
        // Capture the real controls before interacting, without switching desktops.
        s.letters={L"T:",L"U:"};set(h,TD_DRIVES,L"T:");
        SetDlgItemTextW(h, TD_MESSAGE,
                        tr(L"官方 Tailscale · 0 个我共享的文件夹", L"Official Tailscale · 0 local shares"));
        for (int view : {0,1,2,3}) {
            int mode = view == 1 ? 1 : 0;
            SendMessageW(h, WM_COMMAND, view >= 2 ? TD_REMOTE_TAB : TD_LOCAL_TAB, 0);
            if (view == 2) {
                // The production root owns the scrollbar. Resize its viewport as well as the child page.
    SetWindowPos(fixtureHost,nullptr,0,0,380,270,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    MINMAXINFO bounds{}; SendMessageW(h,WM_GETMINMAXINFO,0,(LPARAM)&bounds);
                SetWindowPos(h,nullptr,0,0,bounds.ptMinTrackSize.x,bounds.ptMinTrackSize.y,SWP_NOMOVE|SWP_NOZORDER);
            }
            if(view==3)SendMessageW(h,WM_COMMAND,TD_MAP_LABEL,0);
            s.look.apply(h, mode);
            require(s.look.hc || (s.look.c.bg == (mode ? 0u : 0xffffffu) && s.look.c.button == s.look.c.bg));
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
                RECT nav{};GetWindowRect(GetDlgItem(h,view>=2?TD_REMOTE_TAB:TD_LOCAL_TAB),&nav);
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
            Handle file(CreateFileW((fixture + (view == 3 ? L"\\taildrive-drives.png" : view == 2 ? L"\\taildrive-compact.png" : mode ? L"\\taildrive-dark.png" : L"\\taildrive-light.png")).c_str(), GENERIC_WRITE, 0, nullptr,
                                    CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
            require(file);
            writeAll(file, png.png.data(), png.png.size());
        }
        SendMessageW(h,WM_COMMAND,TD_MAP_LABEL,0);
        SendMessageW(h,WM_COMMAND,TD_LOCAL_TAB,0);
        s.look.apply(h);
    }
    require(!GetDlgItem(h, TD_NAME) && !IsWindowEnabled(GetDlgItem(h, TD_REMOVE)));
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
        SendDlgItemMessageW(h, TD_SHARE, BM_CLICK, 0, 0);
        KillTimer(h, timer);
        RemovePropW(h, L"TailNova.PickerTest");
        require(watch.saw && !s.job);
    }
    // Exercise the second step read-only, including validation and cancel.
    NameForm form{L"D:\\OTHER\\BT", L"bt", false};
    HWND name = CreateDialogParamW(module, MAKEINTRESOURCEW(TD_EDIT), h, editName, (LPARAM)&form);
    require(name);
    wchar_t value[64]{};
    GetDlgItemTextW(name, TD_NAME, value, 64);
    require(wstring(value) == L"bt");
    SetDlgItemTextW(name, TD_NAME, L"D:\\OTHER\\BT");
    SendMessageW(name, WM_COMMAND, IDOK, 0);
    require(IsWindow(name) && form.name == L"bt");
    DestroyWindow(name);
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
    require(SetTimer(h,61,30,[](HWND parent,UINT,UINT_PTR timer,DWORD){
        HWND page=(HWND)GetPropW(parent,activeForm);if(!page)return;
        KillTimer(parent,timer);require(GetAncestor(page,GA_ROOT)==GetAncestor(parent,GA_ROOT));
        SetDlgItemTextW(page,TD_NAME,L"sample");SendMessageW(page,WM_COMMAND,IDOK,0);
    }));
    require(inlineForm((HINSTANCE)module,TD_EDIT,h,editName,(LPARAM)&form)==IDOK && form.name==L"sample");
    if (GetEnvironmentVariableW(L"TN_TEST_TAILDRIVE_READONLY", nullptr, 0)) {
        // Exercise the actual read-only refresh path against an explicitly opted-in
        // local daemon; never click Map/Open, start a service or change a share.
        auto current = driveState(activeBackend());
        SendMessageW(h,WM_COMMAND,TD_REFRESH,0);
        require(bool(s.job));
        auto deadline = GetTickCount64() + 20000;
        while (!s.job->done && GetTickCount64() < deadline)
            Sleep(25);
        require(s.job->done && s.job->scope == current.identity);
        SendMessageW(h, WM_TIMER, 1, 0);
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
    auto visible=[&](int id){return (GetWindowLongPtrW(GetDlgItem(h,id),GWL_STYLE)&WS_VISIBLE)!=0;};
    SendMessageW(h,WM_COMMAND,TD_REMOTE_TAB,0); require(visible(TD_OPEN) && !visible(TD_SHARE) && !visible(TD_EMPTY));
    auto measure=[&](int id){RECT r{};GetWindowRect(GetDlgItem(h,id),&r);return r;};
    RECT browseBtn=measure(TD_OPEN),disclosure=measure(TD_MAP_LABEL);
    auto compact=[&](RECT r){return MulDiv(r.right-r.left,96,GetDpiForWindow(h))<=155 && MulDiv(r.bottom-r.top,96,GetDpiForWindow(h))<=38;};
    require(compact(browseBtn)&&compact(disclosure));
    auto root=GetAncestor(h,GA_ROOT);
    desktopInputCue(root,WM_LBUTTONDOWN);require(!desktopFocusCue(GetDlgItem(h,TD_MAP_LABEL),ODS_FOCUS));
    desktopInputCue(root,WM_KEYDOWN);require(desktopFocusCue(GetDlgItem(h,TD_MAP_LABEL),ODS_FOCUS|ODS_NOFOCUSRECT));
    desktopInputCue(root,WM_LBUTTONDOWN);
    for(int pass=0;pass<3;++pass){
        RECT before=measure(TD_MESSAGE);ValidateRect(h,nullptr);
        SendMessageW(h,WM_COMMAND,TD_MAP_LABEL,0);auto after=measure(TD_MESSAGE);require(after.top>before.top);
        RECT dirty{};require(GetUpdateRect(h,&dirty,FALSE));
        MapWindowPoints(nullptr,h,(POINT*)&before,2);require(dirty.top<=before.top && dirty.bottom>=before.bottom);
        SendMessageW(h,WM_COMMAND,TD_MAP_LABEL,0);auto restored=measure(TD_MESSAGE);MapWindowPoints(h,nullptr,(POINT*)&before,2);require(EqualRect(&before,&restored));
    }
    require(!visible(TD_DRIVES));SendMessageW(h,WM_COMMAND,TD_MAP_LABEL,0);require(visible(TD_DRIVES)&&visible(TD_MOUNT));
    SendMessageW(h,WM_COMMAND,TD_MAP_LABEL,0);require(!visible(TD_DRIVES));
    SendMessageW(h,WM_COMMAND,TD_LOCAL_TAB,0); require(visible(TD_SHARE) && !visible(TD_DRIVES));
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
    auto state=std::make_shared<State>();state->fixture=fixture;if(fixture)state->capsKnown=state->mayShare=state->mayAccess=true;state->resources=resources?resources:GetModuleHandleW(nullptr);
    HWND page=CreateDialogParamW(state->resources,MAKEINTRESOURCEW(TD_DIALOG),parent,dialog,(LPARAM)state.get());
    if(page)storage=std::move(state);
    return page;
}
} // namespace tn
