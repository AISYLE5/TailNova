// SPDX-License-Identifier: BSD-3-Clause
    bool bypassOpen=false;
    int networkScroll=0,listScroll=0,bypassEditor=-2; // -2 list, -1 new, otherwise row index
    vector<BypassRule> bypassItems;
    BypassRule draft,initial;
    string bypassConfig,bypassIdentity,bypassSession;
    wstring bypassSummary;
    enum RuleAction { BackRule=-1, AddRule=-2, NameRule=-3, DestinationRule=-4,
        InterfaceRule=-5, LocalRule=-6, WhenRule=-7, CurrentLocal=-8, CurrentInterface=-9, DeleteRule=-10,
        SaveRule=-11, EnableRule=-12, CancelRule=-13, EditRow=-100, ToggleRow=-200 };
    static constexpr int listRuleHeight=96;
#include "bypass-editor.inc"
    int bypassHeight()const{
        if(bypassEditor==-2)return (ruleTight()?116:90)+std::max(1,int(bypassItems.size()))*listRuleHeight;
        return ruleActionsTop()+(bypassEditor<0?50:96);
    }
    void ruleLayout(int offset){
        scroll=offset;focus=0;layoutPage(true);
    }
    bool discardBypass(){
        return bypassEditor==-2||netEdit||
            (draft==initial&&ruleText(NameRule)==wide(initial.name)&&ruleText(DestinationRule)==wide(initial.destination)&&
                ruleText(InterfaceRule)==wide(initial.device)&&ruleText(LocalRule)==wide(initial.scope))||
            modernPrompt(hwnd,tr(L"放弃未保存的修改？",L"Discard unsaved changes?"),L"TailNova",MB_YESNO|MB_ICONWARNING)==IDYES;
    }
    void finishBypassEdit(){
        destroyRuleForm();bypassEditor=-2;draft=initial={};ruleLayout(listScroll);
    }
    void closeBypass(){
        destroyRuleForm();bypassOpen=false;bypassEditor=-2;bypassItems.clear();bypassIdentity.clear();bypassSession.clear();bypassConfig.clear();draft=initial={};
        ruleLayout(networkScroll);
    }
    void syncBypass(){
        if(!model.bypassEditable()||(!bypassIdentity.empty()&&(bypassIdentity!=model.identity||bypassSession!=model.session))){closeBypass();return;}
        bypassIdentity=model.identity;bypassSession=model.session;
        if(bypassConfig==*model.prefs->bypassRoutes)return;
        if(bypassEditor!=-2){
            notify(tr(L"规则已更新，请返回列表后重试。",L"Rules changed. Return to the list and try again."));
            return;
        }
        bypassConfig=*model.prefs->bypassRoutes;bypassItems=bypassRules(bypassConfig);
        ruleLayout(scroll);
    }
    bool canEditRules()const{
        return networkAvailable()&&ruleScopeCurrent();
    }
    void drawBypass(){
        if(bypassEditor!=-2)return; // Native editor occupies the clipped scrolling viewport.
        bool ready=canEditRules();
        button(BackRule,{pad,12,pad+56,50},L"←",false,true,true);
        bool tight=ruleTight();
        Rect summary=tight?Rect{pad,52,right,78}:Rect{pad+62,12,right-112,50};
        text(bypassSummary,summary,c.muted,Small);
        button(AddRule,{right-106,12,right,50},tr(L"＋ 添加规则",L"+ Add rule"),true,ready&&bypassItems.size()<32,false,Small);
        if(bypassItems.empty())text(tr(L"暂无绕行规则",L"No bypass rules"),{pad,tight?100.f:74.f,right,tight?174.f:148.f},c.muted,Body,true);
        for(int i=0;i<int(bypassItems.size());++i){
            auto& r=bypassItems[i];float y=(tight?90.f:64.f)+listRuleHeight*i;
            int edit=EditRow-i,sw=ToggleRow-i;
            Rect row{pad,y,right-68,y+88},action{right-67,y,right,y+88};
            auto title=r.title();
            if(ready){
                hits.push_back({edit,row,title});
                hits.push_back({sw,action,title,ROLE_SYSTEM_CHECKBUTTON,r.enabled});
            }
            if(y+88<scroll||y>scroll+viewport)continue;
            box({pad,y,right,y+88},10,hover==edit?c.subtle:c.panel,focused(edit)||focused(sw)?c.focus:c.line);
            auto info=r.traffic();
            auto state=r.state(model.bypassState(i))+L" · "+wide(r.device);
            text(title,{pad+14,y+5,right-70,y+34},c.ink,Medium);
            text(info,{pad+14,y+33,right-70,y+56},c.muted,Small);
            text(state,{pad+14,y+56,right-70,y+81},c.muted,Small);
            toggle(sw,{right-56,y+33,right-12,y+55},r.enabled,ready);
        }
    }
    void bypassAction(int id){
        if(id==BackRule||id==CancelRule){
            if(!discardBypass()||!bypassOpen)return;
            if(bypassEditor==-2)closeBypass();else{finishBypassEdit();syncBypass();}
            return;
        }
        if(!canEditRules())return;
        networkMenu=true;Finally done{[&]{networkMenu=false;}};
        auto next=bypassItems;
        if(bypassEditor==-2){
            if(id<=ToggleRow){
                auto& r=next.at(ToggleRow-id);r.enabled=!r.enabled;
            }else{
                if(id!=AddRule&&id>EditRow)return;
                listScroll=scroll;bypassEditor=id==AddRule?-1:EditRow-id;
                draft=initial=bypassEditor<0?BypassRule{}:next.at(bypassEditor);
                try{createRuleForm();ruleLayout(0);SetFocus(ruleControl(NameRule));}
                catch(...){finishBypassEdit();throw;}
                return;
            }
        }else if(id==CurrentInterface){
            vector<string> names{"system"};flyout::Rows choices;
            choices.push_back({1,flyout::Kind::Desktop,L"system",tr(L"系统路由",L"System routing")});
            for(auto& link:model.prefs->links)if(std::find(names.begin(),names.end(),link.name)==names.end()){
                names.push_back(link.name);choices.push_back({UINT(names.size()),flyout::Kind::Desktop,wide(link.name),wide(link.address)});
            }
            RECT rect{};GetWindowRect(ruleControl(CurrentInterface),&rect);
            auto selected=flyout::show(hwnd,{rect.left,rect.bottom},choices);
            if(selected>0&&size_t(selected)<=names.size()&&bypassOpen&&canEditRules())setRuleText(InterfaceRule,names[selected-1]);
            repaint();return;
        }else if(id==CurrentLocal){
            auto links=model.prefs->links;flyout::Rows choices;
            for(auto& link:links)choices.push_back({UINT(choices.size()+1),flyout::Kind::Desktop,wide(link.network),wide(link.name)});
            RECT rect{};GetWindowRect(ruleControl(CurrentLocal),&rect);
            auto selected=flyout::show(hwnd,{rect.left,rect.bottom},choices);
            if(selected>0&&size_t(selected)<=links.size()&&bypassOpen&&canEditRules())setRuleText(LocalRule,links[selected-1].network);
            repaint();return;
        }else if(id==DeleteRule&&bypassEditor>=0){
            if(modernPrompt(hwnd,tr(L"删除这条规则？",L"Delete this rule?"),L"TailNova",MB_YESNO|MB_ICONWARNING)!=IDYES||!bypassOpen||!canEditRules())return;
            next.erase(next.begin()+bypassEditor);
        }else if(id==SaveRule){
            readRuleDraft();if(!ruleValid)return;
            if(bypassEditor<0)next.push_back(draft);else next.at(bypassEditor)=draft;
        }else return;
        auto value=encodeBypass(next);
        if(value==bypassConfig){finishBypassEdit();return;}
        startNetworkEdit(ui::Control::BypassRoutes,value,bypassIdentity);
    }
