// SPDX-License-Identifier: BSD-3-Clause
    bool networkAvailable() const {
        return model.networkEditable()&&!query&&!netEdit&&!accountProcess&&!updateProcess;
    }
    void startNetworkEdit(ui::Control control,const string& value,const string& scope){
        if(!networkAvailable()||!model.canChange(control)||model.identity!=scope||
                (control==ui::Control::BypassRoutes&&!model.bypassEditable()))return;
        if(fixture)return;
        netEdit=std::make_shared<EditResult>();
        auto change=ui::setting(control);networkFeedback.begin(change,scope);
        try{worker([q=netEdit,w=hwnd,change,value,scope,session=model.session,expected=model.prefs->bypassRoutes]{
            try{q->model=ui::Devices::from(editNetwork(scope,change,value,expected,session));}
            catch(const Error& e){q->error=e.why?e.why:tr(L"网络设置未完成。",L"Network setting not completed.");}
            catch(...){q->error=tr(L"网络设置未完成。",L"Network setting not completed.");}
            q->ready=true;PostMessageW(w,WM_APP+6,0,0);
        });}catch(...){netEdit.reset();networkFeedback.complete(false);throw;}
        repaint();
    }
    void networkLoaded(){
        if(!netEdit||!netEdit->ready)return;
        auto result=std::move(netEdit);
        if(!networkFeedback.target||networkFeedback.scope!=model.identity){networkFeedback={};reload(true,true);return;}
        networkFeedback.complete(result->error.empty(),result->error);
        if(result->error.empty()){
            if(page==ui::Page::Network&&model.prefs&&result->model.prefs){
                for(int i=0;i<ui::networkCount;++i){
                    auto control=ui::Control(ui::networkFirst+i);
                    if(ui::networkToggle(control)&&model.prefs->enabled(ui::setting(control))!=result->model.prefs->enabled(ui::setting(control))){
                        animate(networkId+i,result->model.prefs->enabled(ui::setting(control)));
                    }
                }
            }
            if(bypassOpen&&bypassEditor!=-2)finishBypassEdit();
            acceptModel(std::move(result->model));
        }else{
            reload(true,true);notify(result->error.c_str());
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
        if(!networkAvailable()||!model.canChange(control))return;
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
                bool selected=prefs.autoExit.empty()&&(prefs.exitID==node.id||(!prefs.exitIP.empty()&&(prefs.exitIP==node.ipv4||prefs.exitIP==node.ipv6)));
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
        }else if(control==ui::Control::BypassRoutes){
            if(model.bypassEditable()){
                bypassOpen=true;networkScroll=scroll;scroll=0;focus=0;syncBypass();layoutPage(true);
            }
        }else if(control==ui::Control::AdvertiseRoutes){
            if(auto edited=editRoutePrompt(hwnd,wide(prefs.routes))){
                auto value=normalizeSubnetRoutes(utf8(*edited));
                if(value!=prefs.routes)startNetworkEdit(control,value,scope);
            }
        }
    }
    void networkRow(const ui::Row& spec,float y){
        auto control=spec.control;int id=networkId+int(control)-ui::networkFirst;
        bool enabled=(networkAvailable()||netEdit||query)&&model.canChange(control);
        const bool feedback=networkFeedback.matches(model,control);
        const auto detailColor=feedback?(networkFeedback.failed?c.bad:c.warning):c.muted;
        if(ui::networkToggle(control)){
            bool on=model.prefs&&model.prefs->enabled(ui::setting(control));
            Rect r{pad+5,y+3,right-5,y+spec.height-3};
            if(enabled){hits.push_back({id,r,spec.label.get(),ROLE_SYSTEM_CHECKBUTTON,on});if(hover==id||focused(id))box(r,8,pressed==id?c.tint:c.subtle,focused(id)?c.focus:0);}
            rowIcon(control,y,spec.height,enabled);
            float tx=right-65,ty=compact?y+41:y+(spec.height-22)/2;
            text(spec.label.get(),{labelX,y+4,compact?right-12:tx,y+29},enabled?c.ink:c.muted,Medium);
            auto hint=networkFeedback.detail(model,control);
            text(hint,{labelX,y+28,tx,y+(compact?64:spec.height-4)},detailColor,Small);
            toggle(id,{right-54,ty,right-10,ty+22},on,enabled);
            return;
        }
        Rect action=compact?Rect{labelX,y+51,right-16,y+86}:Rect{right-16-ui::actionWidth,y+11,right-16,y+47};
        float end=compact?right-16:action.left-12;
        wstring sub,caption;
        switch(control){
        case ui::Control::ExitNode:exitBounds=action;sub=model.exitLabel();caption=ui::select.get();break;
        case ui::Control::AdvertiseRoutes:sub=model.routeLabel();caption=ui::change.get();break;
        case ui::Control::BypassRoutes:sub=bypassSummary;caption=tr(L"管理",L"Manage");enabled=enabled&&model.bypassEditable();break;
        case ui::Control::AdminConsole:sub=tr(L"管理 Tailnet 设备与路由",L"Manage tailnet devices and routes");caption=tr(L"打开",L"Open");enabled=true;break;
        case ui::Control::DNSConsole:sub=tr(L"管理 Tailnet DNS",L"Manage tailnet DNS");caption=tr(L"打开",L"Open");enabled=true;break;
        case ui::Control::IPv4:case ui::Control::IPv6:{
            auto& address=control==ui::Control::IPv4?model.ipv4:model.ipv6;
            sub=address.empty()?wstring(ui::unavailable.get()):wide(address);
            caption=tr(L"复制",L"Copy");enabled=model.signedIn&&!address.empty();break;}
        default:return;
        }
        rowIcon(control,y,spec.height,enabled);
        if(control<=ui::Control::WebClient&&(control!=ui::Control::BypassRoutes||feedback))sub=networkFeedback.detail(model,control);
        text(spec.label.get(),{labelX,y+4,end,y+27},c.ink,Medium);
        text(sub,{labelX,y+26,end,y+48},detailColor,Small);
        button(id,action,caption,false,enabled,control==ui::Control::IPv4||control==ui::Control::IPv6,Small);
        if(enabled)hits.back().label=wstring(spec.label.get())+L" · "+sub+L" · "+caption;
    }
