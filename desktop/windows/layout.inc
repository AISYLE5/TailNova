// SPDX-License-Identifier: BSD-3-Clause
    // Quantize once, at native child-window boundaries. Direct2D and the
    // inverse pointer transform must use exactly this column at fractional DPI.
    struct FrameBounds {
        int navDip,navPx,railPx,usablePx,columnWidthPx;
    };
    int sidebarWidth(int width)const{
        if(width<ui::navCompactBelow)return ui::navNarrow;
        return ui::navWide-int(std::round((ui::navWide-ui::navNarrow)*amount(sidebarId,sidebarCollapsed)));
    }
    FrameBounds frameBounds(int clientPx)const{
        int nav=sidebarWidth(MulDiv(clientPx,96,dpi));
        int navPx=MulDiv(nav,dpi,96);
        int railPx=rail&&total>viewport?MulDiv(14,dpi,96):0;
        int usable=std::max(1,clientPx-railPx);
        return {nav,navPx,railPx,usable,std::max(1,usable-navPx)};
    }
    void place(){
        if(!clip)return;
        RECT r{};GetClientRect(hwnd,&r);int top=MulDiv(bar,dpi,96),h=std::max(1,(int)r.bottom-top);
        auto bounds=frameBounds(r.right);
        side=bounds.navDip;
        int w=bounds.usablePx,sx=bounds.navPx,margin=MulDiv(10,dpi,96);
        const bool narrow=MulDiv(r.right,96,dpi)<ui::navCompactBelow;
        const bool icons=narrow||page==ui::Page::Home;
        int refreshWidth=MulDiv(icons?38:96,dpi,96);
        struct Move { HWND child; int x,y,width,height; };
        Move pending[ui::pageCount+4];
        int count=0;
        constexpr UINT flags=SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOCOPYBITS;
        auto movePane=[&](HWND child,int x,int y,int width,int height){
            RECT old{};GetWindowRect(child,&old);MapWindowPoints(nullptr,GetParent(child),(POINT*)&old,2);
            RECT next{x,y,x+width,y+height};
            if(EqualRect(&old,&next))return;
            if(child==clip||child==drive)SetWindowPos(child,nullptr,x,y,width,height,flags);
            else pending[count++]={child,x,y,width,height};
        };
        if(bounds.railPx)movePane(rail,bounds.usablePx,top,bounds.railPx,h);
        if(narrow&&GetFocus()==sidebarToggle)SetFocus(tabs[int(page)]);
        if(!narrow)movePane(sidebarToggle,sx+margin,MulDiv(5,dpi,96),MulDiv(38,dpi,96),MulDiv(38,dpi,96));
        movePane(refreshButton,std::max(sx+margin,w-margin-refreshWidth),MulDiv(5,dpi,96),refreshWidth,MulDiv(38,dpi,96));
        int progressWidth=MulDiv(icons?38:136,dpi,96);
        movePane(progressButton,w-margin-refreshWidth-progressWidth,MulDiv(5,dpi,96),progressWidth,MulDiv(38,dpi,96));
        int logicalH=MulDiv(r.bottom,96,dpi);
        int navTop=std::min(62,std::max(38,logicalH-4*36-4));
        int step=std::clamp((logicalH-navTop-4)/ui::pageCount,29,46);
        for(int i=0;i<ui::pageCount;++i)
            movePane(tabs[i],MulDiv(6,dpi,96),MulDiv(navTop+step*i,dpi,96),sx-MulDiv(12,dpi,96),MulDiv(step-4,dpi,96));
        // Commit sibling moves together. The drive has a different parent.
        if(count){
            auto batch=count>1?BeginDeferWindowPos(count):nullptr;
            for(int i=0;batch&&i<count;++i){
                auto& m=pending[i];
                batch=DeferWindowPos(batch,m.child,nullptr,m.x,m.y,m.width,m.height,flags);
            }
            if(!batch||!EndDeferWindowPos(batch))for(int i=0;i<count;++i){
                auto& m=pending[i];
                SetWindowPos(m.child,nullptr,m.x,m.y,m.width,m.height,flags);
            }
        }
        if(bool(GetWindowLongW(sidebarToggle,GWL_STYLE)&WS_VISIBLE)==narrow)
            ShowWindow(sidebarToggle,narrow?SW_HIDE:SW_SHOWNOACTIVATE);
        if(ruleForm)placeRuleForm(bounds.navPx,top,bounds.columnWidthPx,h);
        if(page!=ui::Page::Shares)return;
        int head=guideOnly?0:ui::sectionTop;
        int header=std::max(0,MulDiv(head-scroll,dpi,96));
        int col=bounds.columnWidthPx;
        movePane(clip,bounds.navPx,top+header,col,std::max(1,h-header));
        if(drive){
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
        const float pageWidth=float(width-sidebarWidth(width)-14);
        return std::max(1.f,pageWidth-2*(compact?ui::compactInset:ui::inset)-28);
    }
    int commandButtonsHeight(float width) const {
        if(conflictAdviceVisible())return width<340?82:42;
        return coreStartAdviceVisible()?42:0;
    }
    int warningTop()const{return ui::homeConnectionHeight-4;}
    int connectionHeight() const {
        if(!serviceConflict&&!coreStartAdviceVisible())return ui::homeConnectionHeight;
        auto layout=conflictLayout(conflictAvailableWidth());
        DWRITE_TEXT_METRICS m{};check(layout->GetMetrics(&m));
        return std::max(ui::homeConnectionHeight,warningTop()+int(std::ceil(m.height))+16+commandButtonsHeight(conflictAvailableWidth()));
    }
    int bodyHeight() const {
        if(bypassOpen)return bypassHeight();
        if(page==ui::Page::Home)return ui::homeLayout(model.totalCount(),connectionHeight()).bottom;
        return ui::sectionHeight(page,compact);
    }
    void syncHomeLayout(){
        if(page!=ui::Page::Home||!hwnd)return;
        total=bodyHeight();scroll=std::clamp(scroll,0,std::max(0,total-viewport));
        hits.clear();syncRail();place();
    }
    Rect keyBounds{};
    float origin=0,right=0,pad=ui::inset,labelX=ui::inset+18;
    bool compact=false;
    int total=ui::homeHeight(0),cardTop=ui::sectionTop;
    int scroll=0,viewport=ui::homeHeight(0),wheel=0;
    void scrollTo(int position) {
        int next=std::clamp(position,0,std::max(0,total-viewport));
        if (scroll==next) return;
        scroll=next;
        hover=0;
        hits.clear();
        syncRail();
        if(page==ui::Page::Shares||ruleForm)place();
        invalidatePage();
    }
    void ensureVisible(float top,float bottom) {
        if (top<scroll) scrollTo(int(top));
        else if (bottom>scroll+viewport) scrollTo(int(std::ceil(bottom))-viewport);
    }
    void layoutPage(bool restoringPage){
        hits.clear();
        hover=pressed=0;
        RECT client{};GetClientRect(hwnd,&client);
        viewport=std::max(1,MulDiv(client.bottom,96,dpi)-bar);
        // The inset rail does not affect the width breakpoint.
        int width=client.right;
        side=sidebarWidth(MulDiv(width,96,dpi));
        compact=MulDiv(width,96,dpi)<ui::compactBelow;
        int measured=drive?(int)(INT_PTR)GetPropW(drive,L"TailNova.DriveHeight"):0;
        driveHeight=measured>0?measured:(MulDiv(width,96,dpi)-side<450?800:660);
        bool newGuide=page==ui::Page::Shares && drive && GetPropW(drive,L"TailNova.SetupOnly");
        if(page==ui::Page::Shares&&guideOnly!=newGuide)scroll=0;
        if(page==ui::Page::Shares)guideOnly=newGuide;
        total=page==ui::Page::Shares?(guideOnly?0:ui::sectionTop)+driveHeight:bodyHeight();
        if(!restoringPage&&page==ui::Page::Home&&focus>=firstId&&model.device(focus-firstId)){
            auto layout=ui::homeLayout(model.totalCount(),connectionHeight());
            int bottom=layout.devices+(focus-firstId+1)*ui::homeDeviceHeight;
            if(bottom-ui::homeDeviceHeight<scroll)scroll=bottom-ui::homeDeviceHeight;
            if(bottom>scroll+viewport)scroll=bottom-viewport;
        }
        scroll=std::clamp(scroll,0,std::max(0,total-viewport));
        syncRail();
        place();repaint(!restoringPage);
    }
