// SPDX-License-Identifier: BSD-3-Clause
    void switchPage(ui::Page next){
        if(bypassOpen){if(!discardBypass())return;closeBypass();}
        if(next==page)return;
        if(next==ui::Page::Shares && !drive){
            drive=createDrivePage(clip,driveState,fixture,fixtureResources);if(!drive)return;
            ShowWindow(drive,SW_SHOWNOACTIVATE);
        }
        auto previous=page;
        saved[int(page)]={scroll,focus};
        confirmLogout=false;cancelEdit();
        page=next;scroll=saved[int(page)].scroll;focus=saved[int(page)].focus;
        if(previous==ui::Page::Shares){if(drive)SendMessageW(drive,TN_DRIVE_VISIBILITY,FALSE,0);ShowWindow(clip,SW_HIDE);}
        if(page==ui::Page::Network&&!fixture)reload(true);
        layoutPage(true);
        // Complete the page's layout before exposing child controls.
        if(page==ui::Page::Shares){ShowWindow(clip,SW_SHOWNOACTIVATE);SendMessageW(drive,TN_DRIVE_VISIBILITY,TRUE,0);if(!fixture)PostMessageW(drive,TN_DRIVE_CHECK,0,0);}
        InvalidateRect(tabs[int(previous)],nullptr,FALSE);
        InvalidateRect(tabs[int(page)],nullptr,FALSE);
    }
    HWND hotAction{};
    static LRESULT CALLBACK actionProc(HWND button,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
        auto& window=*reinterpret_cast<Window*>(data);
        if(msg==WM_ERASEBKGND)return 1;
        if(msg==WM_MOUSEMOVE&&(button==window.progressButton||button==window.refreshButton)&&window.hotAction!=button){
            TRACKMOUSEEVENT track{sizeof track,TME_LEAVE,button,0};
            if(TrackMouseEvent(&track)){
                auto previous=std::exchange(window.hotAction,button);
                if(previous)InvalidateRect(previous,nullptr,FALSE);
                InvalidateRect(button,nullptr,FALSE);
            }
        }else if((msg==WM_MOUSELEAVE||(msg==WM_ENABLE&&!wp))&&window.hotAction==button){
            window.hotAction=nullptr;
            InvalidateRect(button,nullptr,FALSE);
        }
        if(msg==WM_LBUTTONDOWN||msg==WM_LBUTTONDBLCLK||msg==WM_POINTERDOWN)
            desktopInputCue(window.hwnd,WM_LBUTTONDOWN);
        return DefSubclassProc(button,msg,wp,lp);
    }
    bool navDraw(DRAWITEMSTRUCT* a){
        if(!a||(a->CtlID!=sidebarId&&a->CtlID!=refreshId&&a->CtlID!=progressId&&(a->CtlID<80||a->CtlID>=80+ui::pageCount)))return false;
        begin(a->hDC,a->rcItem,float(dpi));dc->SetTransform(D2D1::Matrix3x2F::Identity());
        auto d=dc->GetSize();float w=d.width,h=d.height;
        bool refresh=a->CtlID==refreshId,toolbar=a->CtlID==sidebarId||refresh||a->CtlID==progressId,selected=!toolbar&&int(page)==int(a->CtlID)-80;
        bool down=a->itemState&ODS_SELECTED,disabled=a->itemState&ODS_DISABLED;
        dc->Clear(D2D1::ColorF(toolbar?c.bg:c.sidebar));
        unsigned bg=down?c.line:toolbar?c.bg:selected?c.tint:c.sidebar;
        unsigned fg=disabled||toolbar?c.muted:selected?c.accent:c.ink;
        bool high=highContrast;
        bool action=refresh||a->CtlID==progressId;
        if(action&&!disabled&&!high){
            if(down||hotAction==a->hwndItem){
                bg=down?c.tint:c.subtle;
                fg=down?c.accent:c.ink;
            }else bg=c.bg;
        }
        if(high&&(selected||down)){bg=c.button;fg=c.onButton;}
        box({1,1,w-1,h-1},9,bg,high?c.line:0);
        if(desktopFocusCue(a->hwndItem,a->itemState|(action?ODS_NOFOCUSRECT:0),high))
            dc->DrawRoundedRectangle(D2D1::RoundedRect({2,2,w-2,h-2},9,9),paint(c.focus),1.5f);
        if(a->CtlID==sidebarId){
            icon(ui::Icon::Sidebar,w/2-9,h/2-9,fg);
        }else if(toolbar){
            bool wide=w>=84;
            icon(refresh?ui::Icon::Refresh:ui::Icon::Progress,wide?9.f:w/2-9,h/2-9,fg);
            if(wide)text(!refresh?ui::progressLabel.get():query?ui::refreshing.get():ui::refreshShort.get(),{29,0,w-5,h},fg,Small,true);
        }else{
            int index=a->CtlID-80;bool wide=w>130;
            icon(ui::navigationIcons[index],13,h/2-9,high||selected?fg:c.muted);
            if(wide)text(ui::sections[index].get(),{44,0,w-6,h},fg,selected?Medium:Body);
        }
        if(FAILED(dc->EndDraw())){brush.Reset();dc.Reset();}
        return true;
    }
