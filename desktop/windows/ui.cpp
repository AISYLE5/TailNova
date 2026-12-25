// SPDX-License-Identifier: BSD-3-Clause
#include "modern-prompt.hpp"
#include "../common/workspace.hpp"
#include "taildrive_ids.h"
#include "focus-cues.hpp"
#include "process.hpp"
#include "core.hpp"
#include "visual.hpp"
#include "flyout.hpp"
#include <dwmapi.h>
#include <shobjidl.h>
#include <cmath>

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
    recordId=6,accountId=9,coreUpdateId=10,appUpdateId=11,driveId=12,clipboardId=14,progressId=16,openFolderId=17,clearSelectionId=18,networkId=20,modeChooseId=40,modeCheckedId=41,copyStopId=42,copyStartId=43,firstId=100
};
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
    wstring fixtureCommand; std::atomic_bool ready=false; };
struct EditResult { ui::Devices model; wstring error; std::atomic_bool ready=false; };
struct Area { int id; Rect r; };
struct Window:Canvas {
    HWND hwnd=nullptr;
    UINT dpi=96;
    bool dark=isDark();
    bool editing=false,invalid=false;
    DWORD code=defaultKey;
    wstring shortcutHint,logoutAccount;
    bool confirmLogout=false,serviceConflict=false,conflictKnown=false;
    uint64_t conflictEpoch=0;
    int copiedCommand=0;
    wstring fixtureCommand;
    Color c=day;
    vector<Area> hits;
    ui::Devices model;
    PeerKeys selection;
    SendMode mode=SendMode::ChooseEachTime;
    std::shared_ptr<Result> query;
    std::shared_ptr<StatusFeed> statusFeed;
    bool statusDirty=false,statusScheduled=false,driveDirty=false;
    std::shared_ptr<EditResult> netEdit;
    bool networkMenu=false;
    Rect exitBounds{};
    Handle accountProcess,updateProcess,appCheckProcess;
    int hover=0,pressed=0,focus=0;
    ui::Page page=ui::Page::Home;
    HWND tabs[ui::pageCount]{},refreshButton{},refreshTip{},clip{},drive{};std::shared_ptr<void> driveState;
    bool refreshWasBusy=false,refreshWasEnabled=true;
#ifdef TN_RESIZE_TEST
    int fixtureRefreshes=0;
    int fixtureClipboardVerified=0;
#endif
    HINSTANCE fixtureResources{};bool fixture=false;
    HICON brandIcon=nullptr;int brandPixels=0;
    ~Window(){stopStatusFeed();if(brandIcon)DestroyIcon(brandIcon);}
    int bar=ui::toolbarHeight,side=ui::navWide,driveHeight=660,driveViewHeight=-1;bool guideOnly=false;
#include "scroll-rail.inc"
    static constexpr int refreshId=90;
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
        if(fixture){++fixtureRefreshes;repaint();return;}
#endif
        try{
            reload(false,true);
            if(drive)PostMessageW(drive,TN_DRIVE_CHECK,0,0);
        }catch(...){query.reset();repaint();notify(tr(L"无法刷新，请重试。",L"Could not refresh. Try again."));}
    }
    void controls(){
        bar=ui::toolbarHeight;
        rail=CreateWindowW(L"SCROLLBAR",tr(L"滚动",L"Scroll"),WS_CHILD|SBS_VERT,0,0,1,1,hwnd,(HMENU)(INT_PTR)79,GetModuleHandleW(nullptr),nullptr);
        if(rail)SetWindowSubclass(rail,railProc,1,(DWORD_PTR)this);
        for(int i=0;i<ui::pageCount;++i)tabs[i]=CreateWindowW(L"BUTTON",ui::sections[i].get(),
            WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,0,0,1,1,hwnd,(HMENU)(INT_PTR)(80+i),GetModuleHandleW(nullptr),nullptr);
        refreshButton=CreateWindowW(L"BUTTON",ui::refreshAll.get(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,
            0,0,1,1,hwnd,(HMENU)(INT_PTR)refreshId,GetModuleHandleW(nullptr),nullptr);
        require(refreshButton);
        refreshTip=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,
            CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(refreshTip){
            TOOLINFOW tip{sizeof tip};tip.uFlags=TTF_IDISHWND|TTF_SUBCLASS;tip.hwnd=hwnd;
            tip.uId=reinterpret_cast<UINT_PTR>(refreshButton);tip.lpszText=const_cast<wchar_t*>(ui::refreshAll.get());
            SendMessageW(refreshTip,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tip));
            for(int i=0;i<ui::pageCount;++i){tip.uId=reinterpret_cast<UINT_PTR>(tabs[i]);
                tip.lpszText=const_cast<wchar_t*>(ui::sections[i].get());SendMessageW(refreshTip,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tip));}
        }
        clip=CreateWindowExW(WS_EX_CONTROLPARENT,L"STATIC",L"",WS_CHILD|WS_CLIPCHILDREN,0,0,1,1,hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);
    }
    void place(){
        if(!clip)return;
        RECT r{};GetClientRect(hwnd,&r);int top=MulDiv(bar,dpi,96),h=std::max(1,(int)r.bottom-top);
        int railWidth=rail&&total>viewport?MulDiv(14,dpi,96):0;
        if(railWidth)SetWindowPos(rail,HWND_TOP,r.right-railWidth,top,railWidth,h,SWP_NOACTIVATE);
        int w=std::max(1,(int)r.right-railWidth);
        side=ui::sidebarWidth(MulDiv(r.right,96,dpi));
        int sx=MulDiv(side,dpi,96),margin=MulDiv(10,dpi,96);
        int refreshWidth=MulDiv(side==ui::navNarrow?38:96,dpi,96);
        MoveWindow(refreshButton,std::max(sx+margin,w-margin-refreshWidth),MulDiv(5,dpi,96),refreshWidth,MulDiv(38,dpi,96),TRUE);
        int logicalH=MulDiv(r.bottom,96,dpi);
        int navTop=std::min(62,std::max(38,logicalH-4*36-4));
        int step=std::clamp((logicalH-navTop-4)/ui::pageCount,29,46);
        for(int i=0;i<ui::pageCount;++i)
            MoveWindow(tabs[i],MulDiv(6,dpi,96),MulDiv(navTop+step*i,dpi,96),sx-MulDiv(12,dpi,96),MulDiv(step-4,dpi,96),TRUE);
        int head=guideOnly?0:ui::sectionTop;
        int header=std::max(0,MulDiv(head-scroll,dpi,96));
        int content=std::max(1,w-sx),col=std::min(content,MulDiv(ui::pageWidthLimit(page),dpi,96));
        auto movePane=[](HWND child,int x,int y,int width,int height){
            RECT old{};GetWindowRect(child,&old);MapWindowPoints(nullptr,GetParent(child),(POINT*)&old,2);
            RECT next{x,y,x+width,y+height};
            if(EqualRect(&old,&next))return;
            SetWindowPos(child,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOCOPYBITS);
        };
        movePane(clip,sx+(content-col)/2,top+header,col,std::max(1,h-header));
        if(drive && page==ui::Page::Shares){
            int dh=std::max(h-MulDiv(head,dpi,96),MulDiv(driveHeight,dpi,96));
            RECT old{};GetClientRect(drive,&old);
            movePane(drive,0,-MulDiv(std::max(0,scroll-head),dpi,96),col,dh);
            // The sheet may be taller than the frame both before and after a
            // height-only resize. Win32 won't send it WM_SIZE in that case.
            if(old.right==col && old.bottom==dh && driveViewHeight!=h){
                SendMessageW(drive,WM_SIZE,SIZE_RESTORED,MAKELPARAM(col,dh));
            }
            driveViewHeight=h;
        }
    }
    void switchPage(ui::Page next){
        if(next==page)return;
        if(next==ui::Page::Shares && !drive){
            drive=createDrivePage(clip,driveState,fixture,fixtureResources);if(!drive)return;
            ShowWindow(drive,SW_SHOWNOACTIVATE);
        }
        confirmLogout=false;cancelEdit();focus=hover=pressed=0;scroll=0;page=next;
        if(page!=ui::Page::Shares){if(drive)SendMessageW(drive,TN_DRIVE_VISIBILITY,FALSE,0);ShowWindow(clip,SW_HIDE);}
        if(page==ui::Page::Network&&!fixture)reload(true);
        RECT r{};GetClientRect(hwnd,&r);
        SendMessageW(hwnd,WM_SIZE,0,MAKELPARAM(r.right,r.bottom));
        // Complete the page's layout before exposing child controls.
        if(page==ui::Page::Shares){ShowWindow(clip,SW_SHOWNOACTIVATE);SendMessageW(drive,TN_DRIVE_VISIBILITY,TRUE,0);if(!fixture)PostMessageW(drive,TN_DRIVE_CHECK,0,0);}
        SetFocus(hwnd);
        for(auto t:tabs)InvalidateRect(t,nullptr,TRUE);
        repaint();
    }
    bool navDraw(DRAWITEMSTRUCT* a){
        if(!a||(a->CtlID!=refreshId&&(a->CtlID<80||a->CtlID>=80+ui::pageCount)))return false;
        begin(a->hDC,a->rcItem,float(dpi));dc->SetTransform(D2D1::Matrix3x2F::Identity());
        auto d=dc->GetSize();float w=d.width,h=d.height;
        bool refresh=a->CtlID==refreshId,selected=!refresh&&int(page)==int(a->CtlID)-80;
        bool down=a->itemState&ODS_SELECTED,disabled=a->itemState&ODS_DISABLED;
        dc->Clear(D2D1::ColorF(refresh?c.bg:c.sidebar));
        unsigned bg=selected?c.tint:down?c.line:refresh?c.panel:c.sidebar;
        unsigned fg=disabled?c.muted:selected?c.accent:c.ink;
        box({1,1,w-1,h-1},9,bg,refresh||contrastMode()?c.line:0);
        if(desktopFocusCue(a->hwndItem,a->itemState))
            dc->DrawRoundedRectangle(D2D1::RoundedRect({2,2,w-2,h-2},9,9),paint(c.accent),1.5f);
        if(refresh){
            bool wide=w>=84;
            text(L"\uE72C",{wide?7.f:0.f,0,wide?29.f:w,h},fg,Symbol,true);
            if(wide)text(query?ui::refreshing.get():ui::refreshShort.get(),{29,0,w-5,h},fg,Small,true);
        }else{
            constexpr const wchar_t* symbols[]={L"\uE80F",L"\uE774",L"\uE72D",L"\uE713"};
            int index=a->CtlID-80;bool wide=w>90;
            if(selected)box({2,9,5,h-9},1.5f,c.accent);
            text(symbols[index],{wide?10.f:0.f,0,wide?38.f:w,h},fg,Symbol,true);
            if(wide)text(ui::sections[index].get(),{44,0,w-6,h},fg,selected?Medium:Body);
        }
        if(FAILED(dc->EndDraw()))dc.Reset();
        return true;
    }
    bool conflictAdviceVisible() const {
        return serviceConflict&&!model.busy()&&model.state!=ui::State::Connected;
    }
    bool coreStartAdviceVisible() const {
        return !serviceConflict&&!model.busy()&&model.state==ui::State::Failed&&!model.serviceReady;
    }
    wstring conflictText() const {
        if(serviceConflict)return conflictAdviceVisible()?ui::conflictMessage():wstring(ui::conflictWarning.get());
        // The official service was stopped or is absent, but the bundled core
        // has not been manually started yet. Keep recovery actionable.
        return coreStartAdviceVisible()?wstring(ui::coreStartAdvice.get()):wstring();
    }
    ComPtr<IDWriteTextLayout> conflictLayout(float width) const {
        auto message=conflictText();
        if(message.empty())return {};
        ComPtr<IDWriteTextFormat> format;
        check(write->CreateTextFormat(chinese?L"Microsoft YaHei UI":L"Segoe UI",nullptr,
            DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,13.f,
            chinese?L"zh-CN":L"en-US",format.GetAddressOf()));
        check(format->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP));
        check(format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR));
        ComPtr<IDWriteTextLayout> layout;
        check(write->CreateTextLayout(message.c_str(),UINT32(message.size()),format.Get(),
            std::max(1.f,width),2048.f,layout.GetAddressOf()));
        return layout;
    }
    float conflictAvailableWidth() const {
        RECT r{};GetClientRect(hwnd,&r);
        auto width=MulDiv(r.right,96,dpi);
        // Reserve the scrolling rail even before its visibility is known, so
        // the measured warning can never become clipped when a rail appears.
        const float pageWidth=std::min(float(ui::pageWidthLimit(ui::Page::Home)),
            float(width-ui::sidebarWidth(width)-14));
        return std::max(1.f,pageWidth-2*(compact?ui::compactInset:ui::inset)-28);
    }
    int commandButtonsHeight(float width) const {
        if(conflictAdviceVisible())return width<340?82:42;
        return coreStartAdviceVisible()?42:0;
    }
    int connectionHeight() const {
        if(!serviceConflict&&!coreStartAdviceVisible())return ui::homeConnectionHeight;
        auto layout=conflictLayout(conflictAvailableWidth());
        DWRITE_TEXT_METRICS m{};check(layout->GetMetrics(&m));
        return std::max(ui::homeConnectionHeight,108+int(std::ceil(m.height))+12+commandButtonsHeight(conflictAvailableWidth()));
    }
    int bodyHeight() const {
        return page==ui::Page::Home?ui::homeHeight(compact,model.totalCount())+connectionHeight()-ui::homeConnectionHeight:
            ui::sectionHeight(page,compact);
    }
    void syncHomeLayout(){
        if(page!=ui::Page::Home||!hwnd)return;
        total=bodyHeight();scroll=std::clamp(scroll,0,std::max(0,total-viewport));
        hits.clear();pressed=hover=0;syncRail();place();
    }
    Rect keyBounds{};
    float origin=0,right=0,pad=ui::inset,labelX=ui::inset+18;
    bool compact=false;
    int total=ui::homeHeight(false,0),cardTop=ui::sectionTop;
    int scroll=0,viewport=ui::homeHeight(false,0),wheel=0;
    void scrollTo(int position) {
        int next=std::clamp(position,0,std::max(0,total-viewport));
        if (scroll==next) return;
        scroll=next;
        hover=0;
        hits.clear();
        syncRail();place();
        repaint();
    }
    void ensureVisible(float top,float bottom) {
        if (top<scroll) scrollTo(int(top));
        else if (bottom>scroll+viewport) scrollTo(int(std::ceil(bottom))-viewport);
    }
    bool startOn=false;
    wstring recvPath;
    void readSettings() {
        startOn=autostartEnabled();
        recvPath=wide(receiveDir());
        code=hotkey();
        selection=selectedPeers();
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
    void repaint() { syncRefreshControl();scheduleStatus();InvalidateRect(hwnd,nullptr,FALSE); }
    void theme() {
        dark=isDark();
        BOOL d=dark;
        DwmSetWindowAttribute(hwnd,20,&d,sizeof d);
        DWORD corner=2; // DWMWCP_ROUND; the OS keeps maximized and snapped edges flush.
        DwmSetWindowAttribute(hwnd,33,&corner,sizeof corner);
        c=palette(dark);
        HIGHCONTRASTW hc{sizeof hc};
        if(SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof hc,&hc,0) && !(hc.dwFlags&HCF_HIGHCONTRASTON)){
            // Windows 11 caption roles; older DWM versions simply ignore them.
            COLORREF bg=RGB(c.bg&255,c.bg&255,c.bg&255), fg=RGB(c.ink&255,c.ink&255,c.ink&255);
            DwmSetWindowAttribute(hwnd,35,&bg,sizeof bg); // DWMWA_CAPTION_COLOR
            DwmSetWindowAttribute(hwnd,36,&fg,sizeof fg); // DWMWA_TEXT_COLOR
        }
        for(auto t:tabs)if(t)InvalidateRect(t,nullptr,FALSE);
        if(refreshButton)InvalidateRect(refreshButton,nullptr,FALSE);
        repaint();
    }
    void reload(bool quiet=false,bool all=false) {
        if(query || netEdit || (quiet && (editing || accountProcess || networkMenu)))return;
        if(!quiet){readSettings();model={};if(all)model.subtitle=ui::refreshing.get();syncHomeLayout();}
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
    void loaded() {
        if (!query || !query->ready) return;
        if(networkMenu){query.reset();return;} // keep open choices tied to their snapshot
        bool withPrefs=query->withPrefs;
        model=std::move(query->model);
        if(query->conflict.has_value()&&query->conflictEpoch==conflictEpoch){serviceConflict=*query->conflict;conflictKnown=true;}
        if(!model.signedIn||model.accountEmail!=logoutAccount)confirmLogout=false;
        // A refresh can reorder peers. Retire stale positional hit/focus IDs.
        hits.clear();pressed=hover=0;if(focus>=firstId)focus=0;
        query.reset();
        if(page==ui::Page::Network&&!withPrefs&&!fixture)reload(true);
        syncHomeLayout();
        repaint();
    }
    bool networkAvailable() const {
        return model.networkEditable()&&!query&&!netEdit&&!accountProcess&&!updateProcess;
    }
    void startNetworkEdit(ui::Control control,const string& value,const string& scope){
        if(!networkAvailable()||model.identity!=scope||
                (control==ui::Control::BypassRoutes&&!model.bypassEditable()))return;
        if(fixture)return;
        netEdit=std::make_shared<EditResult>();
        auto change=ui::setting(control);
        try{worker([q=netEdit,w=hwnd,change,value,scope]{
            try{q->model=ui::Devices::from(editNetwork(scope,change,value));}
            catch(const Error& e){q->error=e.why?e.why:tr(L"网络设置未完成。",L"Network setting not completed.");}
            catch(...){q->error=tr(L"网络设置未完成。",L"Network setting not completed.");}
            q->ready=true;PostMessageW(w,WM_APP+6,0,0);
        });}catch(...){netEdit.reset();throw;}
        repaint();
    }
    void networkLoaded(){
        if(!netEdit||!netEdit->ready)return;
        auto result=std::move(netEdit);
        if(result->error.empty()){
            model=std::move(result->model);hits.clear();pressed=hover=0;if(focus>=firstId)focus=0;
        }else{
            notify(result->error.c_str());reload();
        }
        syncHomeLayout();repaint();
    }
    void networkAction(ui::Control control){
        if(control==ui::Control::AdminConsole||control==ui::Control::DNSConsole){
            if(!fixture)require(reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd,L"open",
                control==ui::Control::AdminConsole?ui::adminUrl:ui::dnsUrl,nullptr,nullptr,SW_SHOWNORMAL))>32);
            return;
        }
        if(control==ui::Control::IPv4||control==ui::Control::IPv6){
            const auto& address=control==ui::Control::IPv4?model.ipv4:model.ipv6;
            if(model.signedIn&&!address.empty()&&!fixture)putClipboard(hwnd,wide(address));
            return;
        }
        if(!networkAvailable()||(control==ui::Control::BypassRoutes&&!model.bypassEditable()))return;
        auto scope=model.identity;
        auto prefs=*model.prefs;
        if(ui::networkToggle(control)){
            startNetworkEdit(control,prefs.enabled(ui::setting(control))?"false":"true",scope);
            return;
        }
        networkMenu=true;Finally done{[&]{networkMenu=false;}};
        if(control==ui::Control::ExitNode){
            vector<string> ids{""};flyout::Rows rows{
                {1,prefs.usingExit()?flyout::Kind::Reset:flyout::Kind::Checked,ui::noExit.get(),L""}};
            for(auto& node:model.exitNodes){
                bool selected=prefs.autoExit.empty()&&(prefs.exitID==node.id||(!prefs.exitIP.empty()&&prefs.exitIP==node.address()));
                ids.push_back(node.id);
                rows.push_back({UINT(ids.size()),selected?flyout::Kind::Checked:flyout::Kind::Desktop,
                    node.name,wide(node.address())+(node.online?L"":tr(L" · 离线",L" · offline"))});
            }
            POINT at{MulDiv(int(origin+exitBounds.left),dpi,96),MulDiv(int(exitBounds.bottom)+bar-scroll,dpi,96)};
            ClientToScreen(hwnd,&at);
            auto selected=flyout::show(hwnd,at,rows);
            if(selected>0&&size_t(selected)<=ids.size()){
                auto& id=ids[selected-1];
                if((id.empty()&&prefs.usingExit())||(!id.empty()&&(prefs.exitID!=id||!prefs.autoExit.empty())))
                    startNetworkEdit(control,id,scope);
            }
        }else if(control==ui::Control::AdvertiseRoutes||control==ui::Control::BypassRoutes){
            const bool bypass=control==ui::Control::BypassRoutes;
            auto previous=bypass?*prefs.bypassRoutes:prefs.routes;
            if(auto edited=editRoutePrompt(hwnd,wide(previous),bypass)){
                // The editor already normalized the value; revalidation here
                // preserves the actual network operation's existing contract.
                auto value=bypass?normalizeBypassRoutes(utf8(*edited)):normalizeSubnetRoutes(utf8(*edited));
                if(value!=previous)startNetworkEdit(control,value,scope);
            }
        }
    }
    int hit(int x,int y) {
        if(x*96.f/dpi<side||y*96.f/dpi<bar)return 0;
        float a=x*96.f/dpi-origin,b=y*96.f/dpi-bar+scroll;
        for (auto it=hits.rbegin();it!=hits.rend();++it) {
            auto r=it->r;
            if (a>=r.left && a<r.right && b>=r.top && b<r.bottom) return it->id;
        }
        return 0;
    }
    void button(int id,Rect r,const wstring& s,bool primary=false,bool enabled=true,bool flat=false,
                Style style=Medium) {
        if (enabled) hits.push_back({id,r});
        bool hot=enabled && (hover==id || pressed==id);
        unsigned fill=primary?(enabled?(hot?c.hoverButton:c.button):c.tint):hot?c.tint:c.panel;
        unsigned ink=!enabled?c.muted:primary?c.onButton:flat?c.accent:c.ink;
        if (primary && enabled && focus==id) box({r.left-3,r.top-3,r.right+3,r.bottom+3},12,c.bg,c.accent);
        if(!primary&&!flat)fill=hot?c.tint:c.bg;
        box(r,9,fill,enabled&&focus==id?c.accent:contrastMode()?c.line:0);
        text(s,r,ink,style,true);
    }
    void toggle(Rect r,bool on) {
        box(r,11,on?c.accent:c.line);
        float cx=on?r.right-11:r.left+11;
        box({cx-8,r.top+3,cx+8,r.bottom-3},8,on?c.onButton:c.panel,on?0:c.muted);
    }
    bool clipboardActionAvailable() const {
        // Checked mode with no saved recipients is still an intentional
        // action: the receiver explains why it did not send. Offline or
        // loading local state remains disabled like the previous Home view.
        return mode==SendMode::Checked?model.state==ui::State::Connected:model.available();
    }
    void drawSendMode(float y){
        const float height=ui::homeModeHeight(compact);
        auto option=[&](int id,SendMode candidate,const wchar_t* label,Rect r){
            hits.push_back({id,r});bool active=mode==candidate,hot=hover==id||pressed==id;
            box(r,8,active?(hot?c.hoverButton:c.button):(hot?c.tint:c.bg),
                focus==id?c.accent:contrastMode()?c.line:0);
            text(label,r,active?c.onButton:c.ink,Small,true);
        };
        if(compact){
            text(ui::sendModeLabel.get(),{pad+12,y+2,right-10,y+22},c.ink,Medium);
            if(right-pad>=245){
                float mid=(pad+right)/2;
                option(modeChooseId,SendMode::ChooseEachTime,ui::sendChooseEachTime.get(),{pad+8,y+28,mid-4,y+68});
                option(modeCheckedId,SendMode::Checked,ui::sendChecked.get(),{mid+4,y+28,right-8,y+68});
            }else{
                option(modeChooseId,SendMode::ChooseEachTime,ui::sendChooseEachTime.get(),{pad+8,y+24,right-8,y+47});
                option(modeCheckedId,SendMode::Checked,ui::sendChecked.get(),{pad+8,y+50,right-8,y+73});
            }
        }else{
            const float w=std::min(142.f,(right-pad-108)/2),left=right-16-2*w;
            text(ui::sendModeLabel.get(),{pad+12,y,left-6,y+height},c.ink,Medium);
            option(modeChooseId,SendMode::ChooseEachTime,ui::sendChooseEachTime.get(),{left,y+9,left+w-4,y+height-9});
            option(modeCheckedId,SendMode::Checked,ui::sendChecked.get(),{left+w+4,y+9,right-12,y+height-9});
        }
    }
    void home(){
        float y=12;
        const float end=y+connectionHeight();
        box({pad,y,right,end},12,c.panel,c.line);
        text(ui::thisDevice.get(),{pad+14,y+5,right-14,y+33},c.ink,Heading);
        auto dot=model.state==ui::State::Connected?c.good:model.state==ui::State::Failed?c.bad:c.muted;
        box({pad+14,y+43,pad+24,y+53},5,dot);
        text(model.subtitle,{pad+32,y+33,right-14,y+63},c.ink,Medium);
        text(model.accountLabel(),{pad+14,y+65,right-14,y+85},c.muted,Small);
        wstring info=model.ipv6.empty()?wstring(model.coreVersionLabel()):wide(model.ipv6);
        text(info,{pad+14,y+86,right-14,y+106},c.muted,Small);
        if(auto layout=conflictLayout(right-pad-28)){
            dc->DrawTextLayout({pad+14,y+108},layout.Get(),paint(c.bad),D2D1_DRAW_TEXT_OPTIONS_CLIP);
            DWRITE_TEXT_METRICS m{};check(layout->GetMetrics(&m));
            float top=y+108+std::ceil(m.height)+6,left=pad+14,last=right-14;
            auto copy=[&](int id,Rect r,const wchar_t* label){
                button(id,r,copiedCommand==id?ui::commandCopied.get():label,false,true,false,Small);
            };
            if(conflictAdviceVisible()){
                if(conflictAvailableWidth()<340){
                    copy(copyStopId,{left,top,last,top+34},ui::copyStopCommand.get());
                    top+=40;copy(copyStartId,{left,top,last,top+34},ui::copyStartCommand.get());
                }else{
                    float mid=(left+last)/2;
                    copy(copyStopId,{left,top,mid-4,top+34},ui::copyStopCommand.get());
                    copy(copyStartId,{mid+4,top,last,top+34},ui::copyStartCommand.get());
                }
            }else if(coreStartAdviceVisible())copy(copyStartId,{left,top,last,top+34},ui::copyStartCommand.get());
        }
        y=end+16;
        group(ui::quickActions,int(y));y+=ui::groupTitleHeight;
        float column=compact?right-pad:(right-pad-8)/2.f;
        auto quick=[&](int index,int id,const wchar_t* label,const wchar_t* icon,bool primary,bool enabled){
            float x=compact?pad:pad+index*(column+8),top=compact?y+index*(ui::homeQuickHeight+8):y;
            Rect rect{x,top,x+column,top+ui::homeQuickHeight};
            button(id,rect,label,primary,enabled,false,Body);
            // Center the text in the remaining lane after the leading icon.
            unsigned ink=!enabled?c.muted:primary?c.onButton:c.accent;
            auto fill=primary?(enabled?((hover==id||pressed==id)?c.hoverButton:c.button):c.tint):
                enabled&&(hover==id||pressed==id)?c.tint:c.panel;
            box({rect.left+2,rect.top+2,rect.right-2,rect.bottom-2},8,fill);
            text(icon,{x+8,top,x+32,rect.bottom},ink,Symbol,true);
            text(label,{x+36,top,rect.right-6,rect.bottom},!enabled?c.muted:primary?c.onButton:c.ink,Small);
        };
        quick(0,clipboardId,ui::send.get(),L"\uE724",true,clipboardActionAvailable());
        quick(1,progressId,ui::progressLabel.get(),L"\uE9D9",false,true);
        y+=ui::homeActionsHeight(compact)+16;
        // Receive location and keyboard shortcut belong to the transfer workflow.
        box({pad,y,right,y+ui::homeFolderHeight+ui::homeShortcutHeight(compact)},12,c.panel,c.line);
        cardTop=int(y);
        if(compact){
            text(ui::receiveFolderLabel.get(),{pad+12,y+1,right-10,y+22},c.ink,Medium);
            text(recvPath,{pad+12,y+21,right-10,y+39},c.muted,Small);
            float mid=(pad+right)/2;
            button(openFolderId,{pad+10,y+39,mid-4,y+63},tr(L"打开",L"Open"),false,true,false,Small);
            button(receiveDirId,{mid+4,y+39,right-10,y+63},ui::change.get(),false,true,false,Small);
        }else{
            text(ui::receiveFolderLabel.get(),{pad+12,y+5,right-188,y+29},c.ink,Medium);
            text(recvPath,{pad+12,y+30,right-188,y+57},c.muted,Small);
            button(openFolderId,{right-178,y+14,right-94,y+52},tr(L"打开",L"Open"),false,true,false,Small);
            button(receiveDirId,{right-86,y+14,right-9,y+52},ui::change.get(),false,true,false,Small);
        }
        y+=ui::homeFolderHeight;
        auto shortcut=ui::rowFor(ui::Control::Shortcut);shortcut.height=ui::homeShortcutHeight(compact);
        row(shortcut,y);y+=shortcut.height+16;
        group(ui::devicesLabel,int(y));
        auto count=std::to_wstring(selection.size())+tr(L" 已勾选",L" selected");
        if(right-pad>=156)text(count,{right-98,y,right,y+ui::groupTitleHeight},c.muted,Small,false,true);
        y+=ui::groupTitleHeight;
        // Mode and saved recipient switches are one workspace. The mode is
        // drawn into the same rounded card, not as a second quick-action block.
        const float modeHeight=ui::homeModeHeight(compact);
        box({pad,y,right,y+modeHeight+8+22+ui::homeDeviceHeight*std::max(1,model.totalCount())},12,c.panel,c.line);
        drawSendMode(y);y+=modeHeight+8;
        text(compact?tr(L"按勾选时使用",L"Use selected only"):ui::selectDevicesHint.get(),
            {pad+12,y,right-82,y+20},c.muted,Small);
        if(!selection.empty())button(clearSelectionId,{right-77,y,right-7,y+21},tr(L"清空勾选",L"Clear"),false,true,true,Small);
        y+=22;
        line(pad+12,y,right-12,y,c.line);
        if(!model.totalCount())text(model.busy()?ui::refreshing.get():tr(L"暂无设备",L"No devices available."),{pad+12,y,right-12,y+ui::homeDeviceHeight},c.muted,Small);
        for(int i=0;i<model.totalCount();++i){
            auto d=model.device(i);if(!d)continue;
            float top=y+i*ui::homeDeviceHeight;
            const int id=firstId+i;bool checked=containsPeerKey(selection,d->key);
            Rect hitRow{pad+3,top+2,right-3,top+ui::homeDeviceHeight-2};
            if(i)line(pad+12,top,right-12,top,c.line);
            hits.push_back({id,hitRow});
            if(checked||hover==id||focus==id)box(hitRow,9,c.tint,focus==id?c.accent:0);
            // Use the same track-and-thumb control as the network/settings
            // switches. Device status stays readable at narrow widths.
            float nameX=compact?pad+12:pad+56;
            if(!compact){
                box({pad+10,top+9,pad+46,top+45},9,d->online?c.tint:c.bg);
                text(d->mobile?L"\uE8EA":L"\uE7F8",{pad+10,top+9,pad+46,top+45},d->online?c.accent:c.muted,Symbol,true);
            }
            text(d->name.empty()?d->label:d->name,{nameX,top+4,right-66,top+28},c.ink,Medium);
            auto detail=d->address+L" · "+(d->online?ui::onlineLabel.get():ui::offlineLabel.get());
            text(detail,{nameX,top+28,right-66,top+49},d->online?c.good:c.muted,Small);
            toggle({right-56,top+16,right-12,top+38},checked);
        }
    }
    void group(const ui::Label& title,int y){
        text(title.get(),{pad+2,float(y),right,float(y+ui::groupTitleHeight-4)},c.muted,Medium);
    }
    void card(int y,int height){cardTop=y;box({pad,float(y),right,float(y+height)},14,c.panel,contrastMode()?c.line:0);}
    void rowIcon(ui::Control control,float y,int height){
        constexpr const wchar_t* glyphs[]={L"\uE77B",L"\uE772",L"\uE8B7",L"\uE72D",L"\uE7E8",L"\uE895",L"\uE713",L"\uE765"};
        constexpr const wchar_t* networkSymbols[]={L"\uE774",L"\uE772",L"\uE774",L"\uE72D",L"\uE950",L"\uE72D",L"\uE72E",L"\uE713",L"\uE774",L"\uE950",L"\uE950"};
        float x=pad+12,cy=y+height/2.f;
        if(control==ui::Control::Folder)folder(x+6,cy-9,c.muted);
        else text(ui::networkControl(control)?networkSymbols[int(control)-ui::networkFirst]:glyphs[(int)control],{x,cy-15,x+30,cy+15},c.muted,Symbol,true);
    }
    void networkRow(const ui::Row& spec,float y){
        auto control=spec.control;int id=networkId+int(control)-ui::networkFirst;
        bool enabled=networkAvailable();
        if(ui::networkToggle(control)){
            bool on=model.prefs&&model.prefs->enabled(ui::setting(control));
            Rect r{pad+5,y+3,right-5,y+spec.height-3};
            if(enabled){hits.push_back({id,r});if(hover==id||focus==id)box(r,11,c.tint,focus==id?c.accent:0);}
            if(!compact)rowIcon(control,y,spec.height);
            float tx=right-65,ty=compact?y+41:y+(spec.height-22)/2;
            text(spec.label.get(),{labelX,y+4,compact?right-12:tx,y+29},enabled?c.ink:c.muted,Medium);
            const auto hint=control==ui::Control::AdvertiseExit?ui::routeApproval.get():
                !model.prefs?ui::unavailable.get():netEdit?tr(L"正在应用…",L"Applying…"):(on?tr(L"已开启",L"On"):tr(L"已关闭",L"Off"));
            text(hint,{labelX,y+28,tx,y+(compact?64:spec.height-4)},c.muted,Small);
            toggle({right-54,ty,right-10,ty+22},on);
            return;
        }
        if(!compact)rowIcon(control,y,spec.height);
        Rect action=compact?Rect{labelX,y+51,right-16,y+86}:Rect{right-16-ui::actionWidth,y+11,right-16,y+47};
        float end=compact?right-16:action.left-12;
        wstring sub,caption;
        switch(control){
        case ui::Control::ExitNode:exitBounds=action;sub=model.exitLabel();caption=ui::select.get();break;
        case ui::Control::AdvertiseRoutes:sub=model.routeLabel();caption=ui::change.get();break;
        case ui::Control::BypassRoutes:sub=model.bypassLabel();caption=ui::change.get();enabled=enabled&&model.bypassEditable();break;
        case ui::Control::AdminConsole:sub=tr(L"管理 Tailnet 设备与路由",L"Manage tailnet devices and routes");caption=tr(L"打开",L"Open");enabled=true;break;
        case ui::Control::DNSConsole:sub=tr(L"管理 Tailnet DNS",L"Manage tailnet DNS");caption=tr(L"打开",L"Open");enabled=true;break;
        case ui::Control::IPv4:case ui::Control::IPv6:{
            auto& address=control==ui::Control::IPv4?model.ipv4:model.ipv6;
            sub=address.empty()?wstring(ui::unavailable.get()):wide(address);
            caption=tr(L"复制",L"Copy");enabled=model.signedIn&&!address.empty();break;}
        default:return;
        }
        text(spec.label.get(),{labelX,y+4,end,y+27},c.ink,Medium);
        text(sub,{labelX,y+26,end,y+48},c.muted,Small);
        button(id,action,caption,false,enabled,false,Small);
    }
    void row(const ui::Row& spec,float y) {
        const auto label=spec.label.get();
        if(y>cardTop)line(labelX,y,right-16,y,c.line);
        if(ui::networkControl(spec.control)){networkRow(spec,y);return;}
        if(spec.control==ui::Control::Autostart){
            if(hover==autostartId)box({pad+6,y+2,right-6,y+spec.height-2},10,c.tint);
            if(!compact)rowIcon(spec.control,y,spec.height);
            hits.push_back({autostartId,{pad,y,right,y+spec.height}});
            text(label,{labelX,y,right-66,y+spec.height},c.ink,Medium);
            toggle({right-54,y+15,right-10,y+37},startOn);return;
        }
        if(!compact)rowIcon(spec.control,y,spec.height);
        // The label and action share a row at normal widths. On a narrow
        // window the entire text lane is available, with the same action below.
        Rect action=compact?Rect{labelX,y+51,right-16,y+86}:Rect{right-16-ui::actionWidth,y+11,right-16,y+47};
        const float end=compact?right-16:action.left-12;
        const wchar_t* caption=L"";wstring sub;int id=0;bool enabled=true,primary=false,bad=false;
        switch(spec.control){
        case ui::Control::Account:
            id=accountId;sub=accountProcess?tr(L"正在处理账号请求…",L"Working…"):model.accountLabel();
            caption=model.signedIn?tr(L"退出登录",L"Sign out"):tr(L"登录账号",L"Sign in");
            if(confirmLogout){sub=tr(L"此设备将断开连接；按 Esc 可取消。",L"This device will disconnect. Esc cancels.");caption=tr(L"确认退出",L"Confirm sign out");}
            enabled=model.serviceReady&&!accountProcess&&!netEdit;primary=!model.signedIn;break;
        case ui::Control::AppUpdate:case ui::Control::CoreUpdate:{
            bool app=spec.control==ui::Control::AppUpdate;
            id=app?appUpdateId:coreUpdateId;sub=app?ui::appVersion():wstring(model.coreVersionLabel());
            enabled=app?!appCheckProcess:(!updateProcess&&!netEdit&&model.serviceReady);
            caption=tr(L"检查更新",L"Check updates");break;}
        case ui::Control::Drive:
            id=driveId;sub=tr(L"本机共享和网络驱动器",L"Local shares and network drives");caption=tr(L"管理",L"Manage");break;
        case ui::Control::Folder:
            id=receiveDirId;sub=recvPath;
            caption=ui::change.get();enabled=true;break;
        case ui::Control::Shortcut:
            id=recordId;keyBounds=action;bad=invalid;
            sub=shortcutHint.empty()?keyLabel(code):shortcutHint;
            if(editing&&shortcutHint.empty())sub=tr(L"按组合键，Enter 保存；Esc 取消。",L"Press keys; Enter saves, Esc cancels.");
            caption=editing?tr(L"保存",L"Save"):ui::setKey.get();enabled=!editing||!invalid;break;
        default:return;
        }
        text(label,{labelX,y+4,end,y+27},c.ink,Medium);
        text(sub,{labelX,y+26,end,y+48},bad?c.bad:c.muted,Small);
        button(id,action,caption,primary,enabled,false,Small);
    }
    void changeKey(){
        if(editing){if(!invalid)commit(code);return;}
        POINT pt{MulDiv(int(origin+keyBounds.left),dpi,96),MulDiv(int(keyBounds.bottom)+bar-scroll,dpi,96)};
        ClientToScreen(hwnd,&pt);
        auto choice=flyout::show(hwnd,pt,{{1,flyout::Kind::Edit,tr(L"录入快捷键…",L"Record shortcut…"),L""},
            {2,flyout::Kind::Reset,tr(L"恢复默认",L"Restore default"),L""},
            {3,flyout::Kind::Stop,tr(L"停用快捷键",L"Disable shortcut"),L""}});
        if(choice==1){edit(true);code=hotkey();shortcutHint.clear();invalid=false;}
        else if(choice==2)commit(defaultKey);
        else if(choice==3)commit(0);
    }
    void draw(HDC h,RECT r) {
        c=palette(dark);
        hits.clear();
        begin(h,r,float(dpi));
        dc->Clear(D2D1::ColorF(c.bg));
        float width=(r.right-r.left)*96.f/dpi,height=(r.bottom-r.top)*96.f/dpi;
        side=ui::sidebarWidth(int(width));
        if(rail&&total>viewport)width=std::max(1.f,width-14.f);
        float contentWidth=std::max(1.f,width-side),pageWidth=std::min(contentWidth,float(ui::pageWidthLimit(page)));
        origin=side+std::floor((contentWidth-pageWidth)/2);
        pad=compact?ui::compactInset:ui::inset;
        right=pageWidth-pad;labelX=pad+(compact?10:48);
        dc->SetTransform(D2D1::Matrix3x2F::Translation(origin,float(bar-scroll)));
        if(page==ui::Page::Home)home();
        else if(page!=ui::Page::Shares)ui::section(*this,page,compact);
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        dc->FillRectangle({0,0,float(side),height},paint(c.sidebar));
        line(float(side)-.5f,0,float(side)-.5f,height,c.line);
        dc->FillRectangle({float(side),0,width,float(bar)},paint(c.bg));
        line(float(side),float(bar)-.5f,width,float(bar)-.5f,c.line);
        if(side==ui::navWide){
            text(L"TailNova",{50,0,float(side)-6,float(bar)},c.ink,Heading);
            if(height>=290)text(ui::appVersion(),{14,height-28,float(side)-8,height-3},c.muted,Small);
        }
        text(ui::sections[(int)page].get(),{float(side)+18,0,width-48,float(bar)},c.ink,Title);
        if(FAILED(dc->EndDraw())){dc.Reset();return;}
        int pixels=MulDiv(28,dpi,96);
        if(brandPixels!=pixels){
            if(brandIcon)DestroyIcon(brandIcon);
            brandPixels=pixels;
            brandIcon=static_cast<HICON>(LoadImageW(fixtureResources?fixtureResources:GetModuleHandleW(nullptr),
                 MAKEINTRESOURCEW(101),IMAGE_ICON,pixels,pixels,LR_DEFAULTCOLOR));
        }
        if(brandIcon)DrawIconEx(h,r.left+MulDiv(side==ui::navWide?14:14,dpi,96),r.top+(MulDiv(bar,dpi,96)-pixels)/2,
            brandIcon,pixels,pixels,0,nullptr,DI_NORMAL);
    }
    wstring chooseFolder() {
        ComPtr<IFileOpenDialog> dialog;
        check(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)));
        DWORD options=0;
        check(dialog->GetOptions(&options));
        options|=FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_PICKFOLDERS;
        check(dialog->SetOptions(options));
        dialog->SetTitle(ui::chooseFolder.get());
        HRESULT shown=dialog->Show(hwnd);
        if (shown==HRESULT_FROM_WIN32(ERROR_CANCELLED)) return L"";
        check(shown);
        ComPtr<IShellItem> item;
        check(dialog->GetResult(&item));
        PWSTR path=nullptr;
        check(item->GetDisplayName(SIGDN_FILESYSPATH,&path));
        Finally free{[&]{CoTaskMemFree(path);}};
        return path;
    }
    void edit(bool enabled) {
        editing=enabled;
        if (editing) SetPropW(hwnd,fieldName,hwnd);
        else RemovePropW(hwnd,fieldName);
    }
    void cancelEdit() {
        if (!editing) return;
        edit(false);
        code=hotkey();
        shortcutHint.clear();
        invalid=false;
    }
    void commit(DWORD value) {
        edit(false);
        invalid=!saveKey(value);
        code=hotkey();
        shortcutHint=invalid?tr(L"快捷键已被占用或无法保存，原设置已保留。",L"Shortcut unavailable. Previous setting kept."):
            value?tr(L"快捷键已保存。",L"Shortcut saved."):tr(L"全局快捷键已停用。",L"Global shortcut disabled.");
        focus=recordId;
    }
    void recorded(DWORD value) {
        if (!editing) return;
        invalid=!value || !validKey(value);
        if (!invalid) code=value;
        shortcutHint=invalid?tr(L"请使用 Ctrl 或 Alt 加字母、数字、空格或 F1–F11。",L"Use Ctrl or Alt with a letter, digit, Space or F1–F11."):
            tr(L"按 Enter 保存，Esc 取消。",L"Enter saves, Esc cancels.");
        repaint();
    }
    void action(int id) {
        if(id!=accountId)confirmLogout=false;
        if (editing && id!=recordId) cancelEdit();
        try {
            if(id>=firstId){
                if(page!=ui::Page::Home)return;
                auto d=model.device(id-firstId);if(!d)return;
                auto next=selection;
                bool checked=!containsPeerKey(next,d->key);
                if(!togglePeerKey(next,d->key,checked)){
                    if(checked&&!fixture)notify(tr(L"勾选设备数量已达上限。",L"The recipient selection limit has been reached."));
                    return;
                }
                if(!fixture)setSelectedPeers(next);
                selection=std::move(next);focus=id;repaint();return;
            }
            focus=id;
            if(id>=networkId&&id<networkId+ui::networkCount){networkAction(static_cast<ui::Control>(ui::networkFirst+id-networkId));repaint();return;}
            switch (id) {
            case clipboardId:
#ifdef TN_RESIZE_TEST
                if(fixture&&clipboardActionAvailable()){verifyClipboardBatchDispatch(mode,selection);++fixtureClipboardVerified;break;}
#endif
                if(!fixture&&clipboardActionAvailable())requestClipboardSend();
                break;
            case modeChooseId: case modeCheckedId:{
                auto next=id==modeChooseId?SendMode::ChooseEachTime:SendMode::Checked;
                if(mode!=next){if(!fixture)setSendMode(next);mode=next;}
                break;
            }
            case copyStopId: case copyStartId:{
                if(page!=ui::Page::Home||(id==copyStopId&&!conflictAdviceVisible())||
                    (id==copyStartId&&!conflictAdviceVisible()&&!coreStartAdviceVisible()))break;
                wstring command=id==copyStopId?ui::stopOfficialCommand:ui::startCoreCommand;
                if(fixture)fixtureCommand=command;else putClipboard(hwnd,command);
                copiedCommand=id;break;
            }
            case clearSelectionId: if(!fixture)setSelectedPeers({});selection.clear();break;
            case progressId: if(!fixture)requestSendProgress();break;
            case openFolderId: if(!fixture)openReceiveFolder(hwnd);break;
            case driveId: switchPage(ui::Page::Shares);break;
            case appUpdateId: {
                if(appCheckProcess)break;
                auto exe=known(FOLDERID_ProgramFiles)+L"\\TailNova\\bin\\tailnova.exe";
                auto args=wstring(L"--tailnova-gui-app-check ")+ui::appVersion()+(chinese?L" --ui-zh":L" --ui-en");
                auto p=launch(exe,args,true);appCheckProcess=std::move(p.process);
                SetTimer(hwnd,44,300,nullptr);repaint();break;
            }
            case coreUpdateId: {
                if(updateProcess || netEdit || !model.serviceReady || activeBackend()!=Backend::Private)break;
                auto exe=known(FOLDERID_ProgramFiles)+L"\\TailNova\\bin\\tailnova.exe";
                auto p=launch(exe,chinese?L"update --ui-zh":L"update --ui-en",true);
                updateProcess=std::move(p.process);SetTimer(hwnd,43,300,nullptr);repaint();break;
            }
            case accountId: {
                if(netEdit)break;
                if (accountProcess || !model.serviceReady) break;
                if (activeBackend()!=Backend::Private) break;
                if(model.signedIn){
                    if(!confirmLogout || logoutAccount!=model.accountEmail){confirmLogout=true;logoutAccount=model.accountEmail;break;}
                    confirmLogout=false;
                }
                auto exe=known(FOLDERID_ProgramFiles)+L"\\TailNova\\bin\\tailnova.exe";
                auto p=launch(exe,model.signedIn?L"--tailnova-gui-account logout":L"--tailnova-gui-account login",true);
                accountProcess=std::move(p.process);
                SetTimer(hwnd,42,300,nullptr);
                break;
            }
            case recordId: changeKey();break;
            case receiveDirId: {
                auto folder=chooseFolder();
                if (!folder.empty() && folder!=recvPath) { setReceiveDir(utf8(folder)); recvPath=folder; }
                break;
            }
            case autostartId: setAutostart(!startOn); startOn=autostartEnabled(); break;
            default: break;
            }
        } catch (Error& e) {
            notify(e.why?e.why:tr(L"操作失败，请检查文件、设备和 Tailscale。",L"Check your files, devices and Tailscale."));
        } catch (...) {
            notify(nullptr);
        }
        repaint();
    }
    bool key(int k) {
        if(!editing&&GetKeyState(VK_CONTROL)<0 && k>=49 && k<49+ui::pageCount){switchPage((ui::Page)(k-49));return true;}
        if (k==VK_ESCAPE) {
            if(confirmLogout){confirmLogout=false;repaint();return true;}
            if (editing) { cancelEdit(); repaint(); return true; }
            return false;
        }
        if (editing && k!=VK_TAB) {
            if (k==VK_RETURN) { if (!invalid) commit(code); }
            else if (k==VK_F4 && GetKeyState(VK_MENU)<0) return false;
            else if (k!=VK_CONTROL && k!=VK_MENU && k!=VK_SHIFT) {
                int mods=(GetKeyState(VK_CONTROL)<0?MOD_CONTROL:0)|(GetKeyState(VK_MENU)<0?MOD_ALT:0)|
                    (GetKeyState(VK_SHIFT)<0?MOD_SHIFT:0);
                recorded(MAKELONG(mods,k));
            }
            repaint();
            return true;
        }
        if(k==VK_F5){refreshGlobal();return true;}
        if(k==VK_PRIOR||k==VK_NEXT||k==VK_HOME||k==VK_END){
            scrollTo(k==VK_HOME?0:k==VK_END?total:scroll+(k==VK_NEXT?viewport:-viewport));
            return true;
        }
        if (k==VK_TAB && !hits.empty()) {
            if (editing) cancelEdit();
            int i=0,count=int(hits.size());
            while (i<count && hits[i].id!=focus) ++i;
            auto next=hits[i==count?0:(i+(GetKeyState(VK_SHIFT)<0?count-1:1))%count];
            focus=next.id;
            ensureVisible(next.r.top-6,next.r.bottom+6);
            repaint();
            return true;
        }
        if ((k==VK_UP || k==VK_DOWN) && page==ui::Page::Home && model.totalCount()>0 && focus>=firstId) {
            int i=std::clamp(focus-firstId+(k==VK_DOWN?1:-1),0,model.totalCount()-1);
            focus=firstId+i;
            auto at=std::find_if(hits.begin(),hits.end(),[&](const Area& a){return a.id==focus;});
            if(at!=hits.end())ensureVisible(at->r.top,at->r.bottom);
            repaint();return true;
        }
        if (k==VK_RETURN || k==VK_SPACE) {
            if (focus) {
                action(focus);
                return true;
            }
        }
        return false;
    }
    LRESULT handle(UINT msg,WPARAM wp,LPARAM lp) {
        int x=short(LOWORD(lp)),y=short(HIWORD(lp));
        switch (msg) {
        case WM_CREATE: controls();return 0;
        case WM_DRAWITEM:if(navDraw((DRAWITEMSTRUCT*)lp))return TRUE;break;
        case WM_COMMAND:
            if(LOWORD(wp)==refreshId&&HIWORD(wp)==BN_CLICKED){refreshGlobal();return 0;}
            if(LOWORD(wp)>=80&&LOWORD(wp)<80+ui::pageCount){switchPage((ui::Page)(LOWORD(wp)-80));return 0;}break;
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
            if(wp==SIZE_MINIMIZED){if(drive)SendMessageW(drive,TN_DRIVE_VISIBILITY,FALSE,0);stopStatusFeed();return 0;}
            startStatusFeed();
            if(drive&&page==ui::Page::Shares&&visibleStatus())SendMessageW(drive,TN_DRIVE_VISIBILITY,TRUE,0);
            hits.clear();
            hover=pressed=0;
            RECT client{};GetClientRect(hwnd,&client);
            viewport=std::max(1,MulDiv(client.bottom,96,dpi)-bar);
            // The inset rail does not affect the width breakpoint.
            int width=client.right;
            side=ui::sidebarWidth(MulDiv(width,96,dpi));
            compact=MulDiv(width,96,dpi)<ui::compactBelow;
            int measured=drive?(int)(INT_PTR)GetPropW(drive,L"TailNova.DriveHeight"):0;
            driveHeight=measured>0?measured:(MulDiv(width,96,dpi)-side<450?800:660);
            bool newGuide=page==ui::Page::Shares && drive && GetPropW(drive,L"TailNova.SetupOnly");
            if(guideOnly!=newGuide)scroll=0;
            guideOnly=newGuide;
            total=page==ui::Page::Shares?(guideOnly?0:ui::sectionTop)+driveHeight:bodyHeight();
            if(page==ui::Page::Home&&focus>=firstId&&model.device(focus-firstId)){
                int bottom=total-16-(model.totalCount()-1-(focus-firstId))*ui::homeDeviceHeight;
                if(bottom-ui::homeDeviceHeight<scroll)scroll=bottom-ui::homeDeviceHeight;
                if(bottom>scroll+viewport)scroll=bottom-viewport;
            }
            scroll=std::clamp(scroll,0,std::max(0,total-viewport));
            syncRail();
            place();repaint();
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
            if (!IsRectEmpty(&r)) draw(h,r);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
            if((HWND)lp==clip){auto dc=(HDC)wp;auto color=dark?RGB(0,0,0):RGB(255,255,255);
                SetBkColor(dc,color);SetDCBrushColor(dc,color);return (LRESULT)GetStockObject(DC_BRUSH);}break;
        case WM_ERASEBKGND: return 1;
        case WM_SETTINGCHANGE: case WM_THEMECHANGED: theme();if(drive)SendMessageW(drive,msg,wp,lp);for(auto t:tabs)if(t)InvalidateRect(t,nullptr,TRUE);return 0;
        case WM_DPICHANGED: {
            dpi=HIWORD(wp);
            auto r=(RECT*)lp;
            SetWindowPos(hwnd,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);
            repaint();
            return 0;
        }
        case setupQuitMessage:
            SetTimer(hwnd,46,200,nullptr);
            PostMessageW(hwnd,WM_TIMER,46,0); return 0;
        case WM_TIMER:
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
            if (wp==44 && appCheckProcess && WaitForSingleObject(appCheckProcess,0)==WAIT_OBJECT_0) {
                DWORD code=1;GetExitCodeProcess(appCheckProcess,&code);
                appCheckProcess.close();KillTimer(hwnd,44);repaint();
                if(code==3)modernPrompt(hwnd,tr(L"无法显示更新提示。请稍后重试。",L"Could not display the update prompt. Try again later."),title,MB_ICONERROR);
            }
            if (wp==43 && updateProcess && WaitForSingleObject(updateProcess,0)==WAIT_OBJECT_0) {
                DWORD code=1;GetExitCodeProcess(updateProcess,&code);
                updateProcess.close();KillTimer(hwnd,43);reload();repaint();
                if(code==3)modernPrompt(hwnd,tr(L"无法显示更新提示。请检查当前状态或稍后重试。",L"Could not display the update prompt. Check the current status or try again later."),title,MB_ICONERROR);
            }
            if (wp==42 && accountProcess && WaitForSingleObject(accountProcess,0)==WAIT_OBJECT_0) {
                DWORD code=1; GetExitCodeProcess(accountProcess,&code); accountProcess.close(); KillTimer(hwnd,42);
                if (code) modernPrompt(hwnd,tr(L"账号操作未完成。请检查内置服务、网络、默认浏览器和当前用户权限后重试。",
                    L"Account action did not finish. Check the core, connection, default browser and permissions, then try again."),title,MB_OK|MB_ICONWARNING);
                reload(); repaint();
            }
            return 0;
        case WM_SHOWWINDOW:
            if(!wp){if(drive)SendMessageW(drive,TN_DRIVE_VISIBILITY,FALSE,0);stopStatusFeed();}
            else {startStatusFeed();if(drive&&page==ui::Page::Shares)SendMessageW(drive,TN_DRIVE_VISIBILITY,TRUE,0);}
            break;
        case WM_ACTIVATE:
            if(LOWORD(wp)!=WA_INACTIVE&&!fixture){
                startStatusFeed();invalidateStatus();
                if(page==ui::Page::Shares&&drive)PostMessageW(drive,TN_DRIVE_CHECK,0,0);
            }
            break;
        case statusFeedMessage:statusNotified(wp);return 0;
        case backendChangedMessage:
            stopStatusFeed();
            {query.reset();confirmLogout=false;model={};syncHomeLayout();startStatusFeed();invalidateStatus(true);repaint();}
            return 0;
        case TN_DRIVE_REMEASURE:
            if(page==ui::Page::Shares){
                RECT r{};GetClientRect(hwnd,&r);SendMessageW(hwnd,WM_SIZE,0,MAKELPARAM(r.right,r.bottom));
                if(wp&&drive)if(auto child=GetDlgItem(drive,int(wp));child&&IsWindowVisible(child)){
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
            TRACKMOUSEEVENT t{sizeof t,TME_LEAVE,hwnd,0}; TrackMouseEvent(&t);
            int id=hit(x,y);
            if (hover!=id) { hover=id; repaint(); }
            SetCursor(LoadCursorW(nullptr,id?IDC_HAND:IDC_ARROW));
            return 0;
        }
        case WM_MOUSELEAVE: hover=0; repaint(); return 0;
        case WM_LBUTTONDOWN:
            pressed=hit(x,y); SetFocus(hwnd); SetCapture(hwnd); repaint(); return 0;
        case WM_LBUTTONUP: {
            int id=std::exchange(pressed,0); ReleaseCapture();
            if (id==hit(x,y)) action(id);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            wheel+=GET_WHEEL_DELTA_WPARAM(wp);
            int steps=wheel/WHEEL_DELTA;
            wheel%=WHEEL_DELTA;
            scrollTo(scroll-steps*48);
            return 0;
        }
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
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
    auto size=windowSize(920,690,state.dpi);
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
        if (stopping && MsgWaitForMultipleObjectsEx(1,&stopping,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==WAIT_OBJECT_0) {
            DestroyWindow(hwnd); break;
        }
        MSG msg;
        if (stopping) {
            if (!PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) continue;
            if (msg.message==WM_QUIT) break;
        } else if (GetMessageW(&msg,nullptr,0,0)<=0) break;
        desktopInputCue(state.hwnd,msg.message);
        if(msg.message==WM_KEYDOWN&&msg.wParam==VK_F5&&!state.editing&&(msg.hwnd==hwnd||IsChild(hwnd,msg.hwnd))){state.refreshGlobal();continue;}
        if(msg.message==WM_KEYDOWN && !state.editing && (msg.hwnd==hwnd||IsChild(hwnd,msg.hwnd)) &&
            GetKeyState(VK_CONTROL)<0 && msg.wParam>=49 && msg.wParam<49+ui::pageCount){
            state.switchPage((ui::Page)(msg.wParam-49));continue;}
        // F6 moves between the native navigation rail and the content. Tab
        // moves inside the rail, then to refresh and the page's own controls.
        if(msg.message==WM_KEYDOWN&&!state.editing&&(msg.hwnd==hwnd||IsChild(hwnd,msg.hwnd))){
            auto f=GetFocus();int nav=-1;
            for(int i=0;i<ui::pageCount;++i)if(state.tabs[i]==f)nav=i;
            if(msg.wParam==VK_F6){SetFocus(nav>=0||f==state.refreshButton?hwnd:state.tabs[int(state.page)]);continue;}
            if(msg.wParam==VK_TAB&&(nav>=0||f==state.refreshButton)){
                bool back=GetKeyState(VK_SHIFT)<0;
                if(f==state.refreshButton)SetFocus(back?state.tabs[ui::pageCount-1]:hwnd);
                else if(back&&nav==0)SetFocus(hwnd);
                else if(!back&&nav==ui::pageCount-1)SetFocus(state.refreshButton);
                else SetFocus(state.tabs[nav+(back?-1:1)]);
                continue;
            }
        }
        if(state.page==ui::Page::Shares&&state.drive&&IsDialogMessageW(state.drive,&msg))continue;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
}
// Used only by the offline test executable, with synthetic device names.
#ifdef TN_RESIZE_TEST
// Hidden real window exercises WM_SIZE, the native scrollbar and Direct2D
// hit targets without launching a receiver, reading a clipboard or signing in.
void verifyDesktopQuit() {
    if(!GetEnvironmentVariableW(L"TN_TEST_SHELL_PICKER",nullptr,0))return;
    // Run on the isolated test desktop. Exercise the tray's actual shared Quit
    // handler, main WndProc and a nested modal. No receiver or network is opened.
    Window state; WNDCLASSW wc{};wc.lpfnWndProc=proc;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"TailNova.UI";
    require(RegisterClassW(&wc)!=0 || GetLastError()==ERROR_CLASS_ALREADY_EXISTS);
    HWND owner=CreateWindowW(wc.lpszClassName,L"test",WS_OVERLAPPEDWINDOW,0,0,200,200,nullptr,nullptr,wc.hInstance,&state);
    require(owner);
    Finally cleanup{[&]{if(IsWindow(owner))DestroyWindow(owner);UnregisterClassW(wc.lpszClassName,wc.hInstance);}};
    HWND modal=CreateWindowW(L"#32770",L"fixture",WS_POPUP,0,0,100,100,owner,nullptr,wc.hInstance,nullptr);
    require(modal);EnableWindow(owner,FALSE);
    WNDPROC close=[](HWND h,UINT msg,WPARAM w,LPARAM l)->LRESULT {
        if(msg==WM_CLOSE){EnableWindow(GetWindow(h,GW_OWNER),TRUE);DestroyWindow(h);return 0;}
        return DefWindowProcW(h,msg,w,l);
    };
    SetWindowLongPtrW(modal,GWLP_WNDPROC,(LONG_PTR)close);
    Handle signal(CreateEventW(nullptr,TRUE,FALSE,nullptr));require(signal);
    auto previous=stopping;stopping=signal;
    Finally reset{[&]{stopping=previous;}};
    ui::activate(ui::Quit,[]{},[]{},[]{},[]{},[]{},quitDesktop);
    require(WaitForSingleObject(signal,0)==WAIT_OBJECT_0);
    auto deadline=GetTickCount64()+3500;
    while(IsWindow(owner) && GetTickCount64()<deadline){
        MSG msg;
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        Sleep(10);
    }
    require(!IsWindow(owner) && !IsWindow(modal));
}
void verifyWindowResize() {
    Window s;
    WNDCLASSW cls{};cls.lpfnWndProc=proc;cls.hInstance=GetModuleHandleW(nullptr);
    cls.lpszClassName=L"TailNova.Test.Resize";RegisterClassW(&cls);
    HWND wnd=CreateWindowExW(WS_EX_TOOLWINDOW,cls.lpszClassName,L"",windowStyle,
        0,0,400,400,nullptr,nullptr,cls.hInstance,&s);require(wnd);
    Finally close{[&]{DestroyWindow(wnd);}};
    wchar_t appPath[32768]{};require(GetModuleFileNameW(nullptr,appPath,32768)>0);
    wstring gui=appPath;gui.resize(gui.find_last_of(wchar_t(92))+1);gui+=L"TailNova.exe";
    auto resource=LoadLibraryExW(gui.c_str(),nullptr,LOAD_LIBRARY_AS_DATAFILE);require(resource);
    Finally releaseResource{[&]{FreeLibrary(resource);}};
    s.recvPath=L"C:\\Users\\Public\\Downloads\\TailNova";s.fixture=true;s.fixtureResources=(HINSTANCE)resource;
    s.dpi=GetDpiForWindow(wnd);ShowWindow(wnd,SW_SHOWNOACTIVATE);
    require(s.page==ui::Page::Home && !GetDlgItem(wnd,80+ui::pageCount));
    SendMessageW(wnd,WM_COMMAND,80+ui::pageCount,0);require(s.page==ui::Page::Home);
    require(s.refreshButton&&IsWindowVisible(s.refreshButton)&&IsWindowEnabled(s.refreshButton));
    auto refresh=[&]{
        int before=s.fixtureRefreshes;SendMessageW(s.refreshButton,BM_CLICK,0,0);
        require(s.fixtureRefreshes==before+1&&s.key(VK_F5)&&s.fixtureRefreshes==before+2);
    };
    refresh();
    SendMessageW(s.tabs[(int)ui::Page::Network],BM_CLICK,0,0);require(s.page==ui::Page::Network);refresh();
    SendMessageW(s.tabs[(int)ui::Page::Shares],BM_CLICK,0,0);refresh();
    auto embedded=s.drive;require(embedded && GetAncestor(embedded,GA_ROOT)==wnd && IsWindowVisible(embedded));
    SendMessageW(s.tabs[(int)ui::Page::Settings],BM_CLICK,0,0);require(!IsWindowVisible(embedded)&&s.page==ui::Page::Settings);
    SendMessageW(s.tabs[(int)ui::Page::Shares],BM_CLICK,0,0);require(s.drive==embedded&&IsWindowVisible(embedded));
    SendMessageW(s.tabs[(int)ui::Page::Settings],BM_CLICK,0,0);require(s.page==ui::Page::Settings&&!IsWindowVisible(embedded));
    Network net;net.online=true;net.hasAccount=true;net.accountEmail="demo@example.test";net.coreVersion="1.106.6";net.backend="Running";net.peers={{"42:one","100.64.0.2",L"Demo"}};
    net.pc="100.64.0.1";net.ipv6="fd7a:115c:a1e0::1";net.identity="42:pc";net.prefs=NetworkPrefs{};net.prefs->bypassRoutes="192.0.2.1/32";
    for(int i=3;i<=4;++i)net.peers.push_back({"42:"+std::to_string(i),"100.64.0."+std::to_string(i),L"Fixture"});
    net.offlinePeers.push_back({"42:offline","100.64.0.15",L"Offline phone",true});
    net.offlinePeers.push_back({"42:offline2","100.64.0.16",L"Offline desktop"});
    s.model=ui::Devices::from(std::move(net));s.selection={};
    s.switchPage(ui::Page::Home);
    {RECT r{};GetClientRect(wnd,&r);auto dc=GetDC(wnd);s.draw(dc,r);ReleaseDC(wnd,dc);
        for(int id:std::array<int,9>{clipboardId,progressId,openFolderId,receiveDirId,recordId,firstId,firstId+1,modeChooseId,modeCheckedId})require(std::any_of(s.hits.begin(),s.hits.end(),[&](const Area& a){return a.id==id;}));
        require(s.total==ui::homeHeight(s.compact,s.model.totalCount()));
        auto area=[&](int id){
            require(std::count_if(s.hits.begin(),s.hits.end(),[&](const Area& a){return a.id==id;})==1);
            return std::find_if(s.hits.begin(),s.hits.end(),[&](const Area& a){return a.id==id;});
        };
        auto choose=area(modeChooseId),checked=area(modeCheckedId),first=area(firstId);
        require(area(clipboardId)->r.bottom<=choose->r.top&&area(progressId)->r.bottom<=choose->r.top&&
            area(recordId)->r.bottom<=choose->r.top&&area(recordId)<choose&&choose<checked&&checked<first);
        require(choose->r.bottom<=first->r.top&&checked->r.bottom<=first->r.top&&
            first->r.top-checked->r.bottom<=45);
        require(s.mode==SendMode::ChooseEachTime);
        s.action(firstId);s.action(firstId+1);s.action(firstId+s.model.count());
        require(s.selection.size()==3&&containsPeerKey(s.selection,"42:offline"));
        require(s.model.onlineSelection(s.selection).size()==2);
        s.action(firstId+1);require(s.selection.size()==2);s.action(firstId+1);
        s.action(clearSelectionId);require(s.selection.empty());
        s.action(firstId);s.action(firstId+s.model.count());require(s.selection.size()==2);
        auto target=std::find_if(s.hits.begin(),s.hits.end(),[](const Area& a){return a.id==clipboardId;});
        require(target!=s.hits.end());auto rect=target->r;s.ensureVisible(rect.top,rect.bottom);
        auto redraw=GetDC(wnd);s.draw(redraw,r);ReleaseDC(wnd,redraw);
        int px=MulDiv(int(s.origin+(rect.left+rect.right)/2),s.dpi,96);
        int py=MulDiv(int(s.bar-s.scroll+(rect.top+rect.bottom)/2),s.dpi,96);
        SendMessageW(wnd,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(px,py));
        SendMessageW(wnd,WM_LBUTTONUP,0,MAKELPARAM(px,py));
        require(s.fixtureClipboardVerified==1);
        auto remembered=s.selection;
        s.focus=modeCheckedId;require(s.key(VK_SPACE));
        require(s.mode==SendMode::Checked&&s.selection==remembered);
        s.action(clipboardId);require(s.fixtureClipboardVerified==2);
        s.action(clearSelectionId);require(s.selection.empty());
        s.action(clipboardId);require(s.fixtureClipboardVerified==3);
        s.action(firstId);s.action(firstId+s.model.count());require(s.selection==remembered);
        s.focus=modeChooseId;require(s.key(VK_RETURN));
        require(s.mode==SendMode::ChooseEachTime&&s.selection==remembered);
        s.action(modeCheckedId);
    }
    {
        wchar_t preview[32768]{};
        if(GetEnvironmentVariableW(L"TN_TEST_WORKSPACE_PREVIEW",preview,32768)){
            const bool language=chinese,wasDark=s.dark;const auto mode=s.mode;const auto subtitle=s.model.subtitle;
            auto resetFonts=[&]{for(auto& family:s.fonts)for(auto& font:family)font.Reset();};
            auto capture=[&](const wchar_t* variant,bool zh){
                RedrawWindow(wnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
                RECT r{};GetClientRect(wnd,&r);HDC screen=GetDC(wnd),dc=CreateCompatibleDC(screen);
                auto bitmap=CreateCompatibleBitmap(screen,r.right,r.bottom);require(dc&&bitmap);
                auto previous=SelectObject(dc,bitmap);require(PrintWindow(wnd,dc,PW_CLIENTONLY));
                SelectObject(dc,previous);DeleteDC(dc);ReleaseDC(wnd,screen);
                Payload png;png.bitmap={bitmap,[](void* image){DeleteObject(image);}};encodeImage(png);
                auto file=wstring(preview)+L"\\Windows-send-mode-"+variant+(s.dark?L"-dark":L"")+(zh?L"-zh.png":L"-en.png");
                Handle output(CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
                require(output);writeAll(output,png.png.data(),png.png.size());
            };
            for(bool zh:{false,true}){
                chinese=zh;resetFonts();s.model.subtitle=wstring(tr(L"已连接",L"Connected"))+L" · 100.64.0.1";
                for(bool dark:{false,true})for(bool narrow:{false,true}){
                    s.dark=dark;s.c=palette(dark);
                    s.mode=narrow?SendMode::ChooseEachTime:SendMode::Checked;
                    auto dim=windowSize(narrow?360:920,narrow?620:820,s.dpi);
                    SetWindowPos(wnd,nullptr,0,0,dim.cx,dim.cy,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE);
                    s.scrollTo(0);capture(narrow?L"compact":L"wide",zh);
                    if(narrow){s.scrollTo(s.total);capture(L"compact-devices",zh);}
                }
            }
            chinese=language;resetFonts();s.mode=mode;s.model.subtitle=subtitle;s.dark=wasDark;s.c=palette(wasDark);s.scrollTo(0);
        }
    }
    {
        auto saved=s.model;const bool language=chinese;
        for(bool zh:{false,true}){
            chinese=zh;
            // Use the actual GUI message and re-measure the real window.
            for(int width:{320,920}){
                auto dim=windowSize(width,620,s.dpi);
                SetWindowPos(wnd,nullptr,0,0,dim.cx,dim.cy,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE);
                s.model=saved;SendMessageW(wnd,conflictChangedMessage,TRUE,0);
                require(!s.conflictAdviceVisible()&&s.conflictText().find(L"Stop-Service")==wstring::npos);
                s.model={};s.model.state=ui::State::Failed;
                s.model.subtitle=tr(L"核心不可用",L"Core unavailable");
                SendMessageW(wnd,conflictChangedMessage,TRUE,0);
                auto recovery=s.conflictText();auto stop=recovery.find(L"Stop-Service -Name Tailscale");
                auto start=recovery.find(L"Start-Service -Name TailNovaCore");
                require(s.conflictAdviceVisible()&&stop!=wstring::npos&&start!=wstring::npos&&stop<start);
                require(s.connectionHeight()>ui::homeConnectionHeight&&s.total==s.bodyHeight());
                auto layout=s.conflictLayout(s.conflictAvailableWidth());DWRITE_TEXT_METRICS metrics{};
                check(layout->GetMetrics(&metrics));require(metrics.height+108<=s.connectionHeight());
                RECT r{};GetClientRect(wnd,&r);auto dc=GetDC(wnd);s.draw(dc,r);ReleaseDC(wnd,dc);
                require(std::none_of(s.hits.begin(),s.hits.end(),[](const Area& a){return a.id==clipboardId;}));
                // Optional screenshots of the real isolated Home window, not
                // a mock drawing or any installed service's current state.
                auto snapshotAdvice=[&](const wchar_t* variant){
                    wchar_t preview[32768]{};
                    if(!GetEnvironmentVariableW(L"TN_TEST_CONFLICT_PREVIEW",preview,32768))return;
                    s.scrollTo(0);
                    RedrawWindow(wnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
                    HDC screen=GetDC(wnd),capture=CreateCompatibleDC(screen);
                    auto bitmap=CreateCompatibleBitmap(screen,r.right,r.bottom);require(capture&&bitmap);
                    auto previous=SelectObject(capture,bitmap);require(PrintWindow(wnd,capture,PW_CLIENTONLY));
                    SelectObject(capture,previous);DeleteDC(capture);ReleaseDC(wnd,screen);
                    Payload png;png.bitmap={bitmap,[](void* image){DeleteObject(image);}};encodeImage(png);
                    auto filename=wstring(preview)+L"\\Windows-"+variant+L"-"+(width==320?L"compact-":L"wide-")+(zh?L"zh.png":L"en.png");
                    Handle file(CreateFileW(filename.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
                    require(file);writeAll(file,png.png.data(),png.png.size());
                };
                snapshotAdvice(L"conflict");
                require(std::any_of(s.hits.begin(),s.hits.end(),[](const Area& a){return a.id==copyStopId;}));
                s.action(copyStopId);require(s.fixtureCommand==ui::stopOfficialCommand&&s.copiedCommand==copyStopId);
                s.action(copyStartId);require(s.fixtureCommand==ui::startCoreCommand&&s.copiedCommand==copyStartId);
                SendMessageW(wnd,conflictChangedMessage,FALSE,0);
                require(!s.conflictAdviceVisible()&&s.coreStartAdviceVisible());
                require(s.conflictText().find(L"Start-Service -Name TailNovaCore")!=wstring::npos&&s.conflictText().find(L"Stop-Service")==wstring::npos);
                require(s.connectionHeight()>ui::homeConnectionHeight&&s.total==s.bodyHeight());
                layout=s.conflictLayout(s.conflictAvailableWidth());check(layout->GetMetrics(&metrics));
                require(metrics.height+108<=s.connectionHeight());
                snapshotAdvice(L"core-start");
                s.fixtureCommand.clear();s.action(copyStopId);require(s.fixtureCommand.empty());
                s.action(copyStartId);require(s.fixtureCommand==ui::startCoreCommand);
                s.copiedCommand=0;
                s.model.serviceReady=true;s.syncHomeLayout();
                require(!s.coreStartAdviceVisible()&&s.conflictText().empty());
                s.model=saved;s.syncHomeLayout();
                require(s.conflictText().empty()&&s.connectionHeight()==ui::homeConnectionHeight&&s.total==s.bodyHeight());
            }
        }
        chinese=language;s.model=std::move(saved);s.syncHomeLayout();
    }
    s.switchPage(ui::Page::Network);
    {RECT r{};GetClientRect(wnd,&r);auto dc=GetDC(wnd);s.draw(dc,r);ReleaseDC(wnd,dc);
        for(int i=0;i<ui::networkCount;++i)require(std::any_of(s.hits.begin(),s.hits.end(),[&](const Area& a){return a.id==networkId+i;}));}
    s.switchPage(ui::Page::Settings);
    s.serviceConflict=true;require(s.model.bypassEditable());s.serviceConflict=false;
    { // Render the real bundled brand icon, not a substitute glyph.
        auto outer=windowSize(840,630,s.dpi);
        SetWindowPos(wnd,nullptr,0,0,outer.cx,outer.cy,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE);
        RECT r{};GetClientRect(wnd,&r);
        HDC offscreen=CreateCompatibleDC(nullptr);
        BITMAPINFO bi{};bi.bmiHeader={sizeof(BITMAPINFOHEADER),r.right,-r.bottom,1,32,BI_RGB};
        void* data=nullptr;auto bitmap=CreateDIBSection(offscreen,&bi,DIB_RGB_COLORS,&data,nullptr,0);
        require(offscreen&&bitmap&&data);
        auto previous=SelectObject(offscreen,bitmap);
        Finally free{[&]{SelectObject(offscreen,previous);DeleteObject(bitmap);DeleteDC(offscreen);}};
        s.draw(offscreen,r);GdiFlush();
        require(s.brandIcon&&s.brandPixels==MulDiv(28,s.dpi,96));
        const auto* pixels=static_cast<const DWORD*>(data);
        int x0=MulDiv(14,s.dpi,96),y0=(MulDiv(s.bar,s.dpi,96)-s.brandPixels)/2,colors=0;
        for(int y=y0;y<y0+s.brandPixels;++y)for(int x=x0;x<x0+s.brandPixels;++x){
            auto p=pixels[y*r.right+x];
            if(GetRValue(p)!=GetGValue(p)||GetGValue(p)!=GetBValue(p))++colors;
        }
        require(colors>s.brandPixels*s.brandPixels/4);
    }
    wchar_t previewDir[32768]{};
    if(GetEnvironmentVariableW(L"TN_TEST_WORKSPACE_PREVIEW",previewDir,32768)){
        auto sz=windowSize(840,630,GetDpiForWindow(wnd));SetWindowPos(wnd,nullptr,0,0,sz.cx,sz.cy,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE);
        const bool responsive=GetEnvironmentVariableW(L"TN_TEST_REFLOW",nullptr,0)!=0;
        for(int shot=0;shot<(responsive?14:8);++shot){
            bool networkShot=shot==(responsive?10:4);
            bool homeShot=shot==0||shot==(responsive?11:5)||shot==(responsive?12:6);bool settingsShot=shot==(responsive?13:7);
            if(homeShot||settingsShot||networkShot){auto dim=windowSize(shot==(responsive?11:5)?360:920,shot==(responsive?11:5)?620:homeShot?820:690,GetDpiForWindow(wnd));SetWindowPos(wnd,nullptr,0,0,dim.cx,dim.cy,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE);}
            else if(shot>=4){
                auto width=shot>=8?820:(shot%2)?1100:320, height=shot>=8?650:(shot%2)?740:570;
                auto dim=windowSize(width,height,GetDpiForWindow(wnd));SetWindowPos(wnd,nullptr,0,0,dim.cx,dim.cy,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE);
            }
            s.switchPage(homeShot?ui::Page::Home:settingsShot?ui::Page::Settings:networkShot?ui::Page::Network:(shot==4||shot==5)?ui::Page::Settings:ui::Page::Shares);
            if(homeShot||settingsShot||networkShot){s.dark=shot==(responsive?12:6);s.c=palette(s.dark);}
            if(homeShot)s.mode=shot==(responsive?11:5)?SendMode::ChooseEachTime:SendMode::Checked;
            if(shot>=4)s.scrollTo(0);
            if(shot==8){
                desktopInputCue(wnd,WM_LBUTTONDOWN);
                auto copy=GetDlgItem(s.drive,TD_COPY_WEBDAV);require(copy);SetFocus(copy);
                MSG m{};while(PeekMessageW(&m,wnd,TN_DRIVE_REMEASURE,TN_DRIVE_REMEASURE,PM_REMOVE))DispatchMessageW(&m);
            }
            if(shot==4&&!networkShot&&!homeShot)SendMessageW(s.drive,TN_DRIVE_FIXTURE_POLICY,3,0);
            if(shot==1||(shot==4&&!networkShot&&!homeShot))SendMessageW(s.drive,TN_DRIVE_FIXTURE_ROWS,shot==1,0);
            if(shot==1)require(!IsWindowVisible(GetDlgItem(s.drive,TD_POLICY))&&!IsWindowVisible(GetDlgItem(s.drive,TD_CONSOLE)));
            if(shot==2||shot==3||shot==9){
                SendMessageW(s.drive,TN_DRIVE_FIXTURE_POLICY,0,0);
                MSG m{};while(PeekMessageW(&m,wnd,TN_DRIVE_REMEASURE,TN_DRIVE_REMEASURE,PM_REMOVE))DispatchMessageW(&m);
                require(s.guideOnly);wchar_t visibleUrl[128]{};
                GetDlgItemTextW(s.drive,TD_CONSOLE,visibleUrl,128);require(std::wstring_view(visibleUrl)==ui::share::policyUrl);
                for(HWND c=GetWindow(s.drive,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT))
                    require(bool(IsWindowVisible(c))==(GetDlgCtrlID(c)==TD_SETUP_NOTE||GetDlgCtrlID(c)==TD_CONSOLE||GetDlgCtrlID(c)==TD_POLICY));
            }
            if(shot==2||shot==3){
                auto field=GetDlgItem(s.drive,TD_POLICY);require(field);
                RECT bounds{};GetClientRect(wnd,&bounds);
                SendMessageW(wnd,WM_SIZE,SIZE_RESTORED,MAKELPARAM(bounds.right,bounds.bottom));s.scrollTo(s.total);
                wchar_t text[4096]{};GetWindowTextW(field,text,4096);
                const wstring policy=text;auto start=policy.find(L"  \"nodeAttrs\""),end=policy.find(L"  \"grants\"");
                require(start<end&&end<policy.size());SetFocus(field);
                SendMessageW(field,EM_SETSEL,shot==2?1:0,shot==2?(LPARAM)(end-2):0);SendMessageW(field,EM_LINESCROLL,0,-1000);
            }
            RedrawWindow(wnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
            RECT r{};GetClientRect(wnd,&r);HDC screen=GetDC(wnd),dc=CreateCompatibleDC(screen);
            auto bitmap=CreateCompatibleBitmap(screen,r.right,r.bottom);require(dc&&bitmap);
            auto prev=SelectObject(dc,bitmap);require(PrintWindow(wnd,dc,PW_CLIENTONLY));
            SelectObject(dc,prev);DeleteDC(dc);ReleaseDC(wnd,screen);
            Payload png;png.bitmap={bitmap,[](void* p){DeleteObject(p);}};encodeImage(png);
            wstring title=networkShot?L"network":settingsShot?L"settings":homeShot?(shot==0?L"home":s.dark?L"home-dark":L"home-compact"):shot==1?L"shares":std::to_wstring(shot);
            wstring file=wstring(previewDir)+wchar_t(92)+L"Windows-"+title+L".png";
            Handle f(CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));require(f);writeAll(f,png.png.data(),png.png.size());
        }
        s.dark=false;s.c=palette(false);SendMessageW(s.drive,TN_DRIVE_FIXTURE_POLICY,3,0);s.switchPage(ui::Page::Settings);
        // Render the actual same-page sharing controls at both breakpoints and
        // permissions, with a fresh native dialog for each language.
        bool originalLanguage=chinese;
        for(bool language:{false,true}){
            chinese=language;for(auto& family:s.fonts)for(auto& font:family)font.Reset();
            DestroyWindow(s.drive);s.drive=nullptr;s.driveState.reset();
            s.switchPage(ui::Page::Shares);
            for(int width:{920,360}){
                auto dim=windowSize(width,760,s.dpi);
                SetWindowPos(wnd,nullptr,0,0,dim.cx,dim.cy,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE);
                for(int variant:{0,1,2,3,4,5,6}){
                    s.dark=variant==3||variant==6;s.c=palette(s.dark);
                    SendMessageW(s.drive,TN_DRIVE_FIXTURE_POLICY,variant==2?1:3,s.dark?1:2);
                    SendMessageW(s.drive,TN_DRIVE_FIXTURE_EDIT,0,0);
                    SendMessageW(s.drive,TN_DRIVE_FIXTURE_ROWS,variant==0||variant>=3,0);
                    if(variant>=4)SendMessageW(s.drive,TN_DRIVE_FIXTURE_EDIT,variant==5?2:1,0);
                    MSG m{};while(PeekMessageW(&m,wnd,TN_DRIVE_REMEASURE,TN_DRIVE_REMEASURE,PM_REMOVE))DispatchMessageW(&m);
                    s.scrollTo(0);
                    if(variant>=4){
                        require(IsWindowVisible(GetDlgItem(s.drive,TD_NAME))&&IsWindowVisible(GetDlgItem(s.drive,TD_WEBDAV_URL))&&IsWindowVisible(GetDlgItem(s.drive,TD_LIST)));
                        require(GetParent(GetDlgItem(s.drive,TD_NAME))==s.drive&&!s.guideOnly);
                        SendDlgItemMessageW(s.drive,TD_NAME,EM_SETSEL,0,0);
                    }
                    RedrawWindow(wnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
                    RECT r{};GetClientRect(wnd,&r);HDC screen=GetDC(wnd),dc=CreateCompatibleDC(screen);
                    auto bitmap=CreateCompatibleBitmap(screen,r.right,r.bottom);require(dc&&bitmap);
                    auto prev=SelectObject(dc,bitmap);require(PrintWindow(wnd,dc,PW_CLIENTONLY));
                    SelectObject(dc,prev);DeleteDC(dc);ReleaseDC(wnd,screen);
                    Payload png;png.bitmap={bitmap,[](void* p){DeleteObject(p);}};encodeImage(png);
                    wstring file=wstring(previewDir)+L"\\Windows-shares-"+(variant==0?L"rows":variant==1?L"empty":variant==2?L"access":variant==3?L"dark":variant==4?L"add-inline":variant==5?L"rename-inline":L"add-inline-dark")+
                        (width==920?L"-wide":L"-compact")+(language?L"-zh.png":L"-en.png");
                    Handle f(CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
                    require(f);writeAll(f,png.png.data(),png.png.size());
                }
            }
            s.dark=false;s.c=palette(false);s.switchPage(ui::Page::Settings);
        }
        for(bool language:{false,true}){
            chinese=language;for(auto& family:s.fonts)for(auto& font:family)font.Reset();
            for(bool dark:{false,true})for(int width:{920,360}){
                s.dark=dark;s.c=palette(dark);
                auto dim=windowSize(width,760,s.dpi);
                SetWindowPos(wnd,nullptr,0,0,dim.cx,dim.cy,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE);
                for(auto page:{ui::Page::Network,ui::Page::Settings}){
                    s.switchPage(page);s.scrollTo(0);
                    RedrawWindow(wnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
                    RECT r{};GetClientRect(wnd,&r);HDC screen=GetDC(wnd),dc=CreateCompatibleDC(screen);
                    auto bitmap=CreateCompatibleBitmap(screen,r.right,r.bottom);require(dc&&bitmap);
                    auto prev=SelectObject(dc,bitmap);require(PrintWindow(wnd,dc,PW_CLIENTONLY));
                    SelectObject(dc,prev);DeleteDC(dc);ReleaseDC(wnd,screen);
                    Payload png;png.bitmap={bitmap,[](void* p){DeleteObject(p);}};encodeImage(png);
                    wstring file=wstring(previewDir)+L"\\Windows-"+(page==ui::Page::Network?L"network":L"settings")+
                        (width==920?L"-wide":L"-compact")+(dark?L"-dark":L"")+(language?L"-zh.png":L"-en.png");
                    Handle f(CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
                    require(f);writeAll(f,png.png.data(),png.png.size());
                }
            }
        }
        s.dark=false;s.c=palette(false);
        chinese=originalLanguage;for(auto& family:s.fonts)for(auto& font:family)font.Reset();
        DestroyWindow(s.drive);s.drive=nullptr;s.driveState.reset();
        s.switchPage(ui::Page::Shares);SendMessageW(s.drive,TN_DRIVE_FIXTURE_POLICY,3,0);
        s.switchPage(ui::Page::Settings);
    }
    { // Selected online/offline rows remain checked and reachable across resizes.
        s.switchPage(ui::Page::Home);
        RECT bounds{};GetClientRect(wnd,&bounds);auto dc=GetDC(wnd);s.draw(dc,bounds);
        s.action(firstId+1);int picked=s.focus;auto selection=s.selection;
        for(SIZE d:{SIZE{320,260},SIZE{980,380},SIZE{430,650},SIZE{560,360}}){
            auto sz=windowSize(d.cx,d.cy,s.dpi);SetWindowPos(wnd,nullptr,0,0,sz.cx,sz.cy,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
            GetClientRect(wnd,&bounds);s.draw(dc,bounds);require(s.selection==selection&&s.focus==picked);
            auto it=std::find_if(s.hits.begin(),s.hits.end(),[&](auto& a){return a.id==picked;});
            require(it!=s.hits.end() && it->r.top>=s.scroll && it->r.bottom<=s.scroll+s.viewport+1);
        }
        ReleaseDC(wnd,dc);
        s.switchPage(ui::Page::Shares);
        for(SIZE d:{SIZE{320,275},SIZE{320,620},SIZE{950,620},SIZE{950,270}}){
            auto sz=windowSize(d.cx,d.cy,s.dpi);
            SetWindowPos(wnd,nullptr,0,0,sz.cx,sz.cy,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
            MSG msg{};while(PeekMessageW(&msg,wnd,TN_DRIVE_REMEASURE,TN_DRIVE_REMEASURE,PM_REMOVE))DispatchMessageW(&msg);
            s.scrollTo(s.total);RECT page{},status{},host{};GetWindowRect(wnd,&host);GetWindowRect(s.drive,&page);
            GetWindowRect(GetDlgItem(s.drive,TD_MESSAGE),&status);
            require(status.left>=page.left && status.right<=page.right && status.bottom<=host.bottom);
        }
        // Add without replacing this page. The native editor participates in
        // the same scroll surface and is reachable even in a short window.
        SendMessageW(s.drive,TN_DRIVE_FIXTURE_ROWS,TRUE,0);
        SendMessageW(s.drive,TN_DRIVE_FIXTURE_EDIT,1,0);
        require(IsWindowVisible(GetDlgItem(s.drive,TD_NAME))&&IsWindowVisible(GetDlgItem(s.drive,TD_LIST))&&!s.guideOnly);
        require(GetParent(GetDlgItem(s.drive,TD_NAME))==s.drive);
        auto confirm=GetDlgItem(s.drive,TD_CONFIRM_EDIT);SetFocus(confirm);
        SendMessageW(wnd,TN_DRIVE_REMEASURE,TD_CONFIRM_EDIT,0);
        RECT button{},host{};GetWindowRect(confirm,&button);GetWindowRect(wnd,&host);
        require(button.bottom<=host.bottom);
        SendMessageW(s.drive,TN_DRIVE_FIXTURE_EDIT,0,0);
        require(!IsWindowVisible(GetDlgItem(s.drive,TD_NAME))&&IsWindowVisible(GetDlgItem(s.drive,TD_LIST)));
        s.switchPage(ui::Page::Settings);
    }
    { // The OS owns the actual non-client DPI. Offscreen tests cover other scale factors.
        UINT dpi=s.dpi=GetDpiForWindow(wnd);
        for(auto dim:{SIZE{320,180},SIZE{900,620},SIZE{280,240},SIZE{560,640},SIZE{440,280}}){
            auto outer=windowSize(dim.cx,dim.cy,dpi);
            SetWindowPos(wnd,nullptr,0,0,outer.cx,outer.cy,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOMOVE);
            RECT r;GetClientRect(wnd,&r);require(!IsRectEmpty(&r));
            HDC dc=CreateCompatibleDC(nullptr);
            BITMAPINFO bi{};bi.bmiHeader={sizeof(BITMAPINFOHEADER),r.right,-r.bottom,1,32,BI_RGB};
            void* bits=nullptr;auto bm=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&bits,nullptr,0);
            require(dc&&bm);auto previous=SelectObject(dc,bm);
            Finally free{[&]{SelectObject(dc,previous);DeleteObject(bm);DeleteDC(dc);}};
            auto check=[&](bool ok,const char* part){
                if(!ok)std::fprintf(stderr,"resize %ldx%ld @ %u failed: %s (view=%d, scroll=%d, compact=%d, client=%ldx%ld)\n",
                    dim.cx,dim.cy,dpi,part,s.viewport,s.scroll,int(s.compact),r.right,r.bottom);
                require(ok);
            };
            if(dim.cx<=320||dim.cx>=560)check(s.compact==(dim.cx<ui::compactBelow),"breakpoint");
            RECT global{},nav{};GetWindowRect(s.refreshButton,&global);MapWindowPoints(nullptr,wnd,(POINT*)&global,2);
            GetWindowRect(s.tabs[ui::pageCount-1],&nav);MapWindowPoints(nullptr,wnd,(POINT*)&nav,2);
            check(IsWindowVisible(s.refreshButton)&&global.left>=MulDiv(s.side,s.dpi,96)&&global.right<=r.right&&global.bottom<=MulDiv(s.bar,s.dpi,96)&&nav.right<=MulDiv(s.side,s.dpi,96)&&nav.bottom<=r.bottom,"sidebar and global refresh bounds");
            s.scrollTo(0);s.draw(dc,r);
            for(const auto& a:s.hits)check(a.r.left>=s.pad && a.r.right<=s.right && a.r.right>a.r.left,"action width");
            check(std::none_of(s.hits.begin(),s.hits.end(),[](auto& a){return a.id==receiveDirId||a.id==recordId||a.id>=firstId;}),"settings excludes transfer controls");
            s.switchPage(ui::Page::Home);s.draw(dc,r);
            for(const auto& a:s.hits)check(a.r.left>=s.pad && a.r.right<=s.right && a.r.right>a.r.left,"home action width");
            auto it=std::find_if(s.hits.begin(),s.hits.end(),[](auto& a){return a.id==recordId;});
            check(it!=s.hits.end(),"home shortcut action");
            auto last=firstId+s.model.totalCount()-1;
            s.key(VK_END);s.draw(dc,r);
            check(s.scroll+s.viewport>=s.total,"last offline row accessible");
            auto mode=std::find_if(s.hits.begin(),s.hits.end(),[](const Area& a){return a.id==modeCheckedId;});
            auto first=std::find_if(s.hits.begin(),s.hits.end(),[](const Area& a){return a.id==firstId;});
            check(mode!=s.hits.end()&&first!=s.hits.end()&&mode->r.bottom<=first->r.top&&first->r.top-mode->r.bottom<=45,"mode adjacent to device switches");
            auto bottom=s.hits.back().r;s.ensureVisible(bottom.top,bottom.bottom);
            check(s.hits.back().id==last&&bottom.bottom<=s.scroll+s.viewport&&bottom.top>=s.scroll,"last device checkbox clipped");
            s.action(last);auto selected=s.selection;s.draw(dc,r);
            check(containsPeerKey(selected,s.model.device(last-firstId)->key),"offline device checked");
            s.action(last);require(!containsPeerKey(s.selection,s.model.device(last-firstId)->key));
            s.key(VK_HOME);require(s.scroll==0);
            if(s.total>s.viewport&&!contrastMode()){
                RECT rail{};GetClientRect(s.rail,&rail);auto thumb=s.thumb(rail.bottom);
                require(IsWindowVisible(s.rail) && !(GetWindowLongPtrW(wnd,GWL_STYLE)&WS_VSCROLL));
                if(thumb.travel>1){
                    SendMessageW(s.rail,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(2,thumb.top+1));
                    SendMessageW(s.rail,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(2,rail.bottom+4));
                    SendMessageW(s.rail,WM_LBUTTONUP,0,MAKELPARAM(2,rail.bottom));
                    require(s.scroll+s.viewport==s.total && !s.railDrag);s.scrollTo(0);
                }
            }
            s.switchPage(ui::Page::Settings);
        }
    }
}
#endif
void preview(HDC h,RECT r,UINT dpi,bool dark) {
    Window w;
    w.dpi=dpi; w.dark=dark; w.c=palette(dark);
    w.compact=MulDiv(r.right-r.left,96,dpi)<ui::compactBelow;
    w.total=ui::homeHeight(w.compact,3); w.viewport=MulDiv(r.bottom-r.top,96,dpi);
    w.startOn=true;
    w.recvPath=L"C:\\Users\\Public\\Downloads\\TailNova";
    Network net;
    net.pc="100.64.0.1";
    net.online=true;
    net.peers={{"42:1","100.64.0.15",L"Pixel 9 Pro"},{"42:2","100.64.0.24",L"Ubuntu"}};
    net.offlinePeers={{"42:3","100.64.0.32",L"Windows"}};
    w.model=ui::Devices::from(std::move(net));
    w.selection={"42:1","42:3"};
    w.draw(h,r);
}
}
