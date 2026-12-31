// SPDX-License-Identifier: BSD-3-Clause
    HWND rulePane{},ruleForm{};
    HFONT ruleFont{};
    UINT ruleFontDpi=0;
    int rulePlacedWidth=0,rulePlacedMode=-1;
    bool ruleValid=false;
    enum {RuleTitle=500,RuleLabel=510,RuleError=520};
    static int ruleNativeID(int id){return id<0?600-id:id;}
    static int ruleActionID(HWND h){int id=GetDlgCtrlID(h);return id>600?600-id:id;}
    HWND ruleControl(int id)const{return ruleForm?GetDlgItem(ruleForm,ruleNativeID(id)):nullptr;}
    int ruleWidth()const{
        RECT r{};GetClientRect(hwnd,&r);
        int width=MulDiv(r.right,96,dpi);
        return width-sidebarWidth(width)-14-2*(compact?ui::compactInset:ui::inset);
    }
    bool ruleStacked()const{return ruleWidth()<530;}
    bool ruleTight()const{return ruleWidth()<300;}
    int ruleFieldsBottom()const{return 90+5*(ruleStacked()?70:48)+(ruleTight()?72:0);}
    int ruleActionsTop()const{return ruleFieldsBottom()+46;}
    void destroyRuleForm(){
        if(rulePane&&IsWindow(rulePane)){
            if(IsChild(rulePane,GetFocus()))SetFocus(hwnd);
            DestroyWindow(rulePane);
        }
        rulePane=ruleForm=nullptr;
        if(ruleFont){DeleteObject(ruleFont);ruleFont=nullptr;}
        ruleFontDpi=0;rulePlacedWidth=0;rulePlacedMode=-1;ruleValid=false;
    }
    static COLORREF ruleRGB(unsigned color){return RGB(color>>16,color>>8,color);}
    void updateRuleTheme(){
        if(!ruleForm)return;
        for(int id:{NameRule,DestinationRule,InterfaceRule,LocalRule,WhenRule,EnableRule})
            SetWindowTheme(ruleControl(id),highContrast?nullptr:id==EnableRule?L"":dark?L"DarkMode_Explorer":L"Explorer",nullptr);
        RedrawWindow(rulePane,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
    }
    void setRuleText(int id,const string& value){SetWindowTextW(ruleControl(id),wide(value).c_str());}
    wstring ruleText(int id)const{
        wchar_t buf[513]{};
        GetWindowTextW(ruleControl(id),buf,513);
        return buf;
    }
    bool ruleScopeCurrent()const{
        return model.bypassEditable()&&model.identity==bypassIdentity&&model.session==bypassSession&&*model.prefs->bypassRoutes==bypassConfig;
    }
    void syncRuleControls(){
        if(!ruleForm)return;
        const bool writable=ruleScopeCurrent()&&!netEdit,ready=canEditRules();
        auto enable=[&](int id,bool on){if(auto h=ruleControl(id);h&&bool(IsWindowEnabled(h))!=on)EnableWindow(h,on);};
        for(int id:{NameRule,DestinationRule,InterfaceRule,LocalRule,WhenRule,EnableRule})enable(id,writable);
        enable(CurrentInterface,ready);enable(CurrentLocal,ready&&!model.prefs->links.empty());
        enable(SaveRule,ready&&ruleValid);enable(DeleteRule,ready);
    }
    void readRuleDraft(){
        if(!ruleForm)return;
        ruleValid=false;
        wstring error;
        try{
            draft.name=utf8(ruleText(NameRule));draft.destination=utf8(ruleText(DestinationRule));
            draft.device=utf8(ruleText(InterfaceRule));draft.scope=utf8(ruleText(LocalRule));
            draft.enabled=SendMessageW(ruleControl(EnableRule),BM_GETCHECK,0,0)==BST_CHECKED;
            draft.when=SendMessageW(ruleControl(WhenRule),CB_GETCURSEL,0,0)==1?"exit":"core";
            if(!draft.destination.empty()&&!draft.device.empty()){
                (void)draft.encode();ruleValid=true;
            }else error=tr(L"请填写目标地址和出口接口。",L"Enter a destination and interface.");
        }catch(const Error& e){error=e.why?e.why:tr(L"请检查规则输入。",L"Check the rule fields.");}
        catch(...){error=tr(L"请检查规则输入。",L"Check the rule fields.");}
        SetWindowTextW(ruleControl(RuleError),error.c_str());syncRuleControls();
    }
    void revealRuleControl(HWND control){
        RECT r{};GetWindowRect(control,&r);MapWindowPoints(nullptr,ruleForm,(POINT*)&r,2);
        ensureVisible(MulDiv(r.top,96,dpi)-4,MulDiv(r.bottom,96,dpi)+4);
    }
    bool ruleTab(bool back,HWND from=nullptr){
        if(!ruleForm)return false;
        constexpr int order[]={BackRule,EnableRule,NameRule,DestinationRule,InterfaceRule,CurrentInterface,
            LocalRule,CurrentLocal,WhenRule,CancelRule,SaveRule,DeleteRule};
        vector<HWND> tabsInForm;
        for(int id:order)if(auto h=ruleControl(id);h&&IsWindowEnabled(h))tabsInForm.push_back(h);
        if(tabsInForm.empty())return false;
        auto at=std::find(tabsInForm.begin(),tabsInForm.end(),from);
        if(at==tabsInForm.end())at=back?std::prev(tabsInForm.end()):tabsInForm.begin();
        else if((back&&at==tabsInForm.begin())||(!back&&std::next(at)==tabsInForm.end())){
            SetFocus(back?(IsWindowEnabled(refreshButton)?refreshButton:progressButton):tabs[0]);return true;
        }else at+=back?-1:1;
        revealRuleControl(*at);SetFocus(*at);return true;
    }
    bool ruleKey(MSG& msg){
        if(!ruleForm||msg.message!=WM_KEYDOWN||!IsChild(ruleForm,msg.hwnd))return false;
        HWND focused=GetFocus();
        if(msg.wParam==VK_ESCAPE){
            if(focused==ruleControl(WhenRule)&&SendMessageW(focused,CB_GETDROPPEDSTATE,0,0))return false;
            action(CancelRule);return true;
        }
        if(msg.wParam==VK_TAB)return ruleTab(GetKeyState(VK_SHIFT)<0,focused);
        if(msg.wParam==VK_RETURN){
            int id=ruleActionID(focused);
            if(id==BackRule||id==EnableRule||id==CurrentInterface||id==CurrentLocal||id==CancelRule||id==SaveRule||id==DeleteRule){
                if(!(msg.lParam&(1LL<<30)))SendMessageW(focused,BM_CLICK,0,0);
                return true;
            }
        }
        return false;
    }
    static LRESULT CALLBACK ruleProc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
        auto& w=*reinterpret_cast<Window*>(data);
        switch(msg){
        case WM_PAINT:{
            PAINTSTRUCT ps{};auto dc=BeginPaint(h,&ps);SetDCBrushColor(dc,ruleRGB(w.c.bg));
            FillRect(dc,&ps.rcPaint,(HBRUSH)GetStockObject(DC_BRUSH));EndPaint(h,&ps);return 0;
        }
        case WM_ERASEBKGND:return 1;
        case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:case WM_CTLCOLORLISTBOX:case WM_CTLCOLORBTN:{
            auto dc=(HDC)wp;int id=GetDlgCtrlID((HWND)lp);
            unsigned background=msg==WM_CTLCOLOREDIT||msg==WM_CTLCOLORLISTBOX?w.c.panel:w.c.bg;
            SetTextColor(dc,ruleRGB(id==RuleError?w.c.bad:!IsWindowEnabled((HWND)lp)?w.c.muted:w.c.ink));
            SetBkColor(dc,ruleRGB(background));SetDCBrushColor(dc,ruleRGB(background));
            return (LRESULT)GetStockObject(DC_BRUSH);
        }
        case WM_DRAWITEM:{
            auto& a=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);bool enabled=!(a.itemState&ODS_DISABLED);
            int id=ruleActionID(a.hwndItem);
            if(id==WhenRule){
                bool selected=a.itemState&ODS_SELECTED;
                SetDCBrushColor(a.hDC,ruleRGB(selected?w.c.button:w.c.panel));
                FillRect(a.hDC,&a.rcItem,(HBRUSH)GetStockObject(DC_BRUSH));
                if(a.itemID!=UINT(-1)){
                    wchar_t label[96]{};SendMessageW(a.hwndItem,CB_GETLBTEXT,a.itemID,(LPARAM)label);
                    SetTextColor(a.hDC,ruleRGB(!enabled?w.c.muted:selected?w.c.onButton:w.c.ink));SetBkMode(a.hDC,TRANSPARENT);
                    auto r=a.rcItem;r.left+=MulDiv(6,w.dpi,96);
                    DrawTextW(a.hDC,label,-1,&r,DT_SINGLELINE|DT_LEFT|DT_VCENTER|DT_NOPREFIX);
                }
                if(a.itemState&ODS_FOCUS)DrawFocusRect(a.hDC,&a.rcItem);
                return TRUE;
            }
            bool primary=id==SaveRule,down=a.itemState&ODS_SELECTED;
            auto bg=enabled&&primary?(down?w.c.pressed:w.c.button):down?w.c.tint:w.c.panel;
            auto fg=!enabled?w.c.muted:primary?w.c.onButton:id==DeleteRule?w.c.bad:w.c.ink;
            SetDCBrushColor(a.hDC,ruleRGB(bg));FillRect(a.hDC,&a.rcItem,(HBRUSH)GetStockObject(DC_BRUSH));
            SetDCBrushColor(a.hDC,ruleRGB(w.c.line));FrameRect(a.hDC,&a.rcItem,(HBRUSH)GetStockObject(DC_BRUSH));
            SetTextColor(a.hDC,ruleRGB(fg));SetBkMode(a.hDC,TRANSPARENT);
            wchar_t label[96]{};GetWindowTextW(a.hwndItem,label,96);auto r=a.rcItem;
            DrawTextW(a.hDC,label,-1,&r,DT_SINGLELINE|DT_CENTER|DT_VCENTER|DT_NOPREFIX);
            if(desktopFocusCue(a.hwndItem,a.itemState,w.highContrast)){InflateRect(&r,-3,-3);DrawFocusRect(a.hDC,&r);}
            return TRUE;
        }
        case WM_COMMAND:{
            HWND source=(HWND)lp;int id=ruleActionID(source),event=HIWORD(wp);
            if(!w.ruleForm)return 0;
            if(((id==NameRule||id==DestinationRule||id==InterfaceRule||id==LocalRule)&&event==EN_CHANGE)||
                (id==WhenRule&&event==CBN_SELCHANGE)||(id==EnableRule&&event==BN_CLICKED))w.readRuleDraft();
            else if((id==CurrentInterface||id==CurrentLocal||id==SaveRule||id==CancelRule||id==DeleteRule||id==BackRule)&&event==BN_CLICKED)w.action(id);
            else if(event==EN_SETFOCUS||event==CBN_SETFOCUS||event==BN_SETFOCUS)w.revealRuleControl(source);
            return 0;
        }
        case WM_MOUSEWHEEL:return SendMessageW(w.hwnd,msg,wp,lp);
        }
        return DefSubclassProc(h,msg,wp,lp);
    }
    static LRESULT CALLBACK ruleInputProc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
        auto& w=*reinterpret_cast<Window*>(data);
        if(msg==WM_MOUSEWHEEL&&(h!=w.ruleControl(WhenRule)||!SendMessageW(h,CB_GETDROPPEDSTATE,0,0)))
            return SendMessageW(w.hwnd,msg,wp,lp);
        return DefSubclassProc(h,msg,wp,lp);
    }
    void createRuleForm(){
        auto instance=GetModuleHandleW(nullptr);
        rulePane=CreateWindowExW(WS_EX_CONTROLPARENT,L"STATIC",L"",WS_CHILD|WS_CLIPCHILDREN,0,0,1,1,hwnd,nullptr,instance,nullptr);
        require(rulePane);
        ruleForm=CreateWindowExW(WS_EX_CONTROLPARENT,L"STATIC",L"",WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN,0,0,1,1,rulePane,nullptr,instance,nullptr);
        require(ruleForm);
        auto make=[&](int id,const wchar_t* cls,const wchar_t* caption,DWORD style,DWORD ex=0){
            HWND child=CreateWindowExW(ex,cls,caption,WS_CHILD|WS_VISIBLE|style,0,0,1,1,ruleForm,(HMENU)(INT_PTR)ruleNativeID(id),instance,nullptr);
            require(child);
            if(style&WS_TABSTOP)require(SetWindowSubclass(child,ruleInputProc,1,(DWORD_PTR)this));
            return child;
        };
        auto label=[&](int id,const wchar_t* text){make(id,L"STATIC",text,SS_LEFT|SS_NOPREFIX|SS_CENTERIMAGE);};
        auto button=[&](int id,const wchar_t* text){make(id,L"BUTTON",text,WS_TABSTOP|BS_OWNERDRAW|BS_NOTIFY);};
        auto entry=[&](int i,int id,const wchar_t* text,const string& value,const wchar_t* hint){
            label(RuleLabel+i,text);
            HWND edit=make(id,L"EDIT",wide(value).c_str(),WS_TABSTOP|ES_AUTOHSCROLL,WS_EX_CLIENTEDGE);
            SendMessageW(edit,EM_LIMITTEXT,512,0);SendMessageW(edit,EM_SETCUEBANNER,TRUE,(LPARAM)hint);
        };
        label(RuleTitle,bypassEditor<0?tr(L"添加规则",L"Add rule"):tr(L"编辑规则",L"Edit rule"));
        button(BackRule,tr(L"返回",L"Back"));
        auto check=make(EnableRule,L"BUTTON",tr(L"启用此规则",L"Enable rule"),WS_TABSTOP|BS_AUTOCHECKBOX|BS_NOTIFY);
        SendMessageW(check,BM_SETCHECK,draft.enabled?BST_CHECKED:BST_UNCHECKED,0);
        entry(0,NameRule,tr(L"名称（可选）",L"Name (optional)"),draft.name,tr(L"最多 32 个字符",L"Up to 32 characters"));
        entry(1,DestinationRule,tr(L"目标地址",L"Destination"),draft.destination,L"IPv4 / IPv6 / CIDR");
        entry(2,InterfaceRule,tr(L"出口接口",L"Interface"),draft.device,tr(L"接口名称或 system",L"Adapter name or system"));
        button(CurrentInterface,tr(L"选择网卡",L"Choose adapter"));
        entry(3,LocalRule,tr(L"本机网络（可选）",L"Local network (optional)"),draft.scope,L"IPv4 / IPv6 CIDR");
        button(CurrentLocal,tr(L"当前网段",L"Local subnet"));
        label(RuleLabel+4,tr(L"生效条件",L"Activation"));
        auto when=make(WhenRule,L"COMBOBOX",L"",WS_TABSTOP|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL);
        for(auto value:{tr(L"核心运行时",L"While core runs"),tr(L"仅使用出口节点时",L"Exit node only")})SendMessageW(when,CB_ADDSTRING,0,(LPARAM)value);
        SendMessageW(when,CB_SETCURSEL,draft.when=="exit"?1:0,0);
        make(RuleError,L"STATIC",L"",SS_LEFT|SS_NOPREFIX);
        button(CancelRule,tr(L"取消",L"Cancel"));button(SaveRule,tr(L"保存并应用",L"Save and apply"));
        if(bypassEditor>=0)button(DeleteRule,tr(L"删除",L"Delete"));
        require(SetWindowSubclass(rulePane,ruleProc,1,(DWORD_PTR)this)&&SetWindowSubclass(ruleForm,ruleProc,1,(DWORD_PTR)this));
        updateRuleTheme();readRuleDraft();
    }
    void placeRuleForm(int x,int y,int width,int height){
        if(!ruleForm)return;
        auto px=[&](int v){return MulDiv(v,dpi,96);};
        SetWindowPos(rulePane,HWND_TOP,x,y,width,height,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        SetWindowPos(ruleForm,nullptr,0,-px(scroll),width,px(total),SWP_NOZORDER|SWP_NOACTIVATE);
        bool fontChanged=ruleFontDpi!=dpi;
        if(fontChanged){
            auto font=CreateFontW(-px(14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,chinese?L"Microsoft YaHei UI":L"Segoe UI");
            if(font){
                for(HWND child=GetWindow(ruleForm,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))SendMessageW(child,WM_SETFONT,(WPARAM)font,TRUE);
                if(ruleFont)DeleteObject(ruleFont);
                ruleFont=font;ruleFontDpi=dpi;
                SendMessageW(ruleControl(WhenRule),CB_SETITEMHEIGHT,WPARAM(-1),px(25));
                SendMessageW(ruleControl(WhenRule),CB_SETITEMHEIGHT,0,px(30));
            }
        }
        int inset=compact?ui::compactInset:ui::inset,end=std::max(inset+1,MulDiv(width,96,dpi)-inset);
        bool stacked=ruleStacked(),tight=ruleTight();
        int mode=(stacked?1:0)|(tight?2:0)|(compact?4:0);
        if(!fontChanged&&rulePlacedWidth==width&&rulePlacedMode==mode)return;
        rulePlacedWidth=width;rulePlacedMode=mode;
        auto move=[&](int id,int left,int top,int right,int bottom){
            if(auto h=ruleControl(id))SetWindowPos(h,nullptr,px(left),px(top),std::max(1,px(right)-px(left)),std::max(1,px(bottom)-px(top)),SWP_NOZORDER|SWP_NOACTIVATE);
        };
        move(RuleTitle,inset,12,end-80,46);move(BackRule,end-74,12,end,46);
        move(EnableRule,inset,54,end,82);
        int top=90,fieldX=stacked?inset:inset+184,helperWidth=chinese?92:116;
        const int fields[]={NameRule,DestinationRule,InterfaceRule,LocalRule,WhenRule};
        for(int i=0;i<5;++i){
            int helper=i==2?CurrentInterface:i==3?CurrentLocal:0;
            int fieldTop=top+(stacked?24:0);
            move(RuleLabel+i,inset,top,stacked?end:fieldX-10,top+(stacked?22:32));
            move(fields[i],fieldX,fieldTop,helper&&!tight?end-helperWidth-8:end,fieldTop+(i==4?160:32));
            if(helper){
                int helperTop=tight?fieldTop+36:fieldTop;
                move(helper,end-helperWidth,helperTop,end,helperTop+32);
            }
            top+=stacked?70:48;if(helper&&tight)top+=36;
        }
        move(RuleError,inset,top,end,top+42);
        int actions=ruleActionsTop(),cancelWidth=tight?68:112;
        move(CancelRule,inset,actions,inset+cancelWidth,actions+36);
        move(SaveRule,inset+cancelWidth+8,actions,end,actions+36);
        move(DeleteRule,inset,actions+46,end,actions+82);
    }
