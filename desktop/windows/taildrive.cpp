// SPDX-License-Identifier: BSD-3-Clause
#include "process.hpp"
#include "taildrive_ids.h"
#include "visual.hpp"
#include "taildrive-tutorial.hpp"
#include <atomic>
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
    wstring name, line;
};
vector<Share> parse(const wstring &src) {
    std::wistringstream in(src);
    wstring row;
    std::getline(in, row);
    std::getline(in, row);
    auto width = row.find_first_not_of(L'-');
    if (width == wstring::npos || width < 4 || row.substr(width, 4) != L"    ")
        fail(L"Taildrive: unexpected share list");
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
        out.push_back({n, row});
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
    if (MessageBoxW(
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
struct Look {
    visual::Color c = visual::day;
    HFONT body{}, heading{}, title{};
    bool remote = false, wide = false, mounts = false, hasShares = false;
    std::unique_ptr<DriveSurface> surface;
    bool noHardware=false;
    bool hc = false;
    ~Look() {
        if (title) DeleteObject(title);
        if (heading) DeleteObject(heading);
        if (body) DeleteObject(body);
    }
    void apply(HWND h, int previewMode = -1) {
        HIGHCONTRASTW a{sizeof a};
        hc = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof a, &a, 0) && (a.dwFlags & HCF_HIGHCONTRASTON);
        // Monochrome, without islands of inverse color. System high contrast wins.
        BOOL dark = !hc && (previewMode < 0 ? visual::isDark() : previewMode != 0);
        c = dark ? visual::Color{0x000000,0x000000,0xffffff,0xc7c7c7,0x555555,0xeeeeee,0x242424,
                                  0x000000,0x303030,0xffffff,0xffffff,0xffffff}
                 : visual::Color{0xffffff,0xffffff,0x161616,0x555555,0xd2d2d2,0x333333,0xf0f0f0,
                                  0xffffff,0xebebeb,0x161616,0x161616,0x161616};
        DwmSetWindowAttribute(h, 20, &dark, sizeof dark);
        for (int id : {TD_LIST, TD_ITEMS, TD_NAME, TD_GUIDE_TEXT})
            if (HWND field = GetDlgItem(h, id))
                SetWindowTheme(field, hc ? nullptr : dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        if (!body) {
            LOGFONTW f{};
            if (GetObjectW((HFONT)SendMessageW(h, WM_GETFONT, 0, 0), sizeof f, &f)) {
                lstrcpynW(f.lfFaceName, chinese ? L"Microsoft YaHei UI" : L"Segoe UI", LF_FACESIZE);
                f.lfQuality = CLEARTYPE_QUALITY;
                body = CreateFontIndirectW(&f);
                if (body)
                    for (HWND child = GetWindow(h, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
                        SendMessageW(child, WM_SETFONT, (WPARAM)body, TRUE);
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
        RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    }
    static COLORREF rgb(unsigned v) { return RGB(v >> 16, v >> 8, v); }
    INT_PTR paint(HWND h, UINT m, WPARAM wp, LPARAM lp) {
        if (m == WM_DRAWITEM) {
            auto *p = (DRAWITEMSTRUCT *)lp;
            if (p && !hc && !noHardware && (p->CtlType==ODT_STATIC || p->CtlType==ODT_BUTTON)) {
                try {
                    if (!surface) surface=std::make_unique<DriveSurface>();
                    wchar_t state[256]{}; GetDlgItemTextW(h,TD_EMPTY,state,256);
                    auto detail=p->CtlID==TD_OPEN
                        ? tr(L"选择设备与目录，在资源管理器中打开。",L"Choose a device and folder to open in Explorer.")
                        : (*state ? state : tr(L"选择本机目录；原文件保留在原处。",L"Choose a local folder. Your files stay where they are."));
                    surface->draw(h,*p,c,wide,remote,mounts,p->CtlID==TD_OPEN || !hasShares,detail);
                    return TRUE;
                } catch (...) { surface.reset(); noHardware=true; } // Keep native/remote-session fallback usable.
            }
            if(p && p->CtlType==ODT_STATIC && p->CtlID!=TD_EMPTY && p->CtlID!=TD_RULE){
                RECT r=p->rcItem;HDC dc=p->hDC;int saved=SaveDC(dc);
                auto back=hc?GetSysColor(COLOR_WINDOW):rgb(c.bg);
                SetDCBrushColor(dc,back);FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
                SetBkMode(dc,TRANSPARENT);SetTextColor(dc,hc?GetSysColor(COLOR_WINDOWTEXT):rgb(c.ink));
                auto font=p->CtlID==TD_TITLE && title?title:body;
                if(font)SelectObject(dc,font);
                wchar_t text[768]{};GetWindowTextW(p->hwndItem,text,768);
                DrawTextW(dc,text,-1,&r,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX);RestoreDC(dc,saved);return TRUE;
            }
            if (p && p->CtlType == ODT_STATIC && p->CtlID == TD_RULE) {
                auto brush=CreateSolidBrush(hc ? GetSysColor(COLOR_WINDOWTEXT) : rgb(c.line));
                FillRect(p->hDC,&p->rcItem,brush); DeleteObject(brush); return TRUE;
            }
            if (p && p->CtlType == ODT_STATIC && p->CtlID == TD_EMPTY) {
                auto dc = p->hDC; RECT r = p->rcItem;
                int saved = SaveDC(dc);
                auto tint = hc ? GetSysColor(COLOR_WINDOW) : rgb(c.panel);
                auto edge = hc ? GetSysColor(COLOR_WINDOWTEXT) : rgb(c.line);
                SelectObject(dc, GetStockObject(DC_PEN)); SelectObject(dc, GetStockObject(DC_BRUSH));
                SetDCBrushColor(dc, hc ? tint : rgb(c.bg));
                FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
                auto px = [&](int n) { return MulDiv(n, GetDpiForWindow(h), 96); };
                SetDCPenColor(dc,edge); SetDCBrushColor(dc,tint);
                RoundRect(dc,r.left,r.top,r.right,r.bottom,px(16),px(16));
                int x = (r.left+r.right)/2, y = (r.top+r.bottom)/2-px(9);
                POINT outline[]={{x-px(11),y-px(7)},{x-px(3),y-px(7)},{x,y-px(4)},
                                 {x+px(11),y-px(4)},{x+px(11),y+px(7)},{x-px(11),y+px(7)}};
                SetDCPenColor(dc,hc ? edge : rgb(c.accent));
                SetDCBrushColor(dc,tint); Polygon(dc,outline,6);
                wchar_t label[180]{};
                GetWindowTextW(p->hwndItem,label,180); SetBkMode(dc,TRANSPARENT);
                SetTextColor(dc,hc ? edge : rgb(c.muted));
                if (body) SelectObject(dc,body);
                r.top=y+px(13); r.left+=px(8); r.right-=px(8);
                DrawTextW(dc,label,-1,&r,DT_CENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
                RestoreDC(dc,saved); return TRUE;
            }
            if (!p || p->CtlType != ODT_BUTTON)
                return FALSE;
            HDC dc = p->hDC;
            bool disabled = p->itemState & ODS_DISABLED, down = p->itemState & ODS_SELECTED;
            bool primary = p->CtlID == TD_SHARE || p->CtlID == TD_OPEN;
            COLORREF fg = hc ? GetSysColor(disabled ? COLOR_GRAYTEXT : COLOR_BTNTEXT)
                             : rgb(disabled  ? c.muted
                                   : primary ? c.onButton
                                             : c.ink);
            COLORREF fill = hc ? GetSysColor(COLOR_BTNFACE)
                               : rgb(disabled  ? c.bg
                                     : primary ? (down ? c.hoverButton : c.button)
                                     : down    ? c.tint
                                               : c.panel);
            RECT r = p->rcItem;
            int saved = SaveDC(dc);
            SetDCBrushColor(dc, hc ? GetSysColor(COLOR_BTNFACE) : rgb(c.bg));
            FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
            SelectObject(dc, GetStockObject(DC_PEN));
            SelectObject(dc, GetStockObject(DC_BRUSH));
            SetDCPenColor(dc,
                          hc ? GetSysColor(COLOR_WINDOWTEXT) : rgb(primary && !disabled ? 0x999999 : c.line));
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
            } else RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, fg);
            wchar_t text[120]{};
            GetWindowTextW(p->hwndItem, text, 120);
            DrawTextW(dc, text, -1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
            if ((p->itemState & ODS_FOCUS) && !(p->itemState & ODS_NOFOCUSRECT)) {
                InflateRect(&r, -3, -3);
                DrawFocusRect(dc, &r);
            }
            RestoreDC(dc, saved);
            return TRUE;
        }
        if (!hc && (m == WM_CTLCOLORDLG || m == WM_CTLCOLORSTATIC || m == WM_CTLCOLORLISTBOX ||
                    m == WM_CTLCOLOREDIT)) {
            int id = lp ? GetDlgCtrlID((HWND)lp) : 0;
            bool field = m == WM_CTLCOLORLISTBOX || m == WM_CTLCOLOREDIT || id == TD_EMPTY;
            auto dc = (HDC)wp;
            COLORREF bg = rgb(field ? c.panel : c.bg);
            SetTextColor(dc, rgb(id == TD_INTRO ? c.accent : id == TD_INTRO_BODY || id == TD_HINT || id == TD_NET_HINT || id == TD_EMPTY ? c.muted : c.ink));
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
    sizeForm(parent,f);ShowWindow(f,SW_SHOWNOACTIVATE);
    HWND first=GetDlgItem(f,resource==TD_EDIT?TD_NAME:IDCANCEL);if(first && IsWindowVisible(first))SetFocus(first);else SetFocus(GetDlgItem(f,IDCANCEL));
    while(IsWindow(f)&&IsWindowVisible(parent)&&!GetPropW(f,formResult)){
        MSG m{};auto result=GetMessageW(&m,nullptr,0,0);
        if(result<=0){if(!result)PostQuitMessage((int)m.wParam);break;}
        if(m.message==WM_KEYDOWN&&GetKeyState(VK_CONTROL)<0&&m.wParam>=49&&m.wParam<=51){SendMessageW(GetAncestor(parent,GA_ROOT),WM_COMMAND,80+m.wParam-49,0);continue;}
        if(!IsDialogMessageW(f,&m)){TranslateMessage(&m);DispatchMessageW(&m);}
    }
    auto result=IsWindow(f)?(INT_PTR)GetPropW(f,formResult):0;
    if(IsWindow(f))DestroyWindow(f);
    if(IsWindow(parent)){RemovePropW(parent,activeForm);SendMessageW(parent,WM_SIZE,0,0);InvalidateRect(parent,nullptr,TRUE);}
    return result?result:IDCANCEL;
}
struct GuideForm{Look look;};
INT_PTR CALLBACK guidePage(HWND h,UINT m,WPARAM w,LPARAM l){
    auto s=(GuideForm*)GetWindowLongPtrW(h,DWLP_USER);
    if(m==WM_INITDIALOG){
        s=(GuideForm*)l;SetWindowLongPtrW(h,DWLP_USER,l);s->look.apply(h);
        auto content=wide(tutorial::text(chinese));wstring crlf;
        for(auto c:content){if(c==L'\n')crlf+=L'\r';crlf+=c;}
        SetDlgItemTextW(h,TD_GUIDE_TEXT,crlf.c_str());
        SetDlgItemTextW(h,TD_FORM_TITLE,tr(L"JSON 编辑器首次教程",L"JSON editor setup"));
        SetDlgItemTextW(h,TD_COPY_ATTR,tr(L"复制 ① nodeAttrs",L"Copy ① nodeAttrs"));
        SetDlgItemTextW(h,TD_COPY_GRANT,tr(L"复制 ② grant",L"Copy ② grant"));
        SetDlgItemTextW(h,IDCANCEL,tr(L"返回",L"Back"));return TRUE;
    }
    if(!s)return FALSE;
    if(m==WM_SIZE){
        RECT r{};GetClientRect(h,&r);auto px=[&](int n){return MulDiv(n,GetDpiForWindow(h),96);};
        int x=px(14),width=std::max(px(125),int(r.right)-2*x),height=r.bottom;
        int gap=px(4),item=(width-2*gap)/3,bt=px(41);
        MoveWindow(GetDlgItem(h,TD_FORM_TITLE),x,px(8),width,px(38),TRUE);
        MoveWindow(GetDlgItem(h,TD_GUIDE_TEXT),x,px(52),width,std::max(1,height-px(66)-bt),TRUE);
        bool narrow=width<px(400);
        SetDlgItemTextW(h,TD_COPY_ATTR,narrow?tr(L"复制 ①",L"Copy ①"):tr(L"复制 ① nodeAttrs",L"Copy ① nodeAttrs"));
        SetDlgItemTextW(h,TD_COPY_GRANT,narrow?tr(L"复制 ②",L"Copy ②"):tr(L"复制 ② grant",L"Copy ② grant"));
        int i=0;for(int id:{TD_COPY_ATTR,TD_COPY_GRANT,IDCANCEL}){
            MoveWindow(GetDlgItem(h,id),x+i*(item+gap),height-bt-px(7),item,bt,TRUE);++i;}
        return TRUE;
    }
    if(m==WM_CLOSE||(m==WM_COMMAND&&LOWORD(w)==IDCANCEL)){doneForm(h,IDCANCEL);return TRUE;}
    if(m==WM_COMMAND&&(LOWORD(w)==TD_COPY_ATTR||LOWORD(w)==TD_COPY_GRANT)){
        try{auto f=tutorial::fragment(chinese,LOWORD(w)==TD_COPY_GRANT);require(!f.empty());putClipboard(h,wide(f));
            SetDlgItemTextW(h,TD_FORM_TITLE,tr(L"已复制 · 粘贴后替换邮箱",L"Copied · replace the email after pasting"));}
        catch(...){SetDlgItemTextW(h,TD_FORM_TITLE,tr(L"请在教程中选中文字复制",L"Select and copy the example instead"));}
        return TRUE;
    }
    if(m==WM_THEMECHANGED||m==WM_SETTINGCHANGE)s->look.apply(h);
    return s->look.paint(h,m,w,l);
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
    if(id==TD_EMPTY) InvalidateRect(GetDlgItem(h,TD_SHARE),nullptr,FALSE);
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
    HMENU m=CreatePopupMenu();if(!m)return;Finally dispose{[&]{DestroyMenu(m);}};
    wchar_t selected[80]{};GetDlgItemTextW(h,TD_DRIVES,selected,80);
    for(size_t i=0;i<s.letters.size();++i)AppendMenuW(m,MF_STRING|(s.letters[i]==selected?MF_CHECKED:0),UINT_PTR(i+1),s.letters[i].c_str());
    RECT box{};GetWindowRect(GetDlgItem(h,TD_DRIVES),&box);
    int pick=TrackPopupMenu(m,TPM_RETURNCMD|TPM_NONOTIFY|TPM_LEFTALIGN,box.left,box.bottom,0,h,nullptr);
    if(pick>0 && (size_t)pick<=s.letters.size())set(h,TD_DRIVES,s.letters[pick-1].c_str());
}
void layout(HWND h,State &s) {
    if(!s.size.cx)return;
    RECT area{},unit{0,0,1000,1000};GetClientRect(h,&area);MapDialogRect(h,&unit);
    if(!unit.right||!unit.bottom)return;
    int width=MulDiv(area.right,1000,unit.right),height=MulDiv(area.bottom,1000,unit.bottom);
    bool wide=width>=402,remote=s.look.remote,has=!s.shares.empty();s.look.wide=wide;s.look.hasShares=has;
    bool tiny=width<255;
    int rail=wide?98:0, pad=wide?24:15, body=std::min(446,width-rail-pad*2);
    int x=rail+(width-rail-body)/2, end=x+body, setup=height-(tiny?120:80), head=wide?29:66, top=head+59;
    auto put=[&](int id,int l,int t,int w,int ht){RECT r{l,t,l+w,t+ht};MapDialogRect(h,&r);
        SetWindowPos(GetDlgItem(h,id),nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);};
    auto show=[&](int id,bool visible){ShowWindow(GetDlgItem(h,id),visible?SW_SHOWNOACTIVATE:SW_HIDE);};
    show(TD_RAIL_CAP,wide);show(TD_KICKER,wide);show(IDCANCEL,false);
    if(wide){
        put(TD_PRODUCT,12,13,rail-20,25);put(TD_RAIL_CAP,15,59,rail-22,11);
        put(TD_LOCAL_TAB,7,75,rail-14,25);put(TD_REMOTE_TAB,7,103,rail-14,25);put(TD_REFRESH,10,height-39,rail-20,24);
        put(TD_KICKER,x,13,body,12);
    }else{
        put(TD_PRODUCT,x,7,110,24);put(TD_REFRESH,end-56,7,56,24);
        int half=std::min(94,(body-4)/2);put(TD_LOCAL_TAB,x,34,half,24);put(TD_REMOTE_TAB,x+half+4,34,half,24);
    }
    put(TD_TITLE,x,head,body,26);put(TD_HINT,x,head+28,body,22);put(TD_NET_HINT,x,head+28,body,22);
    show(TD_OWN,false);show(TD_NETWORK,false);show(TD_HINT,!remote);show(TD_NET_HINT,remote);
    show(TD_EMPTY,false);show(TD_LIST,!remote&&has);show(TD_SHARE,!remote);show(TD_OPEN,remote);
    show(TD_RENAME,!remote&&has);show(TD_REMOVE,!remote&&has);
    bool advanced=remote&&s.look.mounts;
    int reserve=remote?(advanced?53:28):0, card=std::clamp(setup-top-reserve-10,37,wide?90:69);
    put(TD_SHARE,x,top,body,card);put(TD_OPEN,x,top,body,card);put(TD_EMPTY,x,top,body,card);
    // The list always has final geometry, including when empty, so resizing never scrolls offscreen.
    int listTop=top+28,listBottom=setup-31;
    put(TD_LIST,x,listTop,body,std::max(22,listBottom-listTop));
    if(has&&!remote){put(TD_SHARE,end-92,top-1,92,24);put(TD_OWN,x,top+1,body-100,18);show(TD_OWN,true);}
    put(TD_RENAME,x,listBottom+3,68,21);put(TD_REMOVE,x+75,listBottom+3,81,21);
    show(TD_MAP_LABEL,remote);put(TD_MAP_LABEL,x,top+card+3,body,22);
    for(int id:{TD_DRIVES,TD_MOUNT,TD_UNMOUNT})show(id,advanced);
    int slot=std::min(76,(body-8)/3);put(TD_DRIVES,x,top+card+27,slot,21);put(TD_MOUNT,x+slot+4,top+card+27,slot,21);put(TD_UNMOUNT,x+2*(slot+4),top+card+27,slot,21);
    put(TD_RULE,x,setup,body,1);put(TD_INTRO,x,setup+5,body-117,18);put(TD_CONSOLE,end-113,setup+4,113,20);
    if(tiny){put(TD_INTRO,x,setup+4,body,18);put(TD_INTRO_BODY,x,setup+24,body,51);put(TD_CONSOLE,x,setup+74,body,20);}
    else put(TD_INTRO_BODY,x,setup+25,body,31);
    put(TD_MESSAGE,x,height-21,body,17);
}
void busy(HWND h, bool yes) {
    for (int id : {TD_REFRESH, TD_MOUNT, TD_OPEN, TD_UNMOUNT, TD_LIST, TD_DRIVES})
        EnableWindow(GetDlgItem(h, id), !yes);
    bool selected = SendDlgItemMessageW(h, TD_LIST, LB_GETCURSEL, 0, 0) != LB_ERR;
    for (int id : {TD_RENAME, TD_REMOVE})
        EnableWindow(GetDlgItem(h, id), !yes && selected);
}
void run(HWND h, State &s, int action, wstring old = {}, wstring name = {}, wstring path = {},
         wstring d = {}) {
    if (s.job)
        return;
    auto r = s.job = std::make_shared<Result>();
    auto shown = s.shown;
    auto shownScope = s.scope;
    busy(h, true);
    set(h, TD_MESSAGE, tr(L"处理中…", L"Working…"));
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
                if (action != TD_REFRESH || n.driveCapsKnown)
                    requireDrive(n, true);
                if (action != TD_REFRESH) {
                    if (kind != shown || r->scope != shownScope)
                        fail(msg(L"服务已切换，请刷新。", L"Backend changed. Refresh first."));
                    auto before = parse(command(kind, {L"list"}));
                    bool exists = false;
                    for (auto &e : before) {
                        if (e.name == old)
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
INT_PTR CALLBACK dialog(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto *s = (State *)GetWindowLongPtrW(h, DWLP_USER);
    try {
        if (m == WM_INITDIALOG) {
            s = (State *)lp;
            SetWindowLongPtrW(h, DWLP_USER, lp);
            if (!s->resources)
                s->resources = GetModuleHandleW(nullptr);
            set(h,TD_TITLE,tr(L"本机共享",L"On this computer"));
            set(h,TD_RAIL_CAP,tr(L"共享空间",L"SHARING"));
            set(h,TD_KICKER,tr(L"共享空间   /   TAILDRIVE",L"WORKSPACE   /   TAILDRIVE"));
            set(h,TD_PRODUCT,L"Taildrive");
            if (chinese) {
                SetWindowTextW(h, L"TailNova · 共享文件夹");
                for (auto [id, txt] : {std::pair<int, const wchar_t *>{TD_OWN, L"本机共享目录"},
                                       {TD_TITLE, L"本机共享"},
                                       {TD_LOCAL_TAB, L"我共享的"}, {TD_REMOTE_TAB, L"共享给我的"},
                                       {TD_MAP_LABEL, L"网络驱动器选项"},
                                       {TD_HINT, L"只有你主动选择的目录才会出现在这里。"},
                                       {TD_EMPTY, L"尚未共享任何文件夹"},
                                       {TD_NET_HINT, L"点「浏览共享」选择电脑和文件夹。映射盘符是可选操作。"},
                                       {TD_SHARE, L"选择文件夹…"},
                                       {TD_RENAME, L"重命名"},
                                       {TD_REMOVE, L"停止共享"},
                                       {TD_REFRESH, L"刷新"},
                                       {TD_INTRO, L"首次教程 · JSON 示例 ›"},
                                       {TD_INTRO_BODY, L"JSON editor：在顶层添加 nodeAttrs，在已有 grants 中加入文件权限。点「首次教程」查看可复制的示例。"},
                                       {TD_CONSOLE, L"前往 Tailscale 管理台"},
                                       {TD_NETWORK, L"浏览其他设备"},
                                       {TD_MOUNT, L"映射盘符"},
                                       {TD_OPEN, L"浏览共享"},
                                       {TD_UNMOUNT, L"断开映射"},
                                       {IDCANCEL, L"关闭"}})
                    set(h, id, txt);
            }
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
            // Paint the rail on the parent. A background sibling would obscure
            // interactive navigation during native printing and window resizes.
            HDC dc=(HDC)wp; RECT pane{}; GetClientRect(h,&pane);
            int saved=SaveDC(dc);
            auto fill=[&](RECT r,unsigned color){SetDCBrushColor(dc,Look::rgb(color));FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));};
            fill(pane,s->look.c.bg);
            if(s->look.wide){
                RECT mark{0,0,98,0}; MapDialogRect(h,&mark);
                pane.right=mark.right;
                fill(pane,s->look.c.bg==0?0x101010:0xf6f6f6);
                pane.left=pane.right-1;fill(pane,s->look.c.bg==0?0x393939:0xe0e0e0);
            }
            RestoreDC(dc,saved);return TRUE;
        }
        if (m == WM_SIZE) {
            if(auto f=(HWND)GetPropW(h,activeForm)){sizeForm(h,f);return TRUE;}
            layout(h, *s);
            InvalidateRect(h,nullptr,TRUE);
            return TRUE;
        }
        if (m == WM_GETMINMAXINFO && s->outer.cx) {
            auto *v = (MINMAXINFO *)lp;
            RECT min{0,0,295,302}; MapDialogRect(h,&min);
            v->ptMinTrackSize = {min.right+s->outer.cx-s->size.cx,min.bottom+s->outer.cy-s->size.cy};
            return TRUE;
        }
        if (m == WM_TIMER && s->job && s->job->done) {
            auto r = std::move(s->job);
            if (r->reading) {
                s->capsKnown = r->capsKnown;
                s->mayShare = r->share;
                s->mayAccess = r->access;
                s->shown = r->kind;
                s->scope = r->scope;
                set(h, TD_NET_HINT,
                    r->capsKnown && !r->access
                        ? tr(L"本机尚未开通共享访问。",
                             L"Shared folder access is not enabled on this PC.")
                        : tr(L"点「浏览共享」选择电脑和文件夹。映射盘符是可选操作。",
                             L"Browse shared folders first. Mapping a drive letter is optional."));
                s->shares.clear();
                SendDlgItemMessageW(h, TD_LIST, LB_RESETCONTENT, 0, 0);
                if (r->listed) {
                    s->shares = std::move(r->shares);
                    for (auto &e : s->shares)
                        SendDlgItemMessageW(h, TD_LIST, LB_ADDSTRING, 0, (LPARAM)e.line.c_str());
                }
            }
            busy(h, false);
            layout(h,*s);
            if (r->reading && !r->listed)
                set(h, TD_EMPTY,
                    r->capsKnown && !r->share
                        ? tr(L"这台电脑尚未开通文件夹共享", L"Folder sharing is not enabled on this computer")
                        : tr(L"无法读取我共享的文件夹", L"Could not load local shares"));
            else if (r->listed)
                set(h, TD_EMPTY, tr(L"尚未共享任何文件夹", L"No folders shared yet"));
            drives(h,*s);
            set(h, TD_MESSAGE, r->note.c_str());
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
            s->look.remote = LOWORD(wp) == TD_REMOTE_TAB;
            set(h,TD_TITLE,s->look.remote?tr(L"共享给我的",L"Shared with me"):tr(L"本机共享",L"On this computer"));
            layout(h,*s);
            RedrawWindow(h,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
            return TRUE;
        }
        if(LOWORD(wp)==TD_MAP_LABEL){
            s->look.mounts=!s->look.mounts;layout(h,*s);InvalidateRect(GetDlgItem(h,TD_MAP_LABEL),nullptr,TRUE);return TRUE;
        }
        if(LOWORD(wp)==TD_INTRO){GuideForm form;inlineForm(s->resources,TD_GUIDE,h,guidePage,(LPARAM)&form);return TRUE;}
        if (LOWORD(wp) == TD_CONSOLE) {
            if ((INT_PTR)ShellExecuteW(h, L"open", consoleURL, nullptr, nullptr, SW_SHOWNORMAL) <= 32)
                set(h, TD_MESSAGE, tr(L"无法打开浏览器，请访问 login.tailscale.com/admin/acls。",
                                      L"Open login.tailscale.com/admin/acls in your browser."));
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
        if (s->capsKnown && ((!s->mayShare && id == TD_SHARE) ||
                            (!s->mayAccess && (id == TD_OPEN || id == TD_MOUNT)))) {
            set(h, TD_MESSAGE, denied(id == TD_SHARE).c_str());
            return TRUE;
        }
        if (id == TD_REFRESH) {
            run(h, *s, id);
            return TRUE;
        }
        if (id == TD_SHARE || id == TD_RENAME || id == TD_REMOVE) {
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
                    MessageBoxW(h, error, L"TailNova", MB_ICONERROR);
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
            run(h, *s, id, old, n, p);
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
    DestroyWindow(browse);
    State s;
    s.fixture = true;
    s.resources = (HINSTANCE)module;
    HWND h = CreateDialogParamW(module, MAKEINTRESOURCEW(TD_DIALOG), fixtureHost, dialog, (LPARAM)&s);
    require(h);
    Finally finish{[&] { DestroyWindow(h); }};
    require(GetDlgItem(h, TD_CONSOLE) && GetDlgItem(h, TD_INTRO_BODY));
    s.capsKnown = true;
    for (int id : {TD_SHARE, TD_OPEN, TD_MOUNT}) {
        SendMessageW(h, WM_COMMAND, id, 0);
        wchar_t text[256]{};
        GetDlgItemTextW(h, TD_MESSAGE, text, 256);
        require(wstring(text) == denied(id == TD_SHARE) && !s.job);
    }
    s.capsKnown = false;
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
    require(SetTimer(h,62,30,[](HWND parent,UINT,UINT_PTR timer,DWORD){
        HWND page=(HWND)GetPropW(parent,activeForm);if(!page)return;
        KillTimer(parent,timer);require(GetAncestor(page,GA_ROOT)==GetAncestor(parent,GA_ROOT));
        wchar_t guide[8192]{};GetDlgItemTextW(page,TD_GUIDE_TEXT,guide,8192);
        require(wcsstr(guide,L"nodeAttrs") && wcsstr(guide,L"autogroup:self") && !wcsstr(guide,L"```"));
        for(int i:{0,1})require(!tutorial::fragment(false,i).empty() && tutorial::fragment(false,i)==tutorial::fragment(true,i));
        require(GetDlgItem(page,TD_COPY_ATTR) && GetDlgItem(page,TD_COPY_GRANT));
        SetPropW(parent,L"TN.GuideSeen",(HANDLE)1);SendMessageW(page,WM_COMMAND,IDCANCEL,0);
    }));
    SendMessageW(h,WM_COMMAND,TD_INTRO,0);require(RemovePropW(h,L"TN.GuideSeen")!=nullptr);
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
        SendDlgItemMessageW(h, TD_REFRESH, BM_CLICK, 0, 0);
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
    require(!visible(TD_DRIVES));SendMessageW(h,WM_COMMAND,TD_MAP_LABEL,0);require(visible(TD_DRIVES)&&visible(TD_MOUNT));
    SendMessageW(h,WM_COMMAND,TD_MAP_LABEL,0);require(!visible(TD_DRIVES));
    SendMessageW(h,WM_COMMAND,TD_LOCAL_TAB,0); require(visible(TD_SHARE) && !visible(TD_DRIVES));
    MINMAXINFO bounds{}; SendMessageW(h,WM_GETMINMAXINFO,0,(LPARAM)&bounds);
    SetWindowPos(h,nullptr,0,0,bounds.ptMinTrackSize.x,bounds.ptMinTrackSize.y,SWP_NOMOVE|SWP_NOZORDER);
    RECT info{},action{},areas{},tabs{};GetWindowRect(GetDlgItem(h,TD_INTRO_BODY),&info);GetWindowRect(GetDlgItem(h,TD_MESSAGE),&action);
    GetWindowRect(GetDlgItem(h,TD_EMPTY),&areas);GetWindowRect(GetDlgItem(h,TD_RULE),&tabs);
    require(info.bottom<=action.top && areas.bottom<tabs.top);
    RECT a, b;
    GetWindowRect(GetDlgItem(h, TD_LIST), &a);
    SetWindowPos(h, nullptr, 0, 0, s.outer.cx + 100, s.outer.cy + 70,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    GetWindowRect(GetDlgItem(h, TD_LIST), &b);
    require(s.look.wide && b.right>b.left && (b.bottom-b.top)>(a.bottom-a.top));
}
#endif
HWND createDrivePage(HWND parent,std::shared_ptr<void>& storage,bool fixture,HINSTANCE resources){
    auto state=std::make_shared<State>();state->fixture=fixture;state->resources=resources?resources:GetModuleHandleW(nullptr);
    HWND page=CreateDialogParamW(state->resources,MAKEINTRESOURCEW(TD_DIALOG),parent,dialog,(LPARAM)state.get());
    if(page)storage=std::move(state);
    return page;
}
} // namespace tn
