// SPDX-License-Identifier: BSD-3-Clause
    void controls(){
        bar=ui::toolbarHeight;
        rail=CreateWindowW(L"SCROLLBAR",tr(L"滚动",L"Scroll"),WS_CHILD|SBS_VERT,0,0,1,1,hwnd,(HMENU)(INT_PTR)79,GetModuleHandleW(nullptr),nullptr);
        if(rail)SetWindowSubclass(rail,railProc,1,(DWORD_PTR)this);
        for(int i=0;i<ui::pageCount;++i)tabs[i]=CreateWindowW(L"BUTTON",ui::sections[i].get(),
            WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,0,0,1,1,hwnd,(HMENU)(INT_PTR)(80+i),GetModuleHandleW(nullptr),nullptr);
        refreshButton=CreateWindowW(L"BUTTON",ui::refreshAll.get(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,
            0,0,1,1,hwnd,(HMENU)(INT_PTR)refreshId,GetModuleHandleW(nullptr),nullptr);
        progressButton=CreateWindowW(L"BUTTON",ui::progressLabel.get(),WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,
            0,0,1,1,hwnd,(HMENU)(INT_PTR)progressId,GetModuleHandleW(nullptr),nullptr);
        sidebarToggle=CreateWindowW(L"BUTTON",ui::sidebarToggle.get(),WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,
            0,0,1,1,hwnd,(HMENU)(INT_PTR)sidebarId,GetModuleHandleW(nullptr),nullptr);
        require(refreshButton&&progressButton&&sidebarToggle);
        for(auto button:tabs)require(SetWindowSubclass(button,actionProc,1,reinterpret_cast<DWORD_PTR>(this)));
        for(auto button:{sidebarToggle,progressButton,refreshButton})
            require(SetWindowSubclass(button,actionProc,1,reinterpret_cast<DWORD_PTR>(this)));
        clip=CreateWindowExW(WS_EX_CONTROLPARENT,L"STATIC",L"",WS_CHILD|WS_CLIPCHILDREN,0,0,1,1,hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);
    }
    void draw(HDC h,RECT r,const RECT* dirty=nullptr) {
        hits.clear();
        begin(h,r,float(dpi));
        auto bounds=frameBounds(r.right-r.left);
        const float dip=96.f/dpi;
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        if(dirty)dc->PushAxisAlignedClip({dirty->left*dip,dirty->top*dip,dirty->right*dip,dirty->bottom*dip},D2D1_ANTIALIAS_MODE_ALIASED);
        dc->Clear(D2D1::ColorF(c.bg));
        const float width=bounds.usablePx*dip,height=(r.bottom-r.top)*dip;
        side=bounds.navDip;
        float pageWidth=bounds.columnWidthPx*dip;
        origin=bounds.navPx*dip;
        pad=compact?ui::compactInset:ui::inset;
        right=pageWidth-pad;
        showRowIcons=(r.right-r.left)*dip>=ui::rowIconMinWidth;
        labelX=pad+(showRowIcons?(compact?48:54):10);
        dc->SetTransform(D2D1::Matrix3x2F::Translation(origin,float(bar-scroll)));
        if(page==ui::Page::Home)home();
        else if(bypassOpen)drawBypass();
        else if(page==ui::Page::Network||page==ui::Page::Settings)ui::section(*this,ui::groups(page),compact);
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        if(!dirty||dirty->left<bounds.navPx||dirty->top<MulDiv(bar,dpi,96)){
            dc->FillRectangle({0,0,float(side),height},paint(c.sidebar));
            line(float(side)-.5f,0,float(side)-.5f,height,c.line);
            dc->FillRectangle({float(side),0,width,float(bar)},paint(c.bg));
            line(float(side),bar-.5f,width,bar-.5f,c.line);
            if(side>=ui::navWide-16){
                text(L"TailNova",{50,0,float(side)-6,float(bar)},c.ink,Heading);
                if(height>=290)text(ui::appVersion(),{14,height-28,float(side)-8,height-3},c.muted,Small);
            }
            const bool narrow=MulDiv(r.right-r.left,96,dpi)<ui::navCompactBelow;
            const float titleX=narrow?origin+pad:float(side)+56;
            text(bypassOpen?tr(L"绕行规则",L"Bypass rules"):ui::sections[(int)page].get(),{titleX,0,width-(narrow?90:250),float(bar)},c.ink,compact?Heading:Title);
        }
        if(dirty)dc->PopAxisAlignedClip();
        if(FAILED(dc->EndDraw())){brush.Reset();dc.Reset();return;}
        if(dirty&&(dirty->left>=bounds.navPx||dirty->top>=MulDiv(bar,dpi,96)))return;
        int pixels=MulDiv(28,dpi,96);
        if(brandPixels!=pixels){
            if(brandIcon)DestroyIcon(brandIcon);
            brandPixels=pixels;
            brandIcon=static_cast<HICON>(LoadImageW(fixtureResources?fixtureResources:GetModuleHandleW(nullptr),
                 MAKEINTRESOURCEW(101),IMAGE_ICON,pixels,pixels,LR_DEFAULTCOLOR));
        }
        if(brandIcon)DrawIconEx(h,r.left+MulDiv(14,dpi,96),r.top+(MulDiv(bar,dpi,96)-pixels)/2,
            brandIcon,pixels,pixels,0,nullptr,DI_NORMAL);
    }
