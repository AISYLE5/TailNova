// SPDX-License-Identifier: BSD-3-Clause
#include "../common/workspace.hpp"
#include "taildrive_ids.h"
#include "process.hpp"
#include "visual.hpp"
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
    recordId=6,accountId=9,coreUpdateId=10,appUpdateId=11,driveId=12,backendId=13,firstId=100
};
struct Result { ui::Devices model; std::atomic_bool ready=false; };
struct Area { int id; Rect r; };
struct Window:Canvas {
    HWND hwnd=nullptr;
    UINT dpi=96;
    bool dark=isDark(),open=false;
    bool editing=false,invalid=false,sizingPicker=false;
    DWORD code=defaultKey;
    wstring shortcutHint,logoutAccount;
    bool confirmLogout=false,confirmCore=false,wantOfficial=false;
    wstring coreNotice;
    Handle coreSwitch;
    Color c=day;
    vector<Area> hits;
    ui::Devices model;
    std::shared_ptr<Result> query;
    Handle accountProcess,updateProcess,appCheckProcess;
    int offset=0,hover=0,pressed=0,focus=0;
    ui::Page page=ui::Page::Transfer;
    HWND tabs[3]{},clip{},drive{};std::shared_ptr<void> driveState;
    HINSTANCE fixtureResources{};bool fixture=false;
    int bar=0,driveHeight=660;
    void controls(){
        bar=54;
        for(int i=0;i<3;++i)tabs[i]=CreateWindowW(L"BUTTON",ui::sections[i].get(),
            WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,0,0,1,1,hwnd,(HMENU)(INT_PTR)(80+i),GetModuleHandleW(nullptr),nullptr);
        clip=CreateWindowExW(WS_EX_CONTROLPARENT,L"STATIC",L"",WS_CHILD|WS_CLIPCHILDREN,0,0,1,1,hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);
    }
    void place(){
        if(!clip)return;
        RECT r{};GetClientRect(hwnd,&r);int top=MulDiv(bar,dpi,96),h=std::max(1,(int)r.bottom-top);
        int w=r.right,tab=std::min(MulDiv(108,dpi,96),w/3),x=(w-3*tab)/2;
        for(int i=0;i<3;++i)MoveWindow(tabs[i],x+i*tab,MulDiv(7,dpi,96),tab,MulDiv(39,dpi,96),TRUE);
        int header=std::max(0,MulDiv(ui::headerHeight-scroll,dpi,96));
        int col=std::min(w,MulDiv(ui::maxPageWidth,dpi,96));
        MoveWindow(clip,(w-col)/2,top+header,col,std::max(1,h-header),TRUE);
        if(drive)MoveWindow(drive,0,-MulDiv(std::max(0,scroll-ui::headerHeight),dpi,96),col,
            std::max(h-MulDiv(ui::headerHeight,dpi,96),MulDiv(driveHeight,dpi,96)),TRUE);
    }
    void switchPage(ui::Page next){
        if(next==page)return;
        if(next==ui::Page::Shares && !drive){
            drive=createDrivePage(clip,driveState,fixture,fixtureResources);if(!drive)return;
            ShowWindow(drive,SW_SHOWNOACTIVATE);
        }
        confirmCore=false;confirmLogout=false;closePicker();cancelEdit();focus=hover=pressed=0;scroll=0;page=next;
        ShowWindow(clip,page==ui::Page::Shares?SW_SHOWNOACTIVATE:SW_HIDE);
        RECT r{};GetClientRect(hwnd,&r);
        SendMessageW(hwnd,WM_SIZE,0,MAKELPARAM(r.right,r.bottom));SetFocus(hwnd);
        for(auto t:tabs)InvalidateRect(t,nullptr,TRUE);
        repaint();
    }
    bool navDraw(DRAWITEMSTRUCT* a){
        if(!a||a->CtlID<80||a->CtlID>82)return false;
        begin(a->hDC,a->rcItem,float(dpi));dc->SetTransform(D2D1::Matrix3x2F::Identity());
        auto d=dc->GetSize();float w=d.width,h=d.height;dc->Clear(D2D1::ColorF(c.bg));
        bool selected=(int)page==(int)a->CtlID-80;
        if(selected||(a->itemState&ODS_SELECTED))box({2,1,w-2,h-1},9,c.tint);
        if((a->itemState&ODS_FOCUS)&&!(a->itemState&ODS_NOFOCUSRECT))
            dc->DrawRoundedRectangle(D2D1::RoundedRect({3,2,w-3,h-2},8,8),paint(c.ink),1.2f);
        text(ui::sections[a->CtlID-80].get(),{3,0,w-3,h},selected?c.ink:c.muted,selected?Medium:Body,true);
        if(FAILED(dc->EndDraw()))dc.Reset();
        return true;
    }
    int bodyHeight() const {
        int base=ui::sectionHeight(page,compact);
        return page==ui::Page::Transfer?base+52+40*std::max(1,std::min(ui::peerPreviewLimit,model.count())):base;
    }
    void devicesOverview(){
        float y=ui::sectionHeight(page,compact)+6;
        text(ui::peerHeading(model.count()),{pad,y,right,y+26},c.ink,Heading);y+=34;
        int n=std::min(ui::peerPreviewLimit,model.count());
        if(!n){text(model.busy()?tr(L"正在读取…",L"Loading…"):model.unavailableReason(),{pad,y,right,y+30},c.muted,Small);return;}
        for(int i=0;i<n;++i){
            auto &d=model.devices[i];float split=std::max(labelX+68,right-134);
            text(d.mobile?L"\uE8EA":L"\uE7F4",{pad,y,pad+26,y+38},c.muted,Symbol,true);
            text(d.name.empty()?d.label:d.name,{pad+36,y,split,y+38},c.ink,Body);
            text(d.address,{split,y,right,y+38},c.muted,Small,false,true);
            y+=40;if(i+1<n)line(pad+36,y-1,right,y-1,c.line);
        }
    }
    int rowCount() const { return model.rows(false); }
    Rect deviceBounds{},keyBounds{};
    float origin=0,right=0,pad=ui::inset,labelX=ui::inset+18;
    bool compact=false;
    int total=ui::contentHeight;
    int visiblePickerRows() const {
        return std::min(rowCount(),std::clamp((viewport-20)/itemHeight,1,pickerRows));
    }
    int scroll=0,viewport=ui::contentHeight,wheel=0;
    void scrollTo(int position) {
        int next=std::clamp(position,0,std::max(0,total-viewport));
        if (scroll==next) return;
        scroll=next;
        hover=0;
        hits.clear();
        SetScrollPos(hwnd,SB_VERT,scroll,TRUE);place();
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
        SCROLLINFO info{sizeof info,SIF_RANGE|SIF_PAGE|SIF_POS,0,total-1,UINT(viewport),scroll};SetScrollInfo(hwnd,SB_VERT,&info,TRUE);
        repaint();
    }
    void showPicker(int index) {
        sizingPicker=true;
        total=std::max(total,int(deviceBounds.bottom)+16+visiblePickerRows()*itemHeight);
        SCROLLINFO info{sizeof info,SIF_RANGE|SIF_PAGE|SIF_POS,0,total-1,UINT(viewport),scroll};SetScrollInfo(hwnd,SB_VERT,&info,TRUE);
        sizingPicker=false;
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
    void repaint() { InvalidateRect(hwnd,nullptr,FALSE); }
    void theme() {
        dark=isDark();
        BOOL d=dark;
        DwmSetWindowAttribute(hwnd,20,&d,sizeof d);
        c=dark?night:day;
        HIGHCONTRASTW hc{sizeof hc};
        if(SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof hc,&hc,0) && !(hc.dwFlags&HCF_HIGHCONTRASTON)){
            // Windows 11 caption roles; older DWM versions simply ignore them.
            COLORREF bg=RGB(c.bg&255,c.bg&255,c.bg&255), fg=RGB(c.ink&255,c.ink&255,c.ink&255);
            DwmSetWindowAttribute(hwnd,35,&bg,sizeof bg); // DWMWA_CAPTION_COLOR
            DwmSetWindowAttribute(hwnd,36,&fg,sizeof fg); // DWMWA_TEXT_COLOR
        }
        repaint();
    }
    void reload(bool quiet=false) {
        if(query || (quiet && (editing || open || accountProcess)))return;
        if(!quiet){open=false;readSettings();model={};}
        query=std::make_shared<Result>();
        worker([q=query,w=hwnd] {
            q->model=ui::Devices::load();
            q->ready=true;
            PostMessageW(w,WM_APP+5,0,0);
        });
        repaint();
    }
    void loaded() {
        if (!query || !query->ready) return;
        if(open){query.reset();return;} // keep the open picker tied to its original device list
        model=std::move(query->model);
        if(model.official||!model.signedIn||model.accountEmail!=logoutAccount)confirmLogout=false;
        model.select(defaultPeer());
        if(page==ui::Page::Transfer && hwnd){RECT r{};GetClientRect(hwnd,&r);SendMessageW(hwnd,WM_SIZE,0,MAKELPARAM(r.right,r.bottom));}
        query.reset();
        offset=0;
        repaint();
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
        box(r,10,fill,primary?0:flat?0:enabled && focus==id?c.accent:c.line);
        text(s,r,ink,style,true);
    }
    void toggle(Rect r,bool on) {
        box(r,11,on?c.accent:c.line);
        float cx=on?r.right-11:r.left+11;
        box({cx-8,r.top+3,cx+8,r.bottom-3},8,on?c.onButton:c.panel,on?0:c.muted);
    }
    void header() {
        text(ui::sections[(int)page].get(),{pad,16,right,46},c.ink,Title);
        box({pad,53,pad+6,59},3,model.busy()?c.muted:model.state==ui::State::Connected?c.good:c.bad);
        text(model.subtitle,{pad+14,48,right,70},c.muted,Small);
    }
    void card(float y,float height) { box({pad,y,right,y+height},16,c.panel,c.line); }
    void row(const ui::Row& spec,float y) {
        const auto label=spec.label.get();
        if(spec.control==ui::Control::Autostart){
            if(hover==autostartId)box({pad+6,y+2,right-6,y+spec.height-2},10,c.tint);
            hits.push_back({autostartId,{pad,y,right,y+spec.height}});
            text(label,{labelX,y,right-66,y+spec.height},c.ink,Body);
            toggle({right-54,y+15,right-10,y+37},startOn);return;
        }
        // The label and action share a row at normal widths. On a narrow
        // window the entire text lane is available, with the same action below.
        Rect action=compact?Rect{labelX,y+51,right-16,y+86}:Rect{right-130,y+11,right-16,y+47};
        const float end=compact?right-16:action.left-12;
        const wchar_t* caption=L"";wstring sub;int id=0;bool enabled=true,primary=false,bad=false;
        switch(spec.control){
        case ui::Control::Account:
            id=accountId;sub=accountProcess?tr(L"正在处理账号请求…",L"Working…"):model.accountLabel();
            caption=model.official?tr(L"打开 Tailscale",L"Open Tailscale"):model.signedIn?tr(L"退出登录",L"Sign out"):tr(L"登录账号",L"Sign in");
            if(confirmLogout){sub=tr(L"此设备将断开连接；按 Esc 可取消。",L"This device will disconnect. Esc cancels.");caption=tr(L"确认退出",L"Confirm sign out");}
            enabled=(model.serviceReady||model.official)&&!accountProcess;primary=!model.signedIn;break;
        case ui::Control::Backend:
            id=backendId;enabled=!coreSwitch&&!accountProcess&&!updateProcess&&!model.busy();
            caption=confirmCore?ui::confirmSwitch():ui::backendAction(model.official);
            sub=coreSwitch?tr(L"正在切换…",L"Switching…"):confirmCore?ui::switchWarning():coreNotice.empty()?ui::backendName(model.official):coreNotice;
            break;
        case ui::Control::AppUpdate:case ui::Control::CoreUpdate:{
            bool app=spec.control==ui::Control::AppUpdate;
            id=app?appUpdateId:coreUpdateId;sub=app?ui::appVersion():model.official?L"Tailscale · "+wstring(model.coreVersionLabel()):wstring(model.coreVersionLabel());
            enabled=app?!appCheckProcess:(!updateProcess&&model.serviceReady&&!model.official);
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
        text(label,{labelX,y+4,end,y+27},c.ink,Body);
        text(sub,{labelX,y+26,end,y+48},bad?c.bad:c.muted,Small);
        button(id,action,caption,primary,enabled,false,Small);
    }
    void changeKey(){
        if(editing){if(!invalid)commit(code);return;}
        auto menu=CreatePopupMenu();if(!menu)return;
        Finally done{[&]{DestroyMenu(menu);}};
        AppendMenuW(menu,MF_STRING,1,tr(L"录入快捷键…",L"Record shortcut…"));
        AppendMenuW(menu,MF_STRING,2,tr(L"恢复默认",L"Restore default"));
        AppendMenuW(menu,MF_STRING,3,tr(L"停用快捷键",L"Disable shortcut"));
        POINT pt{MulDiv(int(origin+keyBounds.left),dpi,96),MulDiv(int(keyBounds.bottom)-scroll,dpi,96)};
        ClientToScreen(hwnd,&pt);
        auto choice=TrackPopupMenuEx(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_LEFTALIGN,pt.x,pt.y,hwnd,nullptr);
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
        c=dark?night:day;
        hits.clear();
        begin(h,r,float(dpi));
        dc->Clear(D2D1::ColorF(c.bg));
        float width=(r.right-r.left)*96.f/dpi;
        float pageWidth=std::min(width,float(ui::maxPageWidth));
        origin=std::floor((width-pageWidth)/2);
        pad=compact?ui::compactInset:ui::inset;
        right=pageWidth-pad;labelX=pad+(compact?14:18);
        dc->SetTransform(D2D1::Matrix3x2F::Translation(origin,float(-scroll)));
        dc->SetTransform(D2D1::Matrix3x2F::Translation(origin,float(bar-scroll)));
        if(page==ui::Page::Shares)header();else ui::section(*this,page,compact);
        if(page==ui::Page::Transfer)devicesOverview();
        if (open && !model.busy()) picker();
        if(bar){
            dc->SetTransform(D2D1::Matrix3x2F::Identity());
            dc->FillRectangle({0,0,width,float(bar)},paint(c.bg));line(0,float(bar)-1,width,float(bar)-1,c.line);
            if(width>625)text(L"TailNova",{20,0,130,float(bar)},c.ink,Heading);
        }
        if (FAILED(dc->EndDraw())) dc.Reset();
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
                if(coreSwitch||accountProcess||updateProcess||model.busy())break;
                auto mode=fixture?(model.official?Backend::Official:Backend::Private):activeBackend();
                if(mode==Backend::Unavailable||(mode==Backend::Official)!=model.official){confirmCore=false;coreNotice=tr(L"服务状态已改变，请刷新。",L"Service state changed. Refresh first.");reload();break;}
                if(!confirmCore||wantOfficial!=!model.official){confirmCore=true;wantOfficial=!model.official;coreNotice.clear();break;}
                confirmCore=false;if(fixture)break;
                auto exe=known(FOLDERID_ProgramFiles)+L"\\TailNova\\bin\\tailnova.exe";
                auto p=launch(exe,wantOfficial?L"--switch-core official":L"--switch-core private",true);
                coreSwitch=std::move(p.process);SetTimer(hwnd,54,250,nullptr);break;
            }
            case coreUpdateId: {
                if(coreSwitch || updateProcess || !model.serviceReady || activeBackend()!=Backend::Private)break;
                auto exe=known(FOLDERID_ProgramFiles)+L"\\TailNova\\bin\\tailnova.exe";
                auto p=launch(exe,chinese?L"update --ui-zh":L"update --ui-en",true);
                updateProcess=std::move(p.process);SetTimer(hwnd,43,300,nullptr);repaint();break;
            }
            case accountId: {
                if(coreSwitch)break;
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
        if(GetKeyState(VK_CONTROL)<0 && k>=49 && k<=51){switchPage((ui::Page)(k-49));return true;}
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
        if(k==VK_F5){reload();return true;}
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
        case WM_COMMAND:if(LOWORD(wp)>=80&&LOWORD(wp)<=82){switchPage((ui::Page)(LOWORD(wp)-80));return 0;}break;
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
            if (wp==SIZE_MINIMIZED) return 0;
            if(!sizingPicker)closePicker();
            hits.clear();
            hover=pressed=0;
            viewport=std::max(1,MulDiv(HIWORD(lp),96,dpi)-bar);
            // Ignore the non-client scrollbar when choosing a breakpoint: its
            // appearance must not change the very mode that made it necessary.
            int width=LOWORD(lp);
            if(GetWindowLongPtrW(hwnd,GWL_STYLE)&WS_VSCROLL)width+=GetSystemMetricsForDpi(SM_CXVSCROLL,dpi);
            compact=MulDiv(width,96,dpi)<ui::compactBelow;
            driveHeight=MulDiv(width,96,dpi)<450?800:660;
            if(!sizingPicker)total=page==ui::Page::Shares?ui::headerHeight+driveHeight:bodyHeight();
            SCROLLINFO info{sizeof info,SIF_RANGE|SIF_PAGE|SIF_POS,0,total-1,UINT(viewport),scroll};
            scroll=SetScrollInfo(hwnd,SB_VERT,&info,TRUE);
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
            if(wp==54 && coreSwitch && WaitForSingleObject(coreSwitch,0)==WAIT_OBJECT_0){
                DWORD result=5;GetExitCodeProcess(coreSwitch,&result);coreSwitch.close();KillTimer(hwnd,54);
                coreNotice=result?ui::backendResult(result):L"";
                if(drive){DestroyWindow(drive);drive=nullptr;driveState.reset();if(page==ui::Page::Shares){drive=createDrivePage(clip,driveState,fixture,fixtureResources);if(drive)ShowWindow(drive,SW_SHOWNOACTIVATE);place();}}
                reload();repaint();return 0;
            }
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
            if(wp==45 && IsWindowVisible(hwnd) && !IsIconic(hwnd))reload(true);
            if (wp==44 && appCheckProcess && WaitForSingleObject(appCheckProcess,0)==WAIT_OBJECT_0) {
                appCheckProcess.close();KillTimer(hwnd,44);repaint();
            }
            if (wp==43 && updateProcess && WaitForSingleObject(updateProcess,0)==WAIT_OBJECT_0) {
                updateProcess.close();KillTimer(hwnd,43);reload();repaint();
            }
            if (wp==42 && accountProcess && WaitForSingleObject(accountProcess,0)==WAIT_OBJECT_0) {
                DWORD code=1; GetExitCodeProcess(accountProcess,&code); accountProcess.close(); KillTimer(hwnd,42);
                if (code) MessageBoxW(hwnd,tr(L"账号操作未完成。请检查内置服务、网络、默认浏览器和当前用户权限后重试。",
                    L"Account action did not finish. Check the core, connection, default browser and permissions, then try again."),title,MB_OK|MB_ICONWARNING);
                reload(); repaint();
            }
            return 0;
        case WM_APP+5: loaded(); return 0;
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
        else MessageBoxW(hwnd,tr(L"操作失败，请检查当前用户权限。",L"Operation failed. Check permissions."),title,MB_ICONERROR);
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
    state.theme(); state.reload(); SetTimer(hwnd,45,15000,nullptr);
    ShowWindow(hwnd,SW_SHOWNORMAL);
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
        if(msg.message==WM_KEYDOWN && GetKeyState(VK_CONTROL)<0 && msg.wParam>=49 && msg.wParam<=51){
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
    ui::activate(ui::Quit,[]{},[]{},quitDesktop);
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
    SendMessageW(s.tabs[1],BM_CLICK,0,0);
    auto embedded=s.drive;require(embedded && GetAncestor(embedded,GA_ROOT)==wnd && IsWindowVisible(embedded));
    SendMessageW(s.tabs[2],BM_CLICK,0,0);require(!IsWindowVisible(embedded)&&s.page==ui::Page::Settings);
    s.model.state=ui::State::Offline;s.model.official=false;s.action(backendId);require(s.confirmCore && s.wantOfficial && !s.coreSwitch);
    require(s.key(VK_ESCAPE) && !s.confirmCore);s.model.official=true;s.action(backendId);require(s.confirmCore && !s.wantOfficial);
    s.key(VK_ESCAPE);s.model.official=false;
    SendMessageW(s.tabs[1],BM_CLICK,0,0);require(s.drive==embedded&&IsWindowVisible(embedded));
    SendMessageW(s.tabs[0],BM_CLICK,0,0);require(s.page==ui::Page::Transfer&&!IsWindowVisible(embedded));
    Network net;net.online=true;net.hasAccount=true;net.accountEmail="demo@example.test";net.coreVersion="1.106.6";net.backend="Running";net.peers={{"one","100.64.0.2",L"Demo"}};
    for(int i=3;i<=14;++i)net.peers.push_back({std::to_string(i),"100.64.0."+std::to_string(i),L"Fixture"});
    s.model=ui::Devices::from(std::move(net));s.model.select("");
    wchar_t previewDir[32768]{};
    if(GetEnvironmentVariableW(L"TN_TEST_WORKSPACE_PREVIEW",previewDir,32768)){
        auto sz=windowSize(840,630,GetDpiForWindow(wnd));SetWindowPos(wnd,nullptr,0,0,sz.cx,sz.cy,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE);
        for(auto page:{ui::Page::Transfer,ui::Page::Shares,ui::Page::Settings}){
            s.switchPage(page);RedrawWindow(wnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
            RECT r{};GetClientRect(wnd,&r);HDC screen=GetDC(wnd),dc=CreateCompatibleDC(screen);
            auto bitmap=CreateCompatibleBitmap(screen,r.right,r.bottom);require(dc&&bitmap);
            auto prev=SelectObject(dc,bitmap);require(PrintWindow(wnd,dc,PW_CLIENTONLY));
            SelectObject(dc,prev);DeleteDC(dc);ReleaseDC(wnd,screen);
            Payload png;png.bitmap={bitmap,[](void* p){DeleteObject(p);}};encodeImage(png);
            wstring file=wstring(previewDir)+wchar_t(92)+L"Windows-"+std::to_wstring((int)page)+L".png";
            Handle f(CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));require(f);writeAll(f,png.png.data(),png.png.size());
        }
        s.switchPage(ui::Page::Transfer);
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
            check(s.scroll+s.viewport>=s.total,"device overview reachable at end");
            auto bottom=s.hits.back().r;s.ensureVisible(bottom.top,bottom.bottom);
            check(bottom.bottom<=s.scroll+s.viewport && bottom.top>=s.scroll,"last action clipped");
            s.key(VK_HOME);require(s.scroll==0);
        }
    }
}
#endif
void preview(HDC h,RECT r,UINT dpi,bool dark) {
    Window w;
    w.dpi=dpi; w.dark=dark; w.c=dark?night:day;
    w.compact=MulDiv(r.right-r.left,96,dpi)<ui::compactBelow;
    w.total=ui::pageHeight(w.compact); w.viewport=MulDiv(r.bottom-r.top,96,dpi);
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
