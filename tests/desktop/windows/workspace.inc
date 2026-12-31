// SPDX-License-Identifier: BSD-3-Clause
// Included inside the native UI translation unit for access to real hit targets.
#define UI_CHECK(expr)                                                                                            \
    do {                                                                                                          \
        if (!(expr)) {                                                                                            \
            std::fprintf(stderr, "%s:%d %s failed: %s\n", __FILE__, __LINE__, __func__, #expr);                   \
            require(false);                                                                                       \
        }                                                                                                         \
    } while (false)

static void seedDevices(Window &s) {
    Network net;
    net.online = true;
    net.hasAccount = true;
    net.accountEmail = "demo@example.test";
    net.coreVersion = "1.106.6";
    net.backend = "Running";
    net.peers = {{"42:one", "100.64.0.2", L"Demo",false,true,true}};
    net.pc = "100.64.0.1";
    net.ipv6 = "fd7a:115c:a1e0::1";
    net.identity = "42:pc";
    net.protocol = tailnovaProtocol; net.session = string(32,'a'); net.textReady=true;
    net.prefs = NetworkPrefs{};
    net.prefs->bypassRoutes = R"([{"name":"","enabled":true,"destination":"192.0.2.1/32","interface":"system","localNetwork":"","protocol":"all","ports":"*","when":"core"}])";
    for (int i = 3; i <= 4; ++i)
        net.peers.push_back({"42:" + std::to_string(i), "100.64.0." + std::to_string(i), L"Fixture",false,true,true});
    net.offlinePeers.push_back({"42:offline", "100.64.0.15", L"Offline phone", true,true,true});
    net.offlinePeers.push_back({"42:offline2", "100.64.0.16", L"Offline desktop",false,true,true});
    s.model = ui::Devices::from(std::move(net));
    s.selection = {};
}
static void checkHomeSending(Window &s, HWND wnd) {
    s.switchPage(ui::Page::Home);
    RECT r{};
    GetClientRect(wnd, &r);
    auto dc = GetDC(wnd);
    s.draw(dc, r);
    ReleaseDC(wnd,dc);
    UI_CHECK(s.mode==SendMode::ChooseEachTime);
    UpdateWindow(wnd);
    s.invalidateControl(modeChooseId);
    RECT dirty{};
    UI_CHECK(GetUpdateRect(wnd,&dirty,FALSE)&&dirty.left>0&&dirty.top>0&&dirty.bottom<r.bottom);
    UpdateWindow(wnd);
    s.action(firstId);
    UI_CHECK(s.selection.empty());
    s.focus = modeChooseId;
    UI_CHECK(s.key(VK_RIGHT) && s.mode == SendMode::Checked);
    s.action(firstId);
    s.action(firstId + 1);
    s.action(firstId + s.model.count());
    UI_CHECK(s.selection.size() == 3 && containsPeerKey(s.selection, "42:offline"));
    UI_CHECK(s.model.onlineSelection(s.selection).size() == 2);
    s.action(firstId + 1);
    UI_CHECK(s.selection.size() == 2);
    s.focus=modeCheckedId;
    UI_CHECK(s.key(VK_LEFT)&&s.mode==SendMode::ChooseEachTime);
    s.action(clipboardId);
    UI_CHECK(s.fixtureClipboardVerified==1);
    auto remembered = s.selection;
    s.focus = modeCheckedId;
    UI_CHECK(s.key(VK_SPACE));
    UI_CHECK(s.mode == SendMode::Checked && s.selection == remembered);
    s.action(clipboardId);
    UI_CHECK(s.fixtureClipboardVerified == 2);
    s.action(firstId);
    s.action(firstId + s.model.count());
    UI_CHECK(s.selection.empty());
    s.action(clipboardId);
    UI_CHECK(s.fixtureClipboardVerified == 3);
    s.action(firstId);
    s.action(firstId + s.model.count());
    UI_CHECK(s.selection == remembered);
    s.focus = modeChooseId;
    UI_CHECK(s.key(VK_RETURN));
    UI_CHECK(s.mode == SendMode::ChooseEachTime && s.selection == remembered);
    s.action(modeCheckedId);
}
static void checkNetworkActions(Window &s, HWND wnd) {
    auto nav=s.tabs[int(ui::Page::Network)];
    SetFocus(nav);
    SendMessageW(nav,BM_CLICK,0,0);
    UI_CHECK(s.page==ui::Page::Network&&GetFocus()==nav);
    {
        RECT r{};
        GetClientRect(wnd, &r);
        auto dc = GetDC(wnd);
        s.draw(dc, r);
        ReleaseDC(wnd, dc);
        for (int i = 0; i < ui::networkCount; ++i) {
            auto control=ui::networkRows[i].control;
            bool address = control == ui::Control::IPv4 || control == ui::Control::IPv6;
            bool enabled = !address && control != ui::Control::ExitLAN &&
                           control != ui::Control::SSH && control != ui::Control::WebClient;
            UI_CHECK(enabled == std::any_of(s.hits.begin(), s.hits.end(),
                                            [&](const Area &a) { return a.id == networkId + i; }));
        }
        s.model.sshSupported=s.model.webClientSupported=true;
        s.model.prefs->runSSH=s.model.prefs->runWebClient=true;
        dc=GetDC(wnd);s.draw(dc,r);ReleaseDC(wnd,dc);
        for(int i=0;i<ui::networkCount;++i){
            auto control=ui::networkRows[i].control;
            if(control==ui::Control::SSH||control==ui::Control::WebClient)
                UI_CHECK(std::any_of(s.hits.begin(),s.hits.end(),[&](const Area& a){return a.id==networkId+i;}));
        }
        s.model.sshSupported=s.model.webClientSupported=false;
        s.model.prefs->runSSH=s.model.prefs->runWebClient=false;
        s.scrollTo(70);
        int previous = s.scroll;
        s.switchPage(ui::Page::Home);
        s.switchPage(ui::Page::Network);
        UI_CHECK(previous == s.scroll);
        s.networkAction(ui::Control::BypassRoutes);
        UI_CHECK(s.bypassOpen && s.bypassItems.size()==1);
        s.action(Window::EditRow);
        UI_CHECK(s.bypassEditor==0 && s.draft.destination=="192.0.2.1/32");
        UI_CHECK(s.draft.protocol=="all" && s.draft.ports=="*" && s.draft.scope.empty() && s.draft.device=="system" && s.draft.when=="core");
        UI_CHECK(s.ruleForm&&IsWindowVisible(s.rulePane)&&IsWindowEnabled(s.ruleControl(Window::SaveRule)));
        auto destination=s.ruleControl(Window::DestinationRule);
        wchar_t cls[32]{};GetClassNameW(destination,cls,32);
        UI_CHECK(!_wcsicmp(cls,L"Edit"));
        SetWindowTextW(destination,L"not a CIDR");
        UI_CHECK(s.draft.destination=="not a CIDR"&&!s.ruleValid&&!IsWindowEnabled(s.ruleControl(Window::SaveRule)));
        SetWindowTextW(destination,L"2001:db8::/64");
        UI_CHECK(s.draft.destination=="2001:db8::/64"&&s.ruleValid&&IsWindowEnabled(s.ruleControl(Window::SaveRule)));
        SetWindowTextW(destination,L"192.0.2.1/32");
        auto condition=s.ruleControl(Window::WhenRule);
        SendMessageW(condition,CB_SETCURSEL,1,0);
        SendMessageW(s.ruleForm,WM_COMMAND,MAKEWPARAM(s.ruleNativeID(Window::WhenRule),CBN_SELCHANGE),(LPARAM)condition);
        UI_CHECK(s.draft.when=="exit");
        SendMessageW(condition,CB_SETCURSEL,0,0);
        SendMessageW(s.ruleForm,WM_COMMAND,MAKEWPARAM(s.ruleNativeID(Window::WhenRule),CBN_SELCHANGE),(LPARAM)condition);
        UI_CHECK(s.draft==s.initial);
        RECT oldWindow{};GetWindowRect(wnd,&oldWindow);
        auto narrow=windowSize(340,220,s.dpi);
        SetWindowPos(wnd,nullptr,0,0,narrow.cx,narrow.cy,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
        UI_CHECK(s.ruleStacked()&&s.ruleTight());
        RECT adapter{},subnet{};
        GetWindowRect(s.ruleControl(Window::CurrentInterface),&adapter);
        GetWindowRect(s.ruleControl(Window::CurrentLocal),&subnet);
        UI_CHECK(adapter.right==subnet.right);
        auto save=s.ruleControl(Window::SaveRule);
        s.revealRuleControl(save);
        RECT pane{},visibleSave{};GetWindowRect(s.rulePane,&pane);GetWindowRect(save,&visibleSave);
        UI_CHECK(s.scroll>0&&visibleSave.top>=pane.top&&visibleSave.bottom<=pane.bottom);
        SetWindowPos(wnd,nullptr,0,0,oldWindow.right-oldWindow.left,oldWindow.bottom-oldWindow.top,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
        UI_CHECK(s.draft==s.initial&&s.ruleValid);
        s.key(VK_ESCAPE);
        UI_CHECK(s.bypassOpen && s.bypassEditor==-2 && !s.rulePane);
        s.action(Window::AddRule);
        UI_CHECK(s.bypassEditor==-1 && s.draft.destination.empty()&&!IsWindowEnabled(s.ruleControl(Window::SaveRule)));
        auto oldSession=s.model.session;
        s.model.session=string(32,'b');s.syncBypass();
        UI_CHECK(!s.bypassOpen&&!s.rulePane&&s.scroll==previous);
        s.model.session=oldSession;
    }
    s.switchPage(ui::Page::Settings);
    RECT bounds{};
    GetClientRect(wnd, &bounds);
    auto dc = GetDC(wnd);
    s.draw(dc, bounds);
    ReleaseDC(wnd, dc);
    for (auto control : {ui::Control::IPv4, ui::Control::IPv6}) {
        int id = networkId + int(control) - ui::networkFirst;
        UI_CHECK(std::any_of(s.hits.begin(), s.hits.end(), [&](const Area &a) { return a.id == id; }));
    }
    s.serviceConflict = true;
    UI_CHECK(s.model.bypassEditable());
    s.serviceConflict = false;
}
static void checkInlineShares(Window &s) {
    s.switchPage(ui::Page::Shares);
    // Add without replacing this page. The native editor participates in
    // the same scroll surface and is reachable even in a short window.
    SendMessageW(s.drive, TN_DRIVE_FIXTURE_ROWS, TRUE, 0);
    SendMessageW(s.drive, TN_DRIVE_FIXTURE_EDIT, 1, 0);
    UI_CHECK(IsWindowVisible(GetDlgItem(s.drive, TD_NAME)) && IsWindowVisible(GetDlgItem(s.drive, TD_LIST)) &&
             !s.guideOnly);
    UI_CHECK(GetParent(GetDlgItem(s.drive, TD_NAME)) == s.drive);
    SendMessageW(s.drive, TN_DRIVE_FIXTURE_EDIT, 0, 0);
    UI_CHECK(!IsWindowVisible(GetDlgItem(s.drive, TD_NAME)) && IsWindowVisible(GetDlgItem(s.drive, TD_LIST)));
    // Row actions and focus changes must not invalidate the frame or address.
    auto height=s.driveHeight;
    auto address=GetDlgItem(s.drive,TD_WEBDAV_URL);
    for(int action:{2,0,3,0}){
        ValidateRect(s.hwnd,nullptr);
        ValidateRect(address,nullptr);
        SendMessageW(s.drive,TN_DRIVE_FIXTURE_EDIT,action,0);
        UI_CHECK(bool(IsWindowVisible(GetDlgItem(s.drive,TD_CONFIRM_EDIT)))==(action!=0));
        UI_CHECK(bool(IsWindowVisible(GetDlgItem(s.drive,TD_NAME)))==(action==2));
        UI_CHECK(s.driveHeight==height);
        UI_CHECK(!GetUpdateRect(s.hwnd,nullptr,FALSE));
        UI_CHECK(!GetUpdateRect(address,nullptr,FALSE));
    }
    s.switchPage(ui::Page::Settings);
}
void verifyWorkspace() {
    Window s;
    WNDCLASSW cls{};
    cls.lpfnWndProc = proc;
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = L"TailNova.Test.Resize";
    RegisterClassW(&cls);
    HWND wnd = CreateWindowExW(WS_EX_TOOLWINDOW, cls.lpszClassName, L"", windowStyle, 0, 0, 840, 630, nullptr,
                               nullptr, cls.hInstance, &s);
    UI_CHECK(wnd);
    Finally close{[&] { DestroyWindow(wnd); }};
    wchar_t appPath[32768]{};
    UI_CHECK(GetModuleFileNameW(nullptr, appPath, 32768) > 0);
    wstring gui = appPath;
    gui.resize(gui.find_last_of(wchar_t(92)) + 1);
    gui += L"TailNova.exe";
    auto resource = LoadLibraryExW(gui.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
    UI_CHECK(resource);
    Finally releaseResource{[&] { FreeLibrary(resource); }};
    s.recvPath = L"C:\\Users\\Public\\Downloads\\TailNova";
    s.fixture = true;
    s.fixtureResources = (HINSTANCE)resource;
    s.dpi = GetDpiForWindow(wnd);
    ShowWindow(wnd, SW_SHOWNOACTIVATE);
    desktopInputCue(wnd,WM_LBUTTONDOWN);
    desktopInputCue(wnd,WM_KEYDOWN,VK_CONTROL);
    UI_CHECK(!desktopFocusCue(wnd,ODS_FOCUS));
    desktopInputCue(wnd,WM_KEYDOWN,VK_TAB);
    UI_CHECK(desktopFocusCue(wnd,ODS_FOCUS));
    auto resize=[&](int width){
        auto size=windowSize(width,630,s.dpi);
        SetWindowPos(wnd,nullptr,0,0,size.cx,size.cy,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    };
    resize(840);
    SetFocus(s.sidebarToggle);
    UI_CHECK(GetFocus()==s.sidebarToggle);
    resize(ui::navCompactBelow-40);
    UI_CHECK(!IsWindowVisible(s.sidebarToggle)&&GetFocus()==s.tabs[int(s.page)]);
    resize(840);
    UI_CHECK(IsWindowVisible(s.sidebarToggle)&&GetFocus()==s.tabs[int(s.page)]);
    seedDevices(s);
    // A pending worker must not be consumed by an unrelated completion.
    Handle gate(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    UI_CHECK(gate);
    auto original=s.recvPath;
    s.pendingReceiveDir=original+L"\\fixture";
    s.receiveDirProcess=worker([event=gate.h]{WaitForSingleObject(event,5000);});
    SendMessageW(wnd,operationFinished,0,0);
    UI_CHECK(s.receiveDirProcess&&s.recvPath==original);
    SetEvent(gate);
    UI_CHECK(WaitForSingleObject(s.receiveDirProcess,5000)==WAIT_OBJECT_0);
    SendMessageW(wnd,operationFinished,0,0);
    UI_CHECK(!s.receiveDirProcess&&s.pendingReceiveDir.empty()&&s.recvPath==original+L"\\fixture");
    s.recvPath=original;
    checkHomeSending(s, wnd);
    checkNetworkActions(s, wnd);
    checkInlineShares(s);
    // Same-owner replacement session must require a new logout confirmation.
    s.action(accountId);
    UI_CHECK(s.confirmLogout&&s.logoutSession==s.model.session&&!s.accountProcess);
    s.model.session=string(32,'b');
    s.action(accountId);
    UI_CHECK(s.confirmLogout&&s.logoutSession==s.model.session&&!s.accountProcess);
    UI_CHECK(s.key(VK_ESCAPE)&&!s.confirmLogout);
}
#undef UI_CHECK
