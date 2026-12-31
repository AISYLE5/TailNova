// SPDX-License-Identifier: BSD-3-Clause
#include "modern-prompt.hpp"
#include "../common/bypass.hpp"
#include "../common/workspace.hpp"
#include "taildrive_ids.h"
#include "focus-cues.hpp"
#include "process.hpp"
#include "core.hpp"
#include "visual.hpp"
#include "motion.hpp"
#include "flyout.hpp"
#include <dwmapi.h>
#include <uxtheme.h>
#include <shobjidl.h>
#include <cmath>
#include <oleacc.h>

namespace tn {
HWND createDrivePage(HWND,std::shared_ptr<void>&,bool,HINSTANCE);
#ifdef TN_RESIZE_TEST
void verifyClipboardBatchDispatch(SendMode,const PeerKeys&);
#endif
namespace {
using namespace visual;
constexpr DWORD windowStyle=WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN;
SIZE windowSize(int width,int height,UINT dpi) {
    RECT r{0,0,MulDiv(width,dpi,96),MulDiv(height,dpi,96)};
    AdjustWindowRectExForDpi(&r,windowStyle,FALSE,0,dpi);
    return {r.right-r.left,r.bottom-r.top};
}

enum {
    receiveDirId=4,autostartId=5,
    recordId=6,accountId=9,coreUpdateId=10,appUpdateId=11,driveId=12,clipboardId=14,filesId=15,progressId=16,openFolderId=17,networkId=20,modeChooseId=40,modeCheckedId=41,copyStopId=42,copyStartId=43,settingsId=44,firstId=100
};
constexpr UINT operationFinished=WM_APP+97;
constexpr UINT statusFeedMessage=WM_APP+96;
constexpr UINT_PTR statusDebounceTimer=47;
struct StatusFeed{
    Handle cancel{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    std::atomic<HWND> target=nullptr;
    std::atomic_bool pending=false,sharesDirty=false;
    UINT_PTR token=0;
    void publish(StatusEvent,bool shares){
        if(shares)sharesDirty=true;
        if(!pending.exchange(true)){
            auto w=target.load();
            if(!w||!PostMessageW(w,statusFeedMessage,token,0))pending=false;
        }
    }
    void stop(){target=nullptr;if(cancel)SetEvent(cancel);}
};
struct Result { ui::Devices model; bool withPrefs=false; std::optional<bool> conflict; uint64_t conflictEpoch=0;
    int copiedCommand=0;
    std::atomic_bool ready=false; };
struct EditResult { ui::Devices model; wstring error; std::atomic_bool ready=false; };
struct Area {
    int id;Rect r;
    wstring label;
    LONG role=ROLE_SYSTEM_PUSHBUTTON;
    bool checked=false;
};
struct Window:Canvas {
    HWND hwnd=nullptr;
    UINT dpi=96;
    bool dark=isDark(),highContrast=contrastMode();
    bool editing=false,invalid=false;
    DWORD code=defaultKey;
    wstring shortcutHint,logoutAccount;
    string logoutIdentity,logoutSession;bool accountThread=false;
    bool confirmLogout=false,serviceConflict=false,conflictKnown=false;
    uint64_t conflictEpoch=0;
    int copiedCommand=0;
    Color c=palette(dark);
    vector<Area> hits,peerHitCache;
    unsigned peerHitRevision=~0u;
    float peerHitPad=0,peerHitRight=0,peerHitTop=0;
    PeerKeys peerHitSelection;
    unsigned peerRevision=0;
    ui::Devices model;
    PeerKeys selection;
    SendMode mode=SendMode::ChooseEachTime;
    std::shared_ptr<Result> query;
    std::shared_ptr<StatusFeed> statusFeed;
    bool statusDirty=false,statusScheduled=false,driveDirty=false;
    std::shared_ptr<EditResult> netEdit;
    bool networkMenu=false;
    Rect exitBounds{};
    Handle accountProcess,updateProcess,appCheckProcess,receiveDirProcess;
    wstring pendingReceiveDir;
    int hover=0,pressed=0,focus=0;
    bool trackingMouse=false;
    bool focused(int id)const{
        return focus==id&&GetFocus()==hwnd&&desktopFocusCue(hwnd,ODS_FOCUS,highContrast);
    }
    struct PageState {int scroll=0,focus=0;};
    PageState saved[ui::pageCount]{};
    ui::NetworkFeedback networkFeedback;
    ui::Page page=ui::Page::Home;
    bool sidebarCollapsed=false;
    HWND tabs[ui::pageCount]{},sidebarToggle{},refreshButton{},progressButton{},clip{},drive{};std::shared_ptr<void> driveState;
    bool refreshWasBusy=false,refreshWasEnabled=true;
#ifdef TN_RESIZE_TEST
    int fixtureClipboardVerified=0;
#endif
    HINSTANCE fixtureResources{};bool fixture=false;
    HICON brandIcon=nullptr;int brandPixels=0;
    ~Window(){destroyRuleForm();stopStatusFeed();if(brandIcon)DestroyIcon(brandIcon);}
    int bar=ui::toolbarHeight,side=ui::navWide,driveHeight=660,driveViewHeight=-1;bool guideOnly=false;
#include "scroll-rail.inc"
    static constexpr int refreshId=90,sidebarId=91;
    bool canRefresh()const{return !query&&!netEdit&&!accountProcess&&!updateProcess&&!networkMenu&&!editing;}
    void syncRefreshControl(){
        if(!refreshButton)return;
        bool enabled=canRefresh(),busy=bool(query);
        bool changed=enabled!=refreshWasEnabled||busy!=refreshWasBusy;
        if(enabled!=refreshWasEnabled){refreshWasEnabled=enabled;EnableWindow(refreshButton,enabled);}
        if(busy!=refreshWasBusy){
            refreshWasBusy=busy;SetWindowTextW(refreshButton,busy?ui::refreshing.get():ui::refreshAll.get());
        }
        if(changed)InvalidateRect(refreshButton,nullptr,FALSE);
    }
    void refreshGlobal(){
        if(!canRefresh())return;
        confirmLogout=false;
#ifdef TN_RESIZE_TEST
        if(fixture)return;
#endif
        try{
            reload(false,true);
            if(drive)PostMessageW(drive,TN_DRIVE_CHECK,0,0);
        }catch(...){query.reset();repaint();notify(tr(L"无法刷新，请重试。",L"Could not refresh. Try again."));}
    }
#include "layout.inc"
#include "window-shell.inc"
#include "motion.inc"
#include "navigation.inc"
    bool startOn=false;
    wstring recvPath;
    void readSettings() {
        startOn=autostartEnabled();
        recvPath=wide(receiveDir());
        code=hotkey();
        selection=selectedPeers(model.identity);
        mode=sendMode();
    }
    bool visibleStatus()const{return !fixture&&hwnd&&IsWindowVisible(hwnd)&&!IsIconic(hwnd);}
    bool canStatusRefresh()const{return visibleStatus()&&!query&&!netEdit&&!editing&&!accountProcess&&!updateProcess&&!networkMenu;}
    void scheduleStatus(){
        if(statusDirty&&!statusScheduled&&canStatusRefresh()){
            statusScheduled=SetTimer(hwnd,statusDebounceTimer,500,nullptr)!=0;
        }
    }
    void invalidateStatus(bool shares=false){
        if(!visibleStatus())return;
        statusDirty=true;driveDirty|=shares;scheduleStatus();
    }
    void stopStatusFeed(){
        if(statusFeed){statusFeed->stop();statusFeed.reset();}
        if(hwnd&&IsWindow(hwnd)){KillTimer(hwnd,statusDebounceTimer);}
        statusDirty=statusScheduled=driveDirty=false;
    }
    void startStatusFeed(){
        if(!visibleStatus()||statusFeed)return;
        static std::atomic<UINT_PTR> next=0;
        auto feed=std::make_shared<StatusFeed>();require(bool(feed->cancel));
        feed->token=++next;feed->target=hwnd;statusFeed=feed;
        try{worker([feed]{watchStatusEvents(feed->cancel,[feed](StatusEvent event,bool shares){feed->publish(event,shares);});});}
        catch(...){feed->stop();statusFeed.reset();}
    }
    void statusNotified(UINT_PTR token){
        if(!statusFeed||statusFeed->token!=token)return;
        statusFeed->pending=false;
        if(!visibleStatus())return;
        invalidateStatus(statusFeed->sharesDirty.exchange(false));
    }
    void invalidatePage(bool includeToolbar=false){
        RECT r{};GetClientRect(hwnd,&r);
        r.left=MulDiv(side,dpi,96);
        if(!includeToolbar)r.top=MulDiv(bar,dpi,96);
        InvalidateRect(hwnd,&r,FALSE);
    }
    void repaint(bool wholeWindow=false) {
        syncRuleControls();syncRefreshControl();scheduleStatus();
        if(wholeWindow)InvalidateRect(hwnd,nullptr,FALSE);
        else invalidatePage(true);
    }
    void theme() {
        dark=isDark();
        BOOL d=dark;
        DwmSetWindowAttribute(hwnd,20,&d,sizeof d);
        DWORD corner=2; // DWMWCP_ROUND; the OS keeps maximized and snapped edges flush.
        DwmSetWindowAttribute(hwnd,33,&corner,sizeof corner);
        c=palette(dark);
        // Returning to high contrast must release any custom caption colors.
        highContrast=contrastMode();
        auto caption=[&](DWORD role,unsigned color){
            COLORREF rgb=highContrast?0xffffffffu:RGB(color>>16,color>>8,color);
            DwmSetWindowAttribute(hwnd,role,&rgb,sizeof rgb);
        };
        caption(35,c.bg);caption(36,c.ink);
        updateRuleTheme();
        if(rail)InvalidateRect(rail,nullptr,FALSE);
        for(auto t:tabs)if(t)InvalidateRect(t,nullptr,FALSE);
        if(refreshButton)InvalidateRect(refreshButton,nullptr,FALSE);
        if(progressButton)InvalidateRect(progressButton,nullptr,FALSE);
        if(sidebarToggle)InvalidateRect(sidebarToggle,nullptr,FALSE);
        repaint(true);
    }
    void reload(bool quiet=false,bool all=false) {
        if(query || netEdit || (quiet && (editing || accountProcess || networkMenu)))return;
        if(!quiet){readSettings();if(all)networkFeedback={};}
        query=std::make_shared<Result>();
        query->withPrefs=all||page==ui::Page::Network;
        query->conflictEpoch=conflictEpoch;
        worker([q=query,w=hwnd,checkConflict=all||!conflictKnown] {
            q->model=ui::Devices::load(q->withPrefs);
            if(checkConflict)q->conflict=officialServiceConflict();
            q->ready=true;
            PostMessageW(w,WM_APP+5,0,0);
        });
        repaint();
    }
    void acceptModel(ui::Devices next){
        if(next==model)return;
        // Reconcile positional controls by trusted peer key before publishing
        // a new hit list. Never let a release activate a replacement peer.
        auto remap=[&](int id){
            if(id<firstId)return id;
            auto before=model.device(id-firstId);
            if(before&&model.identity==next.identity)
                for(int i=0;i<next.totalCount();++i)if(next.device(i)->key==before->key)return firstId+i;
            return 0;
        };
        bool reordered=model.totalCount()!=next.totalCount()||model.identity!=next.identity;
        for(int i=0;!reordered&&i<model.totalCount();++i)reordered=model.device(i)->key!=next.device(i)->key;
        if(reordered){
            if(focus>=firstId)announced=0;
            ++peerRevision;
            focus=remap(focus);saved[int(ui::Page::Home)].focus=remap(saved[int(ui::Page::Home)].focus);
            hover=0;
            if(pressed>=firstId&&remap(pressed)!=pressed)pressed=0;
            motion.discardFrom(firstId);
            if(motion.empty())finishMotion();
        }
        if(networkFeedback.scope!=next.identity)networkFeedback={};
        if(!fixture&&model.identity!=next.identity)selection=selectedPeers(next.identity);
        model=std::move(next);hits.clear();
        bypassSummary=model.bypassLabel();
        if(bypassOpen)syncBypass();
    }
    void loaded() {
        if (!query || !query->ready) return;
        if(networkMenu){query.reset();return;} // keep open choices tied to their snapshot
        bool withPrefs=query->withPrefs;
        if(!withPrefs&&query->model.signedIn&&query->model.identity==model.identity&&query->model.session==model.session)
            query->model.prefs=model.prefs;
        acceptModel(std::move(query->model));
        if(query->conflict.has_value()&&query->conflictEpoch==conflictEpoch){serviceConflict=*query->conflict;conflictKnown=true;}
        if(!model.signedIn||model.accountEmail!=logoutAccount||model.identity!=logoutIdentity||model.session!=logoutSession)confirmLogout=false;
        query.reset();
        if(page==ui::Page::Network&&!withPrefs&&!fixture)reload(true);
        syncHomeLayout();
        repaint();
    }
#include "bypass-page.inc"
#include "network-page.inc"
#include "interaction.inc"
#include "components.inc"
#include "home-page.inc"
#include "settings-page.inc"
#include "accessibility.inc"
    LRESULT handle(UINT msg,WPARAM wp,LPARAM lp) {
        int x=short(LOWORD(lp)),y=short(HIWORD(lp));
        switch (msg) {
        case WM_CREATE: controls();return 0;
        case WM_GETOBJECT:
            if(LONG(lp)==OBJID_CLIENT&&clip){
                auto provider=accessible();
                if(provider)return LresultFromObject(IID_IAccessible,wp,provider.Get());
            }
            break;
        case WM_DRAWITEM:if(navDraw((DRAWITEMSTRUCT*)lp))return TRUE;break;
        case WM_COMMAND:
            if(LOWORD(wp)==sidebarId&&HIWORD(wp)==BN_CLICKED&&IsWindowVisible(sidebarToggle)){
                sidebarCollapsed=!sidebarCollapsed;
                animate(sidebarId,sidebarCollapsed);
                if(!timerArmed)layoutPage(false);
                return 0;
            }
            if(LOWORD(wp)==progressId&&HIWORD(wp)==BN_CLICKED){if(!fixture)requestSendProgress();return 0;}
            if(LOWORD(wp)==refreshId&&HIWORD(wp)==BN_CLICKED){refreshGlobal();return 0;}
            if(HIWORD(wp)==BN_CLICKED&&LOWORD(wp)>=80&&LOWORD(wp)<80+ui::pageCount){switchPage((ui::Page)(LOWORD(wp)-80));return 0;}break;
        case WM_GETMINMAXINFO: {
            auto size=windowSize(ui::minWidth,ui::minHeight,dpi);
            size.cx+=GetSystemMetricsForDpi(SM_CXVSCROLL,dpi);
            MONITORINFO mi{sizeof mi};
            if(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi)){
                size.cx=std::min(size.cx,mi.rcWork.right-mi.rcWork.left);
                size.cy=std::min(size.cy,mi.rcWork.bottom-mi.rcWork.top);
            }
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize={size.cx,size.cy};
            return 0;
        }
        case WM_SIZE: {
            if(wp==SIZE_MINIMIZED){finishMotion();if(drive)SendMessageW(drive,TN_DRIVE_VISIBILITY,FALSE,0);stopStatusFeed();return 0;}
            startStatusFeed();
            if(drive&&page==ui::Page::Shares&&visibleStatus())SendMessageW(drive,TN_DRIVE_VISIBILITY,TRUE,0);
            layoutPage(false);
            return 0;
        }
        case WM_VSCROLL: {

            switch (LOWORD(wp)) {
            case SB_LINEUP: scrollTo(scroll-24); break;
            case SB_LINEDOWN: scrollTo(scroll+24); break;
            case SB_PAGEUP: scrollTo(scroll-viewport); break;
            case SB_PAGEDOWN: scrollTo(scroll+viewport); break;
            case SB_THUMBTRACK: case SB_THUMBPOSITION: scrollTo(HIWORD(wp)); break;
            case SB_TOP: scrollTo(0); break;
            case SB_BOTTOM: scrollTo(total); break;
            }
            return 0;
        }
        case WM_PRINTCLIENT:{RECT r{};GetClientRect(hwnd,&r);if(!IsRectEmpty(&r))draw((HDC)wp,r);return 0;}
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto h=BeginPaint(hwnd,&ps);
            Finally end{[&]{EndPaint(hwnd,&ps);}};
            RECT r;
            GetClientRect(hwnd,&r);
            if (!IsRectEmpty(&ps.rcPaint)&&!IsRectEmpty(&r)){draw(h,r,&ps.rcPaint);announceFocus();}
            return 0;
        }
        case WM_SETFOCUS: case WM_KILLFOCUS:
            announced=0;
            invalidateControl(focus);
            break;
        case WM_CTLCOLORSTATIC:
            if((HWND)lp==clip){auto dc=(HDC)wp;auto color=RGB(c.bg>>16,c.bg>>8,c.bg);
                SetBkColor(dc,color);SetDCBrushColor(dc,color);return (LRESULT)GetStockObject(DC_BRUSH);}break;
        case WM_ERASEBKGND: return 1;
        case WM_SYSCOLORCHANGE: case WM_SETTINGCHANGE: case WM_THEMECHANGED: finishMotion();theme();SendMessageW(hwnd,WM_SIZE,SIZE_RESTORED,0);if(drive)SendMessageW(drive,msg,wp,lp);return 0;
        case WM_DPICHANGED: {
            dpi=HIWORD(wp);
            auto r=(RECT*)lp;
            SetWindowPos(hwnd,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);
            layoutPage(false);
            return 0;
        }
        case setupQuitMessage:
            SetTimer(hwnd,46,200,nullptr);
            PostMessageW(hwnd,WM_TIMER,46,0); return 0;
        case WM_TIMER:
            if(wp==motionTimer){frame();return 0;}
            if(wp==46) {
                // A modal dialog runs a nested message loop. Close the active
                // owned dialog first, so its normal cancel/cleanup path runs.
                if(IsWindowEnabled(hwnd)) { KillTimer(hwnd,46); PostMessageW(hwnd,WM_CLOSE,0,0); }
                else EnumThreadWindows(GetCurrentThreadId(),[](HWND child,LPARAM owner)->BOOL {
                    if(!IsWindowEnabled(child)) return TRUE;
                    wchar_t cls[64]{};
                    if(!GetClassNameW(child,cls,64)||wcscmp(cls,L"#32770"))return TRUE;
                    for(HWND p=GetWindow(child,GW_OWNER);p;p=GetWindow(p,GW_OWNER))
                        if(p==(HWND)owner){PostMessageW(child,WM_CLOSE,0,0);break;}
                    return TRUE;
                },(LPARAM)hwnd);
                return 0;
            }
            if(wp==statusDebounceTimer){
                KillTimer(hwnd,statusDebounceTimer);statusScheduled=false;
                if(statusDirty&&canStatusRefresh()){
                    statusDirty=false;reload(true);
                    if(driveDirty&&page==ui::Page::Shares&&drive)PostMessageW(drive,TN_DRIVE_CHECK,0,0);
                    driveDirty=false;
                }
                return 0;
            }
            break;
        case operationFinished:
            if(receiveDirProcess&&WaitForSingleObject(receiveDirProcess,0)==WAIT_OBJECT_0){
                DWORD code=1;GetExitCodeThread(receiveDirProcess,&code);receiveDirProcess.close();
                if(!code)recvPath=std::move(pendingReceiveDir);
                else modernPrompt(hwnd,tr(L"无法设置接收目录。",L"Cannot set the receive folder."),title,MB_ICONWARNING);
                pendingReceiveDir.clear();repaint();
            }
            if (appCheckProcess && WaitForSingleObject(appCheckProcess,0)==WAIT_OBJECT_0) {
                DWORD code=1;GetExitCodeProcess(appCheckProcess,&code);
                appCheckProcess.close();repaint();
                if(code==3)modernPrompt(hwnd,tr(L"无法显示更新提示。请稍后重试。",L"Could not display the update prompt. Try again later."),title,MB_ICONERROR);
            }
            if (updateProcess && WaitForSingleObject(updateProcess,0)==WAIT_OBJECT_0) {
                DWORD code=1;GetExitCodeProcess(updateProcess,&code);
                updateProcess.close();reload();repaint();
                if(code==3)modernPrompt(hwnd,tr(L"无法显示更新提示。请检查当前状态或稍后重试。",L"Could not display the update prompt. Check the current status or try again later."),title,MB_ICONERROR);
            }
            if (accountProcess && WaitForSingleObject(accountProcess,0)==WAIT_OBJECT_0) {
                DWORD code=1;if(accountThread)GetExitCodeThread(accountProcess,&code);else GetExitCodeProcess(accountProcess,&code);accountThread=false; accountProcess.close();
                if (code) modernPrompt(hwnd,tr(L"账号操作未完成。请检查内置服务、网络、默认浏览器和当前用户权限后重试。",
                    L"Account action did not finish. Check the core, connection, default browser and permissions, then try again."),title,MB_OK|MB_ICONWARNING);
                reload(); repaint();
            }
            return 0;
        case WM_SHOWWINDOW:
            if(!wp){finishMotion();if(drive)SendMessageW(drive,TN_DRIVE_VISIBILITY,FALSE,0);stopStatusFeed();}
            else {if(clip)SendMessageW(hwnd,WM_SIZE,SIZE_RESTORED,0);startStatusFeed();if(drive&&page==ui::Page::Shares)SendMessageW(drive,TN_DRIVE_VISIBILITY,TRUE,0);}
            break;
        case WM_ACTIVATE:
            if(LOWORD(wp)==WA_INACTIVE&&drive)KillTimer(drive,1);
            if(LOWORD(wp)!=WA_INACTIVE&&!fixture){
                startStatusFeed();invalidateStatus();
                if(page==ui::Page::Shares&&drive)PostMessageW(drive,TN_DRIVE_CHECK,0,0);
            }
            break;
        case statusFeedMessage:statusNotified(wp);return 0;
        case backendChangedMessage:
            stopStatusFeed();
            {query.reset();networkFeedback={};confirmLogout=false;acceptModel({});syncHomeLayout();startStatusFeed();invalidateStatus(true);repaint();}
            return 0;
        case TN_DRIVE_REMEASURE:
            if(page==ui::Page::Shares&&drive){
                // Focus notifications also arrive here. Only changed content
                // metrics can affect the scroll range or the pane bounds.
                int height=(int)(INT_PTR)GetPropW(drive,L"TailNova.DriveHeight");
                bool guide=GetPropW(drive,L"TailNova.SetupOnly")!=nullptr;
                if(guide!=guideOnly||(height>0&&height!=driveHeight))layoutPage(true);
                if(wp)if(auto child=GetDlgItem(drive,int(wp));child&&IsWindowVisible(child)){
                    RECT control{};GetWindowRect(child,&control);MapWindowPoints(HWND_DESKTOP,drive,(POINT*)&control,2);
                    int header=guideOnly?0:ui::sectionTop;
                    ensureVisible(header+MulDiv(control.top,96,dpi)-4,header+MulDiv(control.bottom,96,dpi)+4);
                }
            }
            return 0;
        case WM_APP+5: loaded(); return 0;
        case WM_APP+6: networkLoaded(); return 0;
        case conflictChangedMessage:++conflictEpoch;copiedCommand=0;serviceConflict=wp!=0;conflictKnown=true;syncHomeLayout();repaint();return 0;
        case WM_MOUSEMOVE: {
            if(!trackingMouse){
                TRACKMOUSEEVENT t{sizeof t,TME_LEAVE,hwnd,0};
                trackingMouse=TrackMouseEvent(&t)!=FALSE;
            }
            int id=hit(x,y);
            if(hover!=id){invalidateControl(std::exchange(hover,id));invalidateControl(id);}
            SetCursor(LoadCursorW(nullptr,id?IDC_HAND:IDC_ARROW));
            return 0;
        }
        case WM_MOUSELEAVE:
            trackingMouse=false;
            invalidateControl(std::exchange(hover,0));
            return 0;
        case WM_LBUTTONDOWN:
            pressed=hit(x,y);
            if(pressed){SetFocus(hwnd);SetCapture(hwnd);invalidateControl(pressed);}
            return 0;
        case WM_LBUTTONUP: {
            int id=std::exchange(pressed,0);
            if(GetCapture()==hwnd)ReleaseCapture();
            invalidateControl(id);
            if (id&&id==hit(x,y)) action(id);
            return 0;
        }
        case WM_CAPTURECHANGED:invalidateControl(std::exchange(pressed,0));return 0;
        case WM_MOUSEWHEEL: {
            wheel+=GET_WHEEL_DELTA_WPARAM(wp);
            int steps=wheel/WHEEL_DELTA;
            wheel%=WHEEL_DELTA;
            scrollTo(scroll-steps*48);
            return 0;
        }
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
            if((lp&(1LL<<30))&&(wp==VK_RETURN||wp==VK_SPACE))return 0;
            if (key(int(wp))) return 0;
            break;
        case WM_APP+2: recorded(DWORD(wp)); return 0;
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
};
LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto self=(Window*)GetWindowLongPtrW(hwnd,GWLP_USERDATA);
    if (msg==WM_NCCREATE) {
        self=(Window*)((CREATESTRUCTW*)lp)->lpCreateParams;
        self->hwnd=hwnd;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,(LONG_PTR)self);
    }
    if (!self) return DefWindowProcW(hwnd,msg,wp,lp);
    try { return self->handle(msg,wp,lp); }
    catch (...) {
        if (msg==WM_PAINT) DestroyWindow(hwnd);
        else modernPrompt(hwnd,tr(L"操作失败，请检查当前用户权限。",L"Operation failed. Check permissions."),title,MB_ICONERROR);
        return 0;
    }
}
}
void dialog() {
    Window state;
    WNDCLASSW cls{};
    cls.lpfnWndProc=proc; cls.hInstance=GetModuleHandleW(nullptr);
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.hIcon=LoadIconW(cls.hInstance,MAKEINTRESOURCEW(101));
    cls.lpszClassName=L"TailNova.UI";
    RegisterClassW(&cls);
    POINT pt{}; GetCursorPos(&pt);
    MONITORINFO mon{sizeof mon};
    GetMonitorInfoW(MonitorFromPoint(pt,MONITOR_DEFAULTTOPRIMARY),&mon);
    auto r=mon.rcWork;
    auto hwnd=CreateWindowExW(0,cls.lpszClassName,title,windowStyle,r.left,r.top,1,1,nullptr,nullptr,cls.hInstance,&state);
    require(hwnd);
    state.dpi=GetDpiForWindow(hwnd);
    auto size=windowSize(ui::defaultWidth,ui::defaultHeight,state.dpi);
    int w=std::min(size.cx,r.right-r.left),h=std::min(size.cy,r.bottom-r.top);
    SetWindowPos(hwnd,HWND_TOP,(r.left+r.right-w)/2,(r.top+r.bottom-h)/2,w,h,SWP_NOACTIVATE);
    state.theme();state.reload();
    ShowWindow(hwnd,SW_SHOWNORMAL);state.startStatusFeed();
    DWORD foreground=GetWindowThreadProcessId(GetForegroundWindow(),nullptr);
    DWORD self=GetCurrentThreadId();
    bool attached=foreground && foreground!=self && AttachThreadInput(self,foreground,TRUE);
    BringWindowToTop(hwnd); SetForegroundWindow(hwnd);
    if (attached) AttachThreadInput(self,foreground,FALSE);
    while (IsWindow(hwnd)) {
        // Wait for the UI queue and only the operations currently in flight.
        // The UI thread owns the handles, including their completion and close.
        HANDLE waits[5];
        DWORD count=0;
        if(stopping)waits[count++]=stopping;
        for(HANDLE handle:{state.accountProcess.h,state.updateProcess.h,state.appCheckProcess.h,state.receiveDirProcess.h})
            if(handle)waits[count++]=handle;
        DWORD ready=MsgWaitForMultipleObjectsEx(count,waits,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if(ready==WAIT_FAILED||(stopping&&ready==WAIT_OBJECT_0)){
            DestroyWindow(hwnd);break;
        }
        if(ready<WAIT_OBJECT_0+count){
            SendMessageW(hwnd,operationFinished,0,0);
            continue;
        }
        MSG msg;
        if(!PeekMessageW(&msg,nullptr,0,0,PM_REMOVE))continue;
        if(msg.message==WM_QUIT)break;
        desktopInputCue(state.hwnd,msg.message,msg.wParam);
        // Tab moves inside the native navigation rail, then to refresh
        // and the page's own controls.
        if(msg.message==WM_KEYDOWN&&!state.editing&&(msg.hwnd==hwnd||IsChild(hwnd,msg.hwnd))){
            auto f=GetFocus();int nav=-1;
            for(int i=0;i<ui::pageCount;++i)if(state.tabs[i]==f)nav=i;
            if(msg.wParam==VK_TAB&&(nav>=0||f==state.sidebarToggle||f==state.progressButton||f==state.refreshButton)){
                bool back=GetKeyState(VK_SHIFT)<0;
                const bool enterPage=!back&&(f==state.refreshButton||
                    (f==state.progressButton&&!IsWindowEnabled(state.refreshButton)));
                if(enterPage||(back&&nav==0)){
                    SetFocus(hwnd);state.focus=0;
                    if(state.page==ui::Page::Shares)SetFocus(GetNextDlgTabItem(state.drive,nullptr,back));
                    else state.key(VK_TAB);
                }
                else if(f==state.sidebarToggle)SetFocus(back?state.tabs[ui::pageCount-1]:state.progressButton);
                else if(f==state.progressButton)SetFocus(back?(IsWindowVisible(state.sidebarToggle)?state.sidebarToggle:state.tabs[ui::pageCount-1]):state.refreshButton);
                else if(f==state.refreshButton)SetFocus(state.progressButton);
                else if(!back&&nav==ui::pageCount-1)SetFocus(IsWindowVisible(state.sidebarToggle)?state.sidebarToggle:state.progressButton);
                else SetFocus(state.tabs[nav+(back?-1:1)]);
                continue;
            }
        }
        if(state.ruleKey(msg))continue;
        if(state.page==ui::Page::Shares&&state.drive&&IsDialogMessageW(state.drive,&msg))continue;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
}
// Used only by the offline test executable, with synthetic device names.
#ifdef TN_RESIZE_TEST
#include "../../tests/desktop/windows/workspace.inc"
#endif
}
