// SPDX-License-Identifier: BSD-3-Clause
#include "modern-prompt.hpp"
#include "../common/workspace.hpp"
#include "taildrive_ids.h"
#include "network_ids.h"
#include "focus-cues.hpp"
#include "process.hpp"
#include "visual.hpp"
#include "flyout.hpp"
#include <dwmapi.h>
#include <shobjidl.h>
#include <cmath>

namespace tn {
HWND createDrivePage(HWND,std::shared_ptr<void>&,bool,HINSTANCE);
namespace {
using namespace visual;
constexpr DWORD windowStyle=WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN;
constexpr int pickerRows=5, itemHeight=44;
SIZE windowSize(int width,int height,UINT dpi) {
    RECT r{0,0,MulDiv(width,dpi,96),MulDiv(height,dpi,96)};
    AdjustWindowRectExForDpi(&r,windowStyle,FALSE,0,dpi);
    return {r.right-r.left,r.bottom-r.top};
}

enum {
    peerId=2,receiveDirId=4,autostartId=5,
    recordId=6,accountId=9,coreUpdateId=10,appUpdateId=11,driveId=12,backendId=13,networkId=20,firstId=100
};
constexpr UINT statusFeedMessage=WM_APP+96;
constexpr UINT_PTR legacyStatusTimer=45,statusDebounceTimer=47;
struct StatusFeed{
    Handle cancel{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    std::atomic<HWND> target=nullptr;
    std::atomic_bool pending=false,sharesDirty=false;
    std::atomic<StatusEvent> connection=StatusEvent::Disconnected;
    UINT_PTR token=0;
    void publish(StatusEvent event,bool shares){
        if(event!=StatusEvent::Changed)connection=event;
        if(shares)sharesDirty=true;
        if(!pending.exchange(true)){
            auto w=target.load();
            if(!w||!PostMessageW(w,statusFeedMessage,token,0))pending=false;
        }
    }
    void stop(){target=nullptr;if(cancel)SetEvent(cancel);}
};
struct Result { ui::Devices model; bool withPrefs=false; std::atomic_bool ready=false; };
struct EditResult { ui::Devices model; wstring error; std::atomic_bool ready=false; };
struct SwitchResult { DWORD code=5; std::atomic_bool ready=false; };
struct RouteInput { wstring value; bool bypass=false; };
INT_PTR CALLBACK routeDialog(HWND dialog,UINT msg,WPARAM wp,LPARAM lp){
    auto* input=reinterpret_cast<RouteInput*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if(msg==WM_INITDIALOG){
        input=reinterpret_cast<RouteInput*>(lp);SetWindowLongPtrW(dialog,DWLP_USER,lp);
        SetWindowTextW(dialog,input->bypass?tr(L"绕行规则",L"Bypass rules"):tr(L"发布子网路由",L"Advertise subnet routes"));
        SetDlgItemTextW(dialog,NET_ROUTES_HELP,input->bypass?ui::bypassHelp.get():ui::routeHelp.get());
        SetDlgItemTextW(dialog,IDOK,tr(L"保存",L"Save"));
        SetDlgItemTextW(dialog,IDCANCEL,tr(L"取消",L"Cancel"));
        SendDlgItemMessageW(dialog,NET_ROUTES_ENTRY,EM_SETLIMITTEXT,4096,0);
        SetDlgItemTextW(dialog,NET_ROUTES_ENTRY,input->value.c_str());
        return TRUE;
    }
    if(msg==WM_COMMAND&&LOWORD(wp)==IDOK&&input){
        HWND edit=GetDlgItem(dialog,NET_ROUTES_ENTRY);
        int size=GetWindowTextLengthW(edit);
        wstring value(size+1,0);GetWindowTextW(edit,value.data(),size+1);value.resize(size);
        if(input->bypass){
            try{value=wide(normalizeBypassRoutes(utf8(value)));}
            catch(const Error& e){MessageBoxW(dialog,e.why?e.why:ui::bypassHelp.get(),tr(L"绕行规则",L"Bypass rules"),MB_OK|MB_ICONWARNING);return TRUE;}
        }
        input->value=std::move(value);EndDialog(dialog,IDOK);return TRUE;
    }
    if(msg==WM_CLOSE||(msg==WM_COMMAND&&LOWORD(wp)==IDCANCEL)){EndDialog(dialog,IDCANCEL);return TRUE;}
    return FALSE;
}
struct Area { int id; Rect r; };
struct Window:Canvas {
    HWND hwnd=nullptr;
    UINT dpi=96;
    bool dark=isDark(),open=false;
    bool editing=false,invalid=false;
    DWORD code=defaultKey;
    wstring shortcutHint,logoutAccount;
    bool confirmLogout=false,confirmCore=false,wantOfficial=false;
    wstring coreNotice;
    std::shared_ptr<SwitchResult> coreSwitch;
    Color c=day;
    vector<Area> hits;
    ui::Devices model;
    std::shared_ptr<Result> query;
    std::shared_ptr<StatusFeed> statusFeed;
    bool statusDirty=false,statusScheduled=false,legacyStatus=false,driveDirty=false;
    std::shared_ptr<EditResult> netEdit;
    bool networkMenu=false;
    Rect exitBounds{};
    Handle accountProcess,updateProcess,appCheckProcess;
    int offset=0,hover=0,pressed=0,focus=0;
    ui::Page page=ui::Page::Settings;
    HWND tabs[ui::pageCount]{},refreshButton{},refreshTip{},clip{},drive{};std::shared_ptr<void> driveState;
    bool refreshWasBusy=false,refreshWasEnabled=true;
#ifdef TN_RESIZE_TEST
    int fixtureRefreshes=0;
#endif
    HINSTANCE fixtureResources{};bool fixture=false;
    HICON brandIcon=nullptr;int brandPixels=0;
    ~Window(){stopStatusFeed();if(brandIcon)DestroyIcon(brandIcon);}
    int bar=0,driveHeight=660,returnScroll=0,driveViewHeight=-1;bool formLayout=false,guideOnly=false;
#include "scroll-rail.inc"
    static constexpr int refreshId=90;
    bool canRefresh()const{return !coreSwitch&&!query&&!netEdit&&!accountProcess&&!updateProcess&&!networkMenu&&!editing;}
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
        closePicker();confirmCore=confirmLogout=false;
#ifdef TN_RESIZE_TEST
        if(fixture){++fixtureRefreshes;repaint();return;}
#endif
        try{
            reload(false,true);
            if(drive)PostMessageW(drive,TN_DRIVE_CHECK,0,0);
        }catch(...){query.reset();repaint();notify(tr(L"无法刷新，请重试。",L"Could not refresh. Try again."));}
    }
    void controls(){
        bar=54;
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
        }
        clip=CreateWindowExW(WS_EX_CONTROLPARENT,L"STATIC",L"",WS_CHILD|WS_CLIPCHILDREN,0,0,1,1,hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);
    }
    void place(){
        if(!clip)return;
        RECT r{};GetClientRect(hwnd,&r);int top=MulDiv(bar,dpi,96),h=std::max(1,(int)r.bottom-top);
        int railWidth=rail&&total>viewport?MulDiv(14,dpi,96):0;
        if(railWidth)SetWindowPos(rail,HWND_TOP,r.right-railWidth,top,railWidth,h,SWP_NOACTIVATE);
        int w=std::max(1,(int)r.right-railWidth);
        int margin=MulDiv(12,dpi,96),refreshWidth=MulDiv(MulDiv(w,96,dpi)>=ui::navCompactBelow?104:38,dpi,96);
        int refreshX=std::max(margin,w-margin-refreshWidth);
        MoveWindow(refreshButton,refreshX,MulDiv(8,dpi,96),refreshWidth,MulDiv(38,dpi,96),TRUE);
        int left=MulDiv(w,96,dpi)>650?MulDiv(164,dpi,96):margin;
        int space=std::max(3,refreshX-margin-left);
        int tab=std::min(MulDiv(104,dpi,96),space/ui::pageCount),x=std::clamp((w-ui::pageCount*tab)/2,left,std::max(left,refreshX-margin-ui::pageCount*tab));
        for(int i=0;i<ui::pageCount;++i)MoveWindow(tabs[i],x+i*tab,MulDiv(8,dpi,96),tab,MulDiv(38,dpi,96),TRUE);
        int head=(formLayout||guideOnly)?0:ui::headerHeight;
        int header=std::max(0,MulDiv(head-scroll,dpi,96));
        int col=std::min(w,MulDiv(ui::pageWidthLimit(page),dpi,96));
        auto movePane=[](HWND child,int x,int y,int width,int height){
            RECT old{};GetWindowRect(child,&old);MapWindowPoints(nullptr,GetParent(child),(POINT*)&old,2);
            RECT next{x,y,x+width,y+height};
            if(EqualRect(&old,&next))return;
            SetWindowPos(child,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOCOPYBITS);
        };
        movePane(clip,(w-col)/2,top+header,col,std::max(1,h-header));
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
        if(next==page||(coreSwitch&&next==ui::Page::Shares))return;
        if(next==ui::Page::Shares && !drive){
            drive=createDrivePage(clip,driveState,fixture,fixtureResources);if(!drive)return;
            ShowWindow(drive,SW_SHOWNOACTIVATE);
        }
        confirmCore=false;confirmLogout=false;closePicker();cancelEdit();focus=hover=pressed=0;scroll=0;page=next;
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
        auto d=dc->GetSize();float w=d.width,h=d.height;dc->Clear(D2D1::ColorF(c.bg));
        bool refresh=a->CtlID==refreshId,selected=!refresh&&int(page)==int(a->CtlID)-80;
        bool down=a->itemState&ODS_SELECTED,disabled=a->itemState&ODS_DISABLED;
        unsigned bg=selected?c.button:down?c.tint:c.panel,fg=selected?c.onButton:disabled?c.muted:refresh?c.ink:c.muted;
        box({2,2,w-2,h-2},9,bg,contrastMode()?c.line:0);
        if(desktopFocusCue(a->hwndItem,a->itemState))
            dc->DrawRoundedRectangle(D2D1::RoundedRect({2,2,w-2,h-2},9,9),paint(c.ink),1.2f);
        if(refresh){
            bool wide=w>=84;
            text(L"\uE72C",{wide?7.f:0.f,0,wide?29.f:w,h},fg,Symbol,true);
            if(wide)text(query?ui::refreshing.get():ui::refreshShort.get(),{29,0,w-5,h},fg,Small,true);
        }else text(ui::sections[a->CtlID-80].get(),{4,0,w-4,h},fg,selected?Medium:Body,true);
        if(FAILED(dc->EndDraw()))dc.Reset();
        return true;
    }
    int bodyHeight() const {return ui::sectionHeight(page,compact);}
    int rowCount() const { return model.rows(false); }
    Rect deviceBounds{},keyBounds{},backendBounds{};
    float origin=0,right=0,pad=ui::inset,labelX=ui::inset+18;
    bool compact=false;
    int total=ui::sectionHeight(ui::Page::Settings,false),cardTop=ui::headerHeight;
    int visiblePickerRows() const {
        return std::min(rowCount(),std::clamp((viewport-20)/itemHeight,1,pickerRows));
    }
    int scroll=0,viewport=ui::sectionHeight(ui::Page::Settings,false),wheel=0;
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
    void closePicker() {
        if (!open) return;
        focus=peerId;
        open=false;
        total=bodyHeight();scrollTo(std::min(scroll,std::max(0,total-viewport)));
        syncRail();place();
        repaint();
    }
    void showPicker(int index) {
        total=std::max(total,int(deviceBounds.bottom)+16+visiblePickerRows()*itemHeight);
        syncRail();place();
        focus=firstId+index;
        reveal(index);
        ensureVisible(deviceBounds.bottom+4,deviceBounds.bottom+12+visiblePickerRows()*itemHeight);
    }
    bool startOn=false;
    wstring recvPath;
    void readSettings() {
        startOn=autostartEnabled();
        recvPath=wide(receiveDir());
        code=hotkey();
    }
    bool visibleStatus()const{return !fixture&&hwnd&&IsWindowVisible(hwnd)&&!IsIconic(hwnd);}
    bool canStatusRefresh()const{return visibleStatus()&&!coreSwitch&&!query&&!netEdit&&!editing&&!open&&!accountProcess&&!updateProcess&&!networkMenu;}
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
        if(hwnd&&IsWindow(hwnd)){KillTimer(hwnd,legacyStatusTimer);KillTimer(hwnd,statusDebounceTimer);}
        statusDirty=statusScheduled=legacyStatus=driveDirty=false;
    }
    void startStatusFeed(){
        if(!visibleStatus()||statusFeed)return;
        static std::atomic<UINT_PTR> next=0;
        auto feed=std::make_shared<StatusFeed>();require(bool(feed->cancel));
        feed->token=++next;feed->target=hwnd;statusFeed=feed;
        try{worker([feed]{watchStatusEvents(feed->cancel,[feed](StatusEvent event,bool shares){feed->publish(event,shares);});});}
        catch(...){feed->stop();statusFeed.reset();SetTimer(hwnd,legacyStatusTimer,60000,nullptr);}
    }
    void statusNotified(UINT_PTR token){
        if(!statusFeed||statusFeed->token!=token)return;
        statusFeed->pending=false;
        if(!visibleStatus())return;
        // The legacy watch has no peer deltas. Poll only the visible settings
        // as a bounded fallback for older official cores.
        bool legacy=statusFeed->connection==StatusEvent::Legacy;
        if(legacy!=legacyStatus){legacyStatus=legacy;
            if(legacy)SetTimer(hwnd,legacyStatusTimer,60000,nullptr);else KillTimer(hwnd,legacyStatusTimer);}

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
        if(coreSwitch || query || netEdit || (quiet && (editing || open || accountProcess || networkMenu)))return;
        if(!quiet){open=false;readSettings();model={};if(all)model.subtitle=ui::refreshing.get();}
        query=std::make_shared<Result>();
        query->withPrefs=all||page==ui::Page::Network;
        worker([q=query,w=hwnd] {
            q->model=ui::Devices::load(q->withPrefs);
            q->ready=true;
            PostMessageW(w,WM_APP+5,0,0);
        });
        repaint();
    }
    void loaded() {
        if (!query || !query->ready) return;
        if(coreSwitch){query.reset();return;}
        if(open||networkMenu){query.reset();return;} // keep open choices tied to their snapshot
        bool withPrefs=query->withPrefs;
        model=std::move(query->model);
        if(model.official||!model.signedIn||model.accountEmail!=logoutAccount)confirmLogout=false;
        model.select(defaultPeer());
        query.reset();
        offset=0;
        if(page==ui::Page::Network&&!withPrefs&&!fixture)reload(true);
        repaint();
    }
    void switching(bool target){
        query.reset();closePicker();confirmLogout=false;stopStatusFeed();model=ui::Devices::switching(target);
        if(drive){DestroyWindow(drive);drive=nullptr;driveState.reset();}
        EnableWindow(tabs[(int)ui::Page::Shares],FALSE);
        repaint();
    }
    void switchLoaded(){
        if(!coreSwitch||!coreSwitch->ready)return;
        DWORD code=coreSwitch->code;coreSwitch.reset();
        EnableWindow(tabs[(int)ui::Page::Shares],TRUE);
        coreNotice=code?ui::backendResult(code):L"";
        if(!fixture){reload();startStatusFeed();}
        repaint();
    }
    void beginSwitch(){
        auto exe=known(FOLDERID_ProgramFiles)+L"\\TailNova\\bin\\tailnova.exe";
        auto result=std::make_shared<SwitchResult>();
        coreSwitch=result;
        try{worker([q=result,w=hwnd,exe,target=wantOfficial]{
            try{
                auto p=launch(exe,target?L"--switch-core official":L"--switch-core private",true);
                p.input.close();
                if(WaitForSingleObject(p.process,INFINITE)==WAIT_OBJECT_0)GetExitCodeProcess(p.process,&q->code);
            }catch(...){}
            q->ready=true;PostMessageW(w,WM_APP+7,0,0);
        });}catch(...){coreSwitch.reset();throw;}
        switching(wantOfficial);
    }
    bool networkAvailable() const {
        return model.networkEditable()&&!query&&!netEdit&&!coreSwitch&&!accountProcess&&!updateProcess;
    }
    void startNetworkEdit(ui::Control control,const string& value,const string& scope,bool official){
        if(!networkAvailable()||model.identity!=scope||model.official!=official||
                (control==ui::Control::BypassRoutes&&!model.bypassEditable()))return;
        if(fixture)return;
        netEdit=std::make_shared<EditResult>();
        auto change=ui::setting(control);
        try{worker([q=netEdit,w=hwnd,change,value,scope,official]{
            try{q->model=ui::Devices::from(editNetwork(official,scope,change,value));}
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
            model=std::move(result->model);model.select(defaultPeer());
        }else{
            notify(result->error.c_str());reload();
        }
        repaint();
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
        auto scope=model.identity;bool official=model.official;
        auto prefs=*model.prefs;
        if(ui::networkToggle(control)){
            startNetworkEdit(control,prefs.enabled(ui::setting(control))?"false":"true",scope,official);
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
                    startNetworkEdit(control,id,scope,official);
            }
        }else if(control==ui::Control::AdvertiseRoutes||control==ui::Control::BypassRoutes){
            const bool bypass=control==ui::Control::BypassRoutes;
            auto previous=bypass?*prefs.bypassRoutes:prefs.routes;
            RouteInput input{wide(previous),bypass};
            if(DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(NET_ROUTES_DIALOG),hwnd,routeDialog,
                    reinterpret_cast<LPARAM>(&input))==IDOK){
                auto value=bypass?normalizeBypassRoutes(utf8(input.value)):normalizeSubnetRoutes(utf8(input.value));
                if(value!=previous)startNetworkEdit(control,value,scope,official);
            }
        }
    }
    int hit(int x,int y) {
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
    void header(ui::Page which) {
        text(ui::sections[(int)which].get(),{pad,10,right,43},c.ink,Title);
        box({pad,48,right,82},10,c.panel,contrastMode()?c.line:0);
        auto dot=model.state==ui::State::Connected?c.good:model.state==ui::State::Failed?c.bad:c.muted;
        box({pad+12,61,pad+20,69},4,dot);
        auto count=compact?wstring{}:ui::deviceCountLabel(model);
        text(model.subtitle,{pad+28,48,count.empty()?right-12:right-150,82},c.ink,Small);
        if(!count.empty())text(count,{right-150,48,right-12,82},c.muted,Small,false,true);
    }
    void group(const ui::Label& title,int y){
        text(title.get(),{pad+2,float(y),right,float(y+ui::groupTitleHeight-4)},c.muted,Medium);
    }
    void card(int y,int height){cardTop=y;box({pad,float(y),right,float(y+height)},14,c.panel,contrastMode()?c.line:0);}
    void rowIcon(ui::Control control,float y,int height){
        constexpr const wchar_t* glyphs[]={L"\uE77B",L"\uE950",L"\uE772",L"\uE8B7",L"\uE72D",L"\uE7E8",L"\uE895",L"\uE713",L"\uE765"};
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
            caption=model.official?tr(L"打开 Tailscale",L"Open Tailscale"):model.signedIn?tr(L"退出登录",L"Sign out"):tr(L"登录账号",L"Sign in");
            if(confirmLogout){sub=tr(L"此设备将断开连接；按 Esc 可取消。",L"This device will disconnect. Esc cancels.");caption=tr(L"确认退出",L"Confirm sign out");}
            enabled=(model.serviceReady||model.official)&&!accountProcess&&!netEdit;primary=!model.signedIn;break;
        case ui::Control::Backend:
            id=backendId;backendBounds=action;enabled=!coreSwitch&&!accountProcess&&!updateProcess&&!netEdit&&!model.busy();
            caption=confirmCore?ui::confirmSwitch():ui::needsCoreChoice(model)?ui::chooseBackend():ui::backendAction(model.official);
            sub=coreSwitch?model.subtitle:confirmCore?wstring(ui::switchTarget(wantOfficial))+L" · "+ui::switchWarning():
                coreNotice.empty()?ui::backendName(model.official,model.backendKnown):coreNotice;
            break;
        case ui::Control::AppUpdate:case ui::Control::CoreUpdate:{
            bool app=spec.control==ui::Control::AppUpdate;
            id=app?appUpdateId:coreUpdateId;sub=app?ui::appVersion():model.official?L"Tailscale · "+wstring(model.coreVersionLabel()):wstring(model.coreVersionLabel());
            enabled=app?!appCheckProcess:(!updateProcess&&!netEdit&&model.serviceReady&&!model.official);
            caption=tr(L"检查更新",L"Check updates");break;}
        case ui::Control::Device:
            id=peerId;deviceBounds={pad,y,right,y+spec.height};
            sub=model.busy()?tr(L"正在读取设备…",L"Loading devices…"):model.label(model.selected,false);
            caption=ui::select.get();enabled=!model.busy()&&model.serviceReady;break;
        case ui::Control::Drive:
            id=driveId;sub=tr(L"本机共享和网络驱动器",L"Local shares and network drives");caption=tr(L"管理",L"Manage");break;
        case ui::Control::Folder:
            id=receiveDirId;sub=model.official?tr(L"由官方 Tailscale 接收（下载文件夹）",L"Received by Tailscale in Downloads"):recvPath;
            caption=ui::change.get();enabled=!model.official;break;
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
    void picker() {
        hits.clear();
        hits.push_back({peerId,deviceBounds});
        int count=visiblePickerRows();
        float top=deviceBounds.bottom+10;
        box({pad,top-6,right,top+count*itemHeight},12,c.panel,c.line);
        for (int i=0;i<count;++i) {
            int j=offset+i;
            float y=top+i*itemHeight;
            Rect r{pad+6,y,right-6,y+itemHeight};
            hits.push_back({firstId+j,r});
            const bool selected=j==model.selected;
            if (selected || hover==firstId+j || focus==firstId+j)
                box(r,8,c.tint,focus==firstId+j?c.line:0);
            if (j>0 && j<=model.count()) {
                const auto& device=model.devices[j-1];
                text(device.name,{labelX,y+2,right-42,y+25},c.ink,Medium);
                text(device.address,{labelX,y+22,right-42,y+42},c.muted,Label);
            } else {
                text(model.label(j,false),{labelX,y,right-42,y+itemHeight},c.ink,Body);
            }
            if(selected){
                line(right-33,y+22,right-29,y+26,c.accent,1.7f);
                line(right-29,y+26,right-22,y+18,c.accent,1.7f);
            }
        }
    }
    void draw(HDC h,RECT r) {
        c=palette(dark);
        hits.clear();
        begin(h,r,float(dpi));
        dc->Clear(D2D1::ColorF(c.bg));
        float width=(r.right-r.left)*96.f/dpi;
        if(rail && total>viewport)width=std::max(1.f,width-14.f);
        float pageWidth=std::min(width,float(ui::pageWidthLimit(page)));
        origin=std::floor((width-pageWidth)/2);
        pad=compact?ui::compactInset:ui::inset;
        right=pageWidth-pad;labelX=pad+(compact?14:54);
        dc->SetTransform(D2D1::Matrix3x2F::Translation(origin,float(bar-scroll)));
        if(page==ui::Page::Shares){if(!formLayout&&!guideOnly)header(page);}else ui::section(*this,page,compact);
        if (open && !model.busy()) picker();
        bool showBrand=bar&&width>650;
        if(bar){
            dc->SetTransform(D2D1::Matrix3x2F::Identity());
            dc->FillRectangle({0,0,width,float(bar)},paint(c.bg));
            if(showBrand)text(L"TailNova",{54,0,155,float(bar)},c.ink,Heading);
            line(0,float(bar)-.5f,width,float(bar)-.5f,c.line);
        }
        if(FAILED(dc->EndDraw())){dc.Reset();return;}
        if(showBrand){
            int pixels=MulDiv(28,dpi,96);
            if(brandPixels!=pixels){
                if(brandIcon)DestroyIcon(brandIcon);
                brandPixels=pixels;
                brandIcon=static_cast<HICON>(LoadImageW(fixtureResources?fixtureResources:GetModuleHandleW(nullptr),
                    MAKEINTRESOURCEW(101),IMAGE_ICON,pixels,pixels,LR_DEFAULTCOLOR));
            }
            if(brandIcon)DrawIconEx(h,r.left+MulDiv(18,dpi,96),r.top+(MulDiv(bar,dpi,96)-pixels)/2,
                brandIcon,pixels,pixels,0,nullptr,DI_NORMAL);
        }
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
    void reveal(int i) {
        int count=visiblePickerRows();
        if (i<offset) offset=i;
        if (i>=offset+count) offset=i-count+1;
        offset=std::clamp(offset,0,std::max(0,rowCount()-count));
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
        if(id!=backendId)confirmCore=false;
        if (editing && id!=recordId) cancelEdit();
        if (open && id<firstId && id!=peerId) { closePicker(); return; }
        try {
            if (id>=firstId) {
                if (!open) return;
                auto key=model.choice(id-firstId,false);
                if (!key) return;
                open=false;
                focus=peerId;
                setPeer(*key);model.select(*key);
                repaint();
                return;
            }
            focus=id;
            if(id>=networkId&&id<networkId+ui::networkCount){networkAction(static_cast<ui::Control>(ui::networkFirst+id-networkId));repaint();return;}
            switch (id) {
            case driveId: switchPage(ui::Page::Shares);break;
            case peerId:
                if (!model.busy() && model.serviceReady) {
                    open=!open;
                    if (open) showPicker(model.selected);
                }
                break;
            case appUpdateId: {
                if(appCheckProcess)break;
                auto exe=known(FOLDERID_ProgramFiles)+L"\\TailNova\\bin\\tailnova.exe";
                auto args=wstring(L"--tailnova-gui-app-check ")+ui::appVersion()+(chinese?L" --ui-zh":L" --ui-en");
                auto p=launch(exe,args,true);appCheckProcess=std::move(p.process);
                SetTimer(hwnd,44,300,nullptr);repaint();break;
            }
            case backendId: {
                if(coreSwitch||accountProcess||updateProcess||netEdit||model.busy())break;
                if(!confirmCore){
                    if(ui::needsCoreChoice(model)){
                        POINT pt{MulDiv(int(origin+backendBounds.left),dpi,96),MulDiv(int(backendBounds.bottom)+bar-scroll,dpi,96)};
                        ClientToScreen(hwnd,&pt);
                        auto chosen=flyout::show(hwnd,pt,{{1,flyout::Kind::Desktop,ui::switchTarget(true),L""},
                            {2,flyout::Kind::Desktop,ui::switchTarget(false),L""}});
                        if(chosen!=1&&chosen!=2)break;
                        wantOfficial=chosen==1;
                    }else wantOfficial=!model.official;
                    confirmCore=true;coreNotice.clear();break;
                }
                confirmCore=false;if(fixture)break;
                beginSwitch();break;
            }
            case coreUpdateId: {
                if(coreSwitch || updateProcess || netEdit || !model.serviceReady || activeBackend()!=Backend::Private)break;
                auto exe=known(FOLDERID_ProgramFiles)+L"\\TailNova\\bin\\tailnova.exe";
                auto p=launch(exe,chinese?L"update --ui-zh":L"update --ui-en",true);
                updateProcess=std::move(p.process);SetTimer(hwnd,43,300,nullptr);repaint();break;
            }
            case accountId: {
                if(coreSwitch||netEdit)break;
                if (accountProcess || (!model.serviceReady && !model.official)) break;
                if (model.official) {
                    if (activeBackend()!=Backend::Official) break;
                    const auto exe=known(FOLDERID_ProgramFilesX64)+L"\\Tailscale\\tailscale-ipn.exe";
                    require(reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd,L"open",exe.c_str(),nullptr,nullptr,SW_SHOWNORMAL))>32);
                    break;
                }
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
                if (model.official || activeBackend()!=Backend::Private) break;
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
        if(GetKeyState(VK_CONTROL)<0 && k>=49 && k<49+ui::pageCount){switchPage((ui::Page)(k-49));return true;}
        if (k==VK_ESCAPE) {
            if(confirmCore){confirmCore=false;repaint();return true;}
            if(confirmLogout){confirmLogout=false;repaint();return true;}
            if (open) { closePicker(); return true; }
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
        if(!open && (k==VK_PRIOR||k==VK_NEXT||k==VK_HOME||k==VK_END)){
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
        if ((k==VK_UP || k==VK_DOWN) && open && !query && rowCount()>0) {
            int current=focus>=firstId?focus-firstId:model.selected;
            int next=std::clamp(current+(k==VK_DOWN?1:-1),0,rowCount()-1);
            focus=firstId+next;
            reveal(next);
            repaint();
            return true;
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
            if(!coreSwitch)startStatusFeed();
            if(drive&&page==ui::Page::Shares&&visibleStatus())SendMessageW(drive,TN_DRIVE_VISIBILITY,TRUE,0);
            hits.clear();
            hover=pressed=0;
            RECT client{};GetClientRect(hwnd,&client);
            viewport=std::max(1,MulDiv(client.bottom,96,dpi)-bar);
            // The inset rail does not affect the width breakpoint.
            int width=client.right;
            compact=MulDiv(width,96,dpi)<ui::compactBelow;
            int measured=drive?(int)(INT_PTR)GetPropW(drive,L"TailNova.DriveHeight"):0;
            driveHeight=measured>0?measured:(MulDiv(width,96,dpi)<450?800:660);
            int formMin=page==ui::Page::Shares && drive?(int)(INT_PTR)GetPropW(drive,L"TailNova.FormMin"):0;
            if(formMin && !formLayout){returnScroll=scroll;scroll=0;}
            if(!formMin && formLayout){scroll=page==ui::Page::Shares?returnScroll:0;}
            formLayout=formMin>0;bool newGuide=page==ui::Page::Shares && drive && GetPropW(drive,L"TailNova.SetupOnly");
            if(guideOnly!=newGuide)scroll=0;
            guideOnly=newGuide;
            if(formLayout)driveHeight=std::max(formMin,viewport);
            total=page==ui::Page::Shares?((formLayout||guideOnly)?0:ui::headerHeight)+driveHeight:bodyHeight();
            if(open){
                int y=ui::rowTop(page,ui::Control::Device,compact);
                deviceBounds.top=float(y);deviceBounds.bottom=float(y+ui::rowHeight(ui::rowFor(ui::Control::Device),compact));
                int top=int(deviceBounds.bottom)+4,end=top+8+visiblePickerRows()*itemHeight;
                total=std::max(total,end+4);
                int item=focus>=firstId?focus-firstId:model.selected;
                reveal(std::clamp(item,0,std::max(0,rowCount()-1)));
                if(top<scroll)scroll=top;
                if(end>scroll+viewport)scroll=end-viewport;
            }
            scroll=std::clamp(scroll,0,std::max(0,total-viewport));
            syncRail();
            place();repaint();
            return 0;
        }
        case WM_VSCROLL: {
            closePicker();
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
            if(wp==legacyStatusTimer){invalidateStatus(true);return 0;}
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
                appCheckProcess.close();KillTimer(hwnd,44);repaint();
            }
            if (wp==43 && updateProcess && WaitForSingleObject(updateProcess,0)==WAIT_OBJECT_0) {
                updateProcess.close();KillTimer(hwnd,43);reload();repaint();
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
            else if(!coreSwitch){startStatusFeed();if(drive&&page==ui::Page::Shares)SendMessageW(drive,TN_DRIVE_VISIBILITY,TRUE,0);}
            break;
        case WM_ACTIVATE:
            if(LOWORD(wp)!=WA_INACTIVE&&!fixture&&!coreSwitch){
                startStatusFeed();invalidateStatus();
                if(page==ui::Page::Shares&&drive)PostMessageW(drive,TN_DRIVE_CHECK,0,0);
            }
            break;
        case statusFeedMessage:statusNotified(wp);return 0;
        case backendChangedMessage:
            stopStatusFeed();
            if(!coreSwitch){query.reset();closePicker();confirmLogout=false;model={};startStatusFeed();invalidateStatus(true);repaint();}
            return 0;
        case TN_DRIVE_REMEASURE:
            if(page==ui::Page::Shares){RECT r{};GetClientRect(hwnd,&r);SendMessageW(hwnd,WM_SIZE,0,MAKELPARAM(r.right,r.bottom));}
            return 0;
        case WM_APP+5: loaded(); return 0;
        case WM_APP+6: networkLoaded(); return 0;
        case WM_APP+7: switchLoaded(); return 0;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT t{sizeof t,TME_LEAVE,hwnd,0}; TrackMouseEvent(&t);
            int id=hit(x,y);
            if (hover!=id) { hover=id; repaint(); }
            SetCursor(LoadCursorW(nullptr,id?IDC_HAND:IDC_ARROW));
            return 0;
        }
        case WM_MOUSELEAVE: hover=0; repaint(); return 0;
        case WM_LBUTTONDOWN:
            pressed=hit(x,y); SetCapture(hwnd); repaint(); return 0;
        case WM_LBUTTONUP: {
            int id=std::exchange(pressed,0); ReleaseCapture();
            if (id==hit(x,y)) action(id);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            wheel+=GET_WHEEL_DELTA_WPARAM(wp);
            int steps=wheel/WHEEL_DELTA;
            wheel%=WHEEL_DELTA;
            if (open && !query) {
                offset=std::clamp(offset-steps,0,std::max(0,rowCount()-visiblePickerRows()));
                repaint();
            } else scrollTo(scroll-steps*48);
            return 0;
        }
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
            if (key(int(wp))) return 0;
            break;
        case WM_APP+2: recorded(DWORD(wp)); return 0;
        case WM_KILLFOCUS: closePicker(); return 0;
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
    auto size=windowSize(840,635,state.dpi);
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
        if(msg.message==WM_KEYDOWN && GetKeyState(VK_CONTROL)<0 && msg.wParam>=49 && msg.wParam<49+ui::pageCount){
            state.switchPage((ui::Page)(msg.wParam-49));continue;}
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
    ui::activate(ui::Quit,[]{},[]{},[]{},quitDesktop);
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
    require(s.page==ui::Page::Settings && !GetDlgItem(wnd,80+ui::pageCount));
    SendMessageW(wnd,WM_COMMAND,80+ui::pageCount,0);require(s.page==ui::Page::Settings);
    require(s.refreshButton&&IsWindowVisible(s.refreshButton)&&IsWindowEnabled(s.refreshButton));
    auto refresh=[&]{
        int before=s.fixtureRefreshes;SendMessageW(s.refreshButton,BM_CLICK,0,0);
        require(s.fixtureRefreshes==before+1&&s.key(VK_F5)&&s.fixtureRefreshes==before+2);
    };
    refresh();
    SendMessageW(s.tabs[(int)ui::Page::Network],BM_CLICK,0,0);require(s.page==ui::Page::Network);refresh();
    SendMessageW(s.tabs[(int)ui::Page::Shares],BM_CLICK,0,0);refresh();
    auto embedded=s.drive;require(embedded && GetAncestor(embedded,GA_ROOT)==wnd && IsWindowVisible(embedded));
    SendMessageW(s.tabs[0],BM_CLICK,0,0);require(!IsWindowVisible(embedded)&&s.page==ui::Page::Settings);
    s.model.state=ui::State::Offline;s.model.backendKnown=s.model.serviceReady=true;s.model.official=false;s.action(backendId);require(s.confirmCore && s.wantOfficial && !s.coreSwitch);
    require(s.key(VK_ESCAPE) && !s.confirmCore);s.model.official=true;s.action(backendId);require(s.confirmCore && !s.wantOfficial);
    s.key(VK_ESCAPE);s.model.official=false;
    SendMessageW(s.tabs[(int)ui::Page::Shares],BM_CLICK,0,0);require(s.drive==embedded&&IsWindowVisible(embedded));
    SendMessageW(s.tabs[0],BM_CLICK,0,0);require(s.page==ui::Page::Settings&&!IsWindowVisible(embedded));
    Network net;net.online=true;net.hasAccount=true;net.accountEmail="demo@example.test";net.coreVersion="1.106.6";net.backend="Running";net.peers={{"one","100.64.0.2",L"Demo"}};
    net.pc="100.64.0.1";net.ipv6="fd7a:115c:a1e0::1";net.identity="42:pc";net.prefs=NetworkPrefs{};net.prefs->bypassRoutes="192.0.2.1/32";
    for(int i=3;i<=14;++i)net.peers.push_back({std::to_string(i),"100.64.0."+std::to_string(i),L"Fixture"});
    s.model=ui::Devices::from(std::move(net));s.model.select("");
    s.switchPage(ui::Page::Network);
    {RECT r{};GetClientRect(wnd,&r);auto dc=GetDC(wnd);s.draw(dc,r);ReleaseDC(wnd,dc);
        for(int i=0;i<ui::networkCount;++i)require(std::any_of(s.hits.begin(),s.hits.end(),[&](const Area& a){return a.id==networkId+i;}));}
    { // The configured private feature becomes non-interactive on official core.
        s.model.official=true;
        RECT r{};GetClientRect(wnd,&r);auto dc=GetDC(wnd);s.draw(dc,r);ReleaseDC(wnd,dc);
        auto id=networkId+int(ui::Control::BypassRoutes)-ui::networkFirst;
        require(!s.model.bypassEditable()&&std::none_of(s.hits.begin(),s.hits.end(),[&](const Area& a){return a.id==id;}));
        s.model.official=false;
    }
    s.switchPage(ui::Page::Settings);
    { // An in-flight handoff must not display or use the previous account.
        auto old=s.model;
        s.query=std::make_shared<Result>();s.query->model=old;s.query->ready=true;
        s.coreSwitch=std::make_shared<SwitchResult>();
        s.switching(true);
        require(s.model.busy()&&!s.model.signedIn&&s.model.devices.empty()&&s.model.ipv4.empty()&&!s.model.prefs&&!s.query);
        s.reload();s.loaded();s.switchPage(ui::Page::Shares);
        require(!s.query&&s.page==ui::Page::Settings&&!s.networkAvailable()&&!IsWindowEnabled(s.tabs[(int)ui::Page::Shares])&&!IsWindowEnabled(s.refreshButton));
        int before=s.fixtureRefreshes;s.refreshGlobal();require(s.fixtureRefreshes==before);
        s.coreSwitch->code=8;s.coreSwitch->ready=true;s.switchLoaded();
        require(!s.coreSwitch&&IsWindowEnabled(s.tabs[(int)ui::Page::Shares])&&s.coreNotice==ui::backendResult(8));
        s.coreNotice.clear();s.model=std::move(old);
    }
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
        int x0=MulDiv(18,s.dpi,96),y0=(MulDiv(s.bar,s.dpi,96)-s.brandPixels)/2,colors=0;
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
        for(int shot=0;shot<(responsive?11:5);++shot){
            bool networkShot=shot==(responsive?10:4);
            if(networkShot){auto dim=windowSize(840,630,GetDpiForWindow(wnd));SetWindowPos(wnd,nullptr,0,0,dim.cx,dim.cy,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE);}
            else if(shot>=4){
                auto width=shot>=8?820:(shot%2)?1100:320, height=shot>=8?650:(shot%2)?740:570;
                auto dim=windowSize(width,height,GetDpiForWindow(wnd));SetWindowPos(wnd,nullptr,0,0,dim.cx,dim.cy,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE);
            }
            s.switchPage(networkShot?ui::Page::Network:(shot==0||shot==4||shot==5)?ui::Page::Settings:ui::Page::Shares);
            if(shot>=4)s.scrollTo(0);
            if(shot==8){
                desktopInputCue(wnd,WM_LBUTTONDOWN);
                SendMessageW(s.drive,WM_COMMAND,TD_REMOTE_TAB,0);
                auto copy=GetDlgItem(s.drive,TD_COPY_WEBDAV);require(copy);SetFocus(copy);
                MSG m{};while(PeekMessageW(&m,wnd,TN_DRIVE_REMEASURE,TN_DRIVE_REMEASURE,PM_REMOVE))DispatchMessageW(&m);
            }
            if(shot==4&&!networkShot)SendMessageW(s.drive,TN_DRIVE_FIXTURE_POLICY,3,0);
            if(shot==1||(shot==4&&!networkShot))SendMessageW(s.drive,TN_DRIVE_FIXTURE_ROWS,shot==1,0);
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
            wstring file=wstring(previewDir)+wchar_t(92)+(networkShot?L"Windows-network.png":L"Windows-"+std::to_wstring(shot)+L".png");
            Handle f(CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));require(f);writeAll(f,png.png.data(),png.png.size());
        }
        SendMessageW(s.drive,TN_DRIVE_FIXTURE_POLICY,3,0);s.switchPage(ui::Page::Settings);
    }
    { // A live picker must survive narrow/wide, short/tall and zoomed frame sizes.
        RECT bounds{};GetClientRect(wnd,&bounds);auto dc=GetDC(wnd);s.draw(dc,bounds);
        s.action(peerId);require(s.open);s.key(VK_DOWN);int picked=s.focus;
        for(SIZE d:{SIZE{320,260},SIZE{980,380},SIZE{430,650},SIZE{560,360}}){
            auto sz=windowSize(d.cx,d.cy,s.dpi);SetWindowPos(wnd,nullptr,0,0,sz.cx,sz.cy,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
            GetClientRect(wnd,&bounds);s.draw(dc,bounds);require(s.open&&s.focus==picked);
            auto it=std::find_if(s.hits.begin(),s.hits.end(),[&](auto& a){return a.id==picked;});
            require(it!=s.hits.end() && it->r.top>=s.scroll && it->r.bottom<=s.scroll+s.viewport+1);
        }
        s.closePicker();ReleaseDC(wnd,dc);
        s.switchPage(ui::Page::Shares);
        for(SIZE d:{SIZE{320,275},SIZE{320,620},SIZE{950,620},SIZE{950,270}}){
            auto sz=windowSize(d.cx,d.cy,s.dpi);
            SetWindowPos(wnd,nullptr,0,0,sz.cx,sz.cy,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
            MSG msg{};while(PeekMessageW(&msg,wnd,TN_DRIVE_REMEASURE,TN_DRIVE_REMEASURE,PM_REMOVE))DispatchMessageW(&msg);
            s.scrollTo(s.total);RECT page{},status{},host{};GetWindowRect(wnd,&host);GetWindowRect(s.drive,&page);
            GetWindowRect(GetDlgItem(s.drive,TD_MESSAGE),&status);
            require(status.left>=page.left && status.right<=page.right && status.bottom<=host.bottom);
        }
        int oldScroll=s.scroll;
        SetPropW(s.drive,L"TailNova.FormMin",(HANDLE)(INT_PTR)285);SendMessageW(wnd,TN_DRIVE_REMEASURE,0,0);
        require(s.formLayout && s.scroll==0 && s.total==std::max(285,s.viewport));
        s.scrollTo(s.total);require(s.scroll+s.viewport>=s.total);
        RemovePropW(s.drive,L"TailNova.FormMin");SendMessageW(wnd,TN_DRIVE_REMEASURE,0,0);
        require(!s.formLayout && s.scroll==oldScroll);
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
            check(IsWindowVisible(s.refreshButton)&&global.left>=nav.right&&global.right<=r.right&&global.bottom<=MulDiv(s.bar,s.dpi,96),"global refresh bounds");
            s.scrollTo(0);s.draw(dc,r);
            for(const auto& a:s.hits)check(a.r.left>=s.pad && a.r.right<=s.right && a.r.right>a.r.left,"action width");
            auto it=std::find_if(s.hits.begin(),s.hits.end(),[](auto& a){return a.id==peerId;});
            check(it!=s.hits.end() && ((it->r.top-s.deviceBounds.top>40)==s.compact),"device action position");
            s.action(peerId);check(s.open,"open picker");s.draw(dc,r);
            check(s.focus>=firstId && s.visiblePickerRows()>0,"picker focus");
            for(const auto& a:s.hits)if(a.id>=firstId)
                check(a.r.top>=s.scroll && a.r.bottom<=s.scroll+s.viewport+1,"picker clipped");
            for(int i=0;i<s.rowCount();++i)s.key(VK_DOWN);
            s.draw(dc,r);check(s.hits.back().id==firstId+s.rowCount()-1,"last selectable device");
            s.closePicker();s.key(VK_END);s.draw(dc,r);
            check(s.scroll+s.viewport>=s.total,"last settings row reachable at end");
            auto bottom=s.hits.back().r;s.ensureVisible(bottom.top,bottom.bottom);
            check(bottom.bottom<=s.scroll+s.viewport && bottom.top>=s.scroll,"last action clipped");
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
        }
    }
}
#endif
void preview(HDC h,RECT r,UINT dpi,bool dark) {
    Window w;
    w.dpi=dpi; w.dark=dark; w.c=palette(dark);
    w.compact=MulDiv(r.right-r.left,96,dpi)<ui::compactBelow;
    w.total=ui::sectionHeight(ui::Page::Settings,w.compact); w.viewport=MulDiv(r.bottom-r.top,96,dpi);
    w.startOn=true;
    w.recvPath=L"C:\\Users\\Public\\Downloads\\TailNova";
    Network net;
    net.pc="100.64.0.1";
    net.online=true;
    net.peers={{"1","100.64.0.15",L"Pixel 9 Pro"},{"2","100.64.0.24",L"Ubuntu"},
               {"3","100.64.0.32",L"Windows"}};
    w.model=ui::Devices::from(std::move(net));
    w.model.select("1");
    w.draw(h,r);
}
}
