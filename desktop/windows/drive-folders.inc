// SPDX-License-Identifier: BSD-3-Clause
struct BrowseForm {
    Backend k;
    string scope;
    ChildProcess child;
    string pending, frame;
    vector<wstring> options, parts;
    wstring selected;
    bool waiting = true;
    SIZE base{}, outer{};
    Look look;
    BrowseForm(Backend backend, string id) : k(backend), scope(std::move(id)) {}
};
void checkBrowse(const BrowseForm &s) {
    auto net=driveState(s.k);requireDrive(net,false);
    if (net.identity != s.scope)
        fail(msg(L"连接已切换。请关闭并刷新。", L"Connection changed. Close and refresh."));
}
void readBrowser(HWND h, BrowseForm &s, void (*verify)(const BrowseForm &)=checkBrowse) {
    if (!s.waiting)
        return;
    DWORD n = 0;
    if (PeekNamedPipe(s.child.output, nullptr, 0, nullptr, &n, nullptr) && n) {
        char buf[8192];
        DWORD got = 0;
        require(ReadFile(s.child.output, buf, std::min<DWORD>(sizeof buf, n), &got, nullptr));
        s.pending.append(buf, got);
    }
    require(s.pending.size() < 512 * 1024);
    auto i = s.pending.find('\n');
    if (i != string::npos) {
        std::istringstream in(s.pending.substr(0, i));
        string k, extra;
        int count;
        require(bool(in >> k >> count) && !(in >> extra) && count >= 0 && count <= 512);
        vector<wstring> lines;
        size_t pos = i + 1;
        for (int j = 0; j <= count; j++) {
            auto end = s.pending.find('\n', pos);
            if (end == string::npos)
                break;
            auto bytes = s.pending.substr(pos, end - pos);
            if (!bytes.empty() && bytes.back() == '\r')
                bytes.pop_back();
            require(bytes.size() < 8192);
            lines.push_back(wide(bytes));
            pos = end + 1;
        }
        if (lines.size() == size_t(count + 1)) {
            s.pending.erase(0, pos);
            s.waiting = false;KillTimer(h,1);
            s.frame = k;
            verify(s);
            require(k == "list" || k == "open" || k == "empty" || k == "error");
            if (k == "open") {
                require(s.parts.size() == 3);
                wstring full, unc = rootUNC;
                for (auto &p : s.parts) {
                    require(!p.empty() && p != L"." && p != L".." &&
                            p.find_first_of(L"/\\:*?\"<>|%") == wstring::npos);
                    full += L"/" + p;
                    unc += L"\\" + p;
                }
                require(lines[0] == full);
                s.selected = unc;
                doneForm(h, IDOK);
                return;
            }
            SetDlgItemTextW(h, TD_TIP, lines[0].c_str());
            auto lb = GetDlgItem(h, TD_ITEMS);
            SendMessageW(lb, LB_RESETCONTENT, 0, 0);
            s.options.assign(lines.begin() + 1, lines.end());
            for (auto &item : s.options)
                SendMessageW(lb, LB_ADDSTRING, 0, (LPARAM)item.c_str());
            if (!s.options.empty())
                SendMessageW(lb, LB_SETCURSEL, 0, 0);
            EnableWindow(lb, k == "list" && !s.options.empty());
            SetDlgItemTextW(h, IDOK,
                            s.parts.size() == 2 ? tr(L"打开文件夹", L"Open folder") : tr(L"下一步", L"Next"));
            EnableWindow(GetDlgItem(h, IDOK), k == "list" && !s.options.empty());
            EnableWindow(GetDlgItem(h, TD_BACK), k == "list" && !s.parts.empty());
            return;
        }
    }
    if (!n && WaitForSingleObject(s.child.process, 0) == WAIT_OBJECT_0)
        fail(msg(L"无法读取共享目录。", L"Could not read shared folders."));
}
void layoutBrowser(HWND h){
    RECT r{};GetClientRect(h,&r);const auto dpi=GetDpiForWindow(h);
    auto px=[&](int n){return MulDiv(n,dpi,96);};
    const int w=r.right,v=r.bottom,x=w<px(440)?px(12):px(24),gap=px(6),body=std::max(3,w-2*x);
    const int bw=std::max(1,std::min(px(108),(body-2*gap)/3)),bh=px(36);
    const int titleY=px(10),hintY=px(48),listY=px(94),footer=std::max(listY+px(32),v-x-bh);
    auto put=[&](int id,int left,int top,int width,int height){SetWindowPos(GetDlgItem(h,id),nullptr,left,top,
        std::max(1,width),std::max(1,height),SWP_NOZORDER|SWP_NOACTIVATE);};
    put(TD_FORM_TITLE,x,titleY,body,px(32));put(TD_TIP,x,hintY,body,px(40));
    put(TD_ITEMS,x,listY,body,footer-gap-listY);
    int left=w-x-3*bw-2*gap;
    for(int id:{TD_BACK,IDOK,IDCANCEL}){put(id,left,footer,bw,bh);left+=bw+gap;}
}
INT_PTR CALLBACK browseView(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto s = (BrowseForm *)GetWindowLongPtrW(h, DWLP_USER);
    try {
        if(m==WM_MEASUREITEM && wp==TD_ITEMS){
            ((MEASUREITEMSTRUCT*)lp)->itemHeight=MulDiv(47,GetDpiForWindow(h),96);return TRUE;
        }
        if(m==WM_DRAWITEM&&wp==TD_ITEMS&&s){
            auto& d=*(DRAWITEMSTRUCT*)lp;
            if(d.itemID>=s->options.size())return TRUE;
            const auto& label=s->options[d.itemID];
            if(!s->look.hc&&!s->look.noHardware)try{
                if(!s->look.surface)s->look.surface=std::make_unique<DriveSurface>();
                s->look.surface->fileRow(h,d,s->look.c,label,L"",false);return TRUE;
            }catch(...){s->look.surface.reset();s->look.noHardware=true;}
            int save=SaveDC(d.hDC);bool sel=d.itemState&ODS_SELECTED;
            FillRect(d.hDC,&d.rcItem,GetSysColorBrush(sel?COLOR_HIGHLIGHT:COLOR_WINDOW));
            SetBkMode(d.hDC,TRANSPARENT);SetTextColor(d.hDC,GetSysColor(sel?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT));
            RECT r=d.rcItem;InflateRect(&r,-8,0);
            DrawTextW(d.hDC,label.c_str(),-1,&r,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
            if(d.itemState&ODS_FOCUS)DrawFocusRect(d.hDC,&r);
            RestoreDC(d.hDC,save);return TRUE;
        }
        if (m == WM_INITDIALOG) {
            s = (BrowseForm *)lp;
            SetWindowLongPtrW(h, DWLP_USER, lp);
            s->look.apply(h);
            SetDlgItemTextW(h,TD_FORM_TITLE,tr(L"浏览共享",L"Browse shared folders"));
            checkBrowse(*s);
            s->child = launch(known(FOLDERID_ProgramFiles) + L"\\TailNova\\bin\\tailnova.exe",
                              wstring(L"--tailnova-drive-folders ") + (chinese ? L"zh" : L"en"), false, true);
            SetWindowTextW(h, tr(L"别人共享给我的", L"Shared with me"));
            SetDlgItemTextW(h, TD_TIP, tr(L"正在查找可见的共享…", L"Looking for visible shares…"));
            SetDlgItemTextW(h, IDCANCEL, tr(L"关闭", L"Close"));
            SetDlgItemTextW(h, TD_BACK, tr(L"上一级", L"Back"));
            EnableWindow(GetDlgItem(h, IDOK), FALSE);
            EnableWindow(GetDlgItem(h, TD_BACK), FALSE);
            RECT r;
            GetWindowRect(h, &r);
            s->outer = {r.right - r.left, r.bottom - r.top};
            SetTimer(h, 1, 70, nullptr);
            return TRUE;
        }
        if (!s)
            return FALSE;
        if (m == WM_GETMINMAXINFO && s->outer.cx) {
            ((MINMAXINFO *)lp)->ptMinTrackSize = {s->outer.cx, s->outer.cy};
            return TRUE;
        }
        if(m==WM_SIZE){layoutBrowser(h);return TRUE;}
        if (m == WM_TIMER) {
            readBrowser(h, *s);
            return TRUE;
        }
        if (m == WM_CLOSE || (m == WM_COMMAND && LOWORD(wp) == IDCANCEL)) {
            doneForm(h, IDCANCEL);
            return TRUE;
        }
        if (m == WM_SETTINGCHANGE || m == WM_THEMECHANGED) s->look.apply(h);
        if (m != WM_COMMAND) return s->look.paint(h, m, wp, lp);
        if (s->waiting || s->frame != "list") return FALSE;
        int c = LOWORD(wp);
        string answer;
        if (c == TD_BACK && !s->parts.empty()) {
            s->parts.pop_back();
            answer = "back";
        } else if (c == IDOK || (c == TD_ITEMS && HIWORD(wp) == LBN_DBLCLK)) {
            auto i = SendDlgItemMessageW(h, TD_ITEMS, LB_GETCURSEL, 0, 0);
            if (i < 0 || size_t(i) >= s->options.size())
                return TRUE;
            s->parts.push_back(s->options[i]);
            answer = std::to_string(i);
        } else
            return FALSE;
        checkBrowse(*s);
        answer += "\n";
        writeAll(s->child.input, answer.data(), answer.size());
        s->waiting = true;SetTimer(h,1,70,nullptr);
        SetDlgItemTextW(h, TD_TIP, tr(L"正在读取…", L"Loading…"));
        EnableWindow(GetDlgItem(h, IDOK), FALSE);
        EnableWindow(GetDlgItem(h, TD_BACK), FALSE);
        EnableWindow(GetDlgItem(h, TD_ITEMS), FALSE);
        return TRUE;
    } catch (const wstring &e) {
        KillTimer(h, 1);
        SetDlgItemTextW(h,TD_TIP,e.c_str());EnableWindow(GetDlgItem(h,IDOK),FALSE);EnableWindow(GetDlgItem(h,TD_BACK),FALSE);
    } catch (...) {
        KillTimer(h,1);
        SetDlgItemTextW(h,TD_TIP,tr(L"未能读取，请返回后重试。",L"Could not read shared folders. Go back and retry."));
        EnableWindow(GetDlgItem(h,IDOK),FALSE);EnableWindow(GetDlgItem(h,TD_BACK),FALSE);
    }
    return TRUE;
}
