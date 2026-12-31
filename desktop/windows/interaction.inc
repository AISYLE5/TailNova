// SPDX-License-Identifier: BSD-3-Clause
    void invalidateControl(int id){
        if(!id)return;
        for(auto& area:hits)if(area.id==id){
            // Include the outer focus ring and round outwards at fractional DPI.
            auto r=area.r;
            if(bypassOpen&&id<=EditRow){r.left=pad;r.right=right;}
            float scale=dpi/96.f;
            RECT bounds{LONG(std::floor((origin+r.left-5)*scale)),LONG(std::floor((bar-scroll+r.top-5)*scale)),
                        LONG(std::ceil((origin+r.right+5)*scale)),LONG(std::ceil((bar-scroll+r.bottom+5)*scale))};
            InvalidateRect(hwnd,&bounds,FALSE);
            return;
        }
    }
    int hit(int x,int y) {
        if(x*96.f/dpi<side||y*96.f/dpi<bar||page==ui::Page::Shares)return 0;
        if(hits.empty())UpdateWindow(hwnd);
        float a=x*96.f/dpi-origin,b=y*96.f/dpi-bar+scroll;
        for (auto it=hits.rbegin();it!=hits.rend();++it) {
            auto r=it->r;
            if (a>=r.left && a<r.right && b>=r.top && b<r.bottom) return it->id;
        }
        return 0;
    }
    void action(int id) {
        if(id!=accountId)confirmLogout=false;
        if (editing && id!=recordId) cancelEdit();
        try {
            if(bypassOpen&&id<0){bypassAction(id);return;}
            if(id>=firstId){
                if(page!=ui::Page::Home||mode!=SendMode::Checked)return;
                auto d=model.device(id-firstId);if(!d)return;
                auto next=selection;
                bool checked=!containsPeerKey(next,d->key);
                if(!togglePeerKey(next,d->key,checked)){
                    if(checked&&!fixture)notify(tr(L"勾选设备数量已达上限。",L"The recipient selection limit has been reached."));
                    return;
                }
                if(!fixture)setSelectedPeers(model.identity,next);
                selection=std::move(next);focus=id;animate(id,checked);repaint();return;
            }
            focus=id;
            if(id>=networkId&&id<networkId+ui::networkCount){networkAction(static_cast<ui::Control>(ui::networkFirst+id-networkId));repaint();return;}
            switch (id) {
            case settingsId:switchPage(ui::Page::Settings);focus=accountId;ensureVisible(0,ui::groupTitleHeight+ui::sectionTop+ui::rowHeight(ui::rowFor(ui::Control::Account),compact));break;
            case filesId:
                if(!fixture&&sendActionAvailable())chooseFilesAndSend(hwnd,{model.identity,model.session});
                break;
            case clipboardId:
#ifdef TN_RESIZE_TEST
                if(fixture&&sendActionAvailable()){verifyClipboardBatchDispatch(mode,selection);++fixtureClipboardVerified;break;}
#endif
                if(!fixture&&sendActionAvailable())requestClipboardSend(false,{model.identity,model.session});
                break;
            case modeChooseId: case modeCheckedId:{
                auto next=id==modeChooseId?SendMode::ChooseEachTime:SendMode::Checked;
                if(mode!=next){if(!fixture)setSendMode(next);mode=next;hits.clear();hover=pressed=0;animate(modeChooseId,next==SendMode::ChooseEachTime);animate(modeCheckedId,next==SendMode::Checked);}
                break;
            }
            case copyStopId: case copyStartId:{
                if(page!=ui::Page::Home||(id==copyStopId&&!conflictAdviceVisible())||
                    (id==copyStartId&&!conflictAdviceVisible()&&!coreStartAdviceVisible()))break;
                wstring command=id==copyStopId?ui::stopOfficialCommand:ui::startCoreCommand;
                if(!fixture)putClipboard(hwnd,command);
                copiedCommand=id;break;
            }
            case progressId: if(!fixture)requestSendProgress();break;
            case openFolderId: if(!fixture)openReceiveFolder(hwnd);break;
            case driveId: switchPage(ui::Page::Shares);break;
            case appUpdateId: {
                if(appCheckProcess)break;
                auto exe=known(FOLDERID_ProgramFiles)+L"\\TailNova\\bin\\tailnova.exe";
                auto args=wstring(L"--tailnova-gui-app-check ")+ui::appVersion()+(chinese?L" --ui-zh":L" --ui-en");
                auto p=launch(exe,args,true);appCheckProcess=std::move(p.process);
                repaint();break;
            }
            case coreUpdateId: {
                if(updateProcess || netEdit || !model.serviceReady || activeBackend()!=Backend::Private)break;
                auto exe=known(FOLDERID_ProgramFiles)+L"\\TailNova\\bin\\tailnova.exe";
                auto p=launch(exe,chinese?L"update --ui-zh":L"update --ui-en",true);
                updateProcess=std::move(p.process);repaint();break;
            }
            case accountId: {
                if(netEdit)break;
                if (accountProcess || !model.serviceReady) break;
                if(model.signedIn){
                    if(!validPeerKey(model.identity)||!validSession(model.session))break;
                    if(!confirmLogout||logoutIdentity!=model.identity||logoutSession!=model.session){
                        confirmLogout=true;logoutAccount=model.accountEmail;logoutIdentity=model.identity;logoutSession=model.session;break;
                    }
                    confirmLogout=false;
#ifdef TN_RESIZE_TEST
                    if(fixture)break; // A failing confirmation fixture must never perform logout.
#endif
                    accountThread=true;
                    accountProcess=worker([id=logoutIdentity,session=logoutSession]{runBoundLogout(id,session);});
                }else{
#ifdef TN_RESIZE_TEST
                    if(fixture)break;
#endif
                    auto exe=known(FOLDERID_ProgramFiles)+L"\\TailNova\\bin\\tailnova.exe";
                    auto p=launch(exe,L"--tailnova-gui-account login",true);
                    accountThread=false;accountProcess=std::move(p.process);
                }
                break;
            }
            case recordId: changeKey();break;
            case receiveDirId: {
                if(receiveDirProcess)break;
                auto folder=chooseFolder();
                if(!folder.empty()&&folder!=recvPath){
                    pendingReceiveDir=folder;
                    receiveDirProcess=worker([folder]{setReceiveDir(utf8(folder));});
                }
                break;
            }
            case autostartId:{
                bool old=startOn;setAutostart(!old);startOn=autostartEnabled();
                if(startOn!=old)animate(id,startOn);
                break;
            }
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
        if(k==VK_TAB&&ruleForm)return ruleTab(GetKeyState(VK_SHIFT)<0);
        if (k==VK_ESCAPE) {
            if(bypassOpen){bypassAction(-1);return true;}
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
        if(k==VK_PRIOR||k==VK_NEXT||k==VK_HOME||k==VK_END){
            scrollTo(k==VK_HOME?0:k==VK_END?total:scroll+(k==VK_NEXT?viewport:-viewport));
            return true;
        }
        if(hits.empty()&&page!=ui::Page::Shares)UpdateWindow(hwnd);
        if (k==VK_TAB && !hits.empty()) {
            if (editing) cancelEdit();
            int i=0,count=int(hits.size());
            while (i<count && hits[i].id!=focus) ++i;
            bool back=GetKeyState(VK_SHIFT)<0;
            if((i==0&&back)||(i==count-1&&!back)){
                focus=0;SetFocus(back?(IsWindowEnabled(refreshButton)?refreshButton:progressButton):tabs[0]);repaint();return true;
            }
            auto next=hits[i==count?(back?count-1:0):i+(back?-1:1)];
            focus=next.id;
            ensureVisible(next.r.top-6,next.r.bottom+6);
            repaint();
            return true;
        }
        if(page==ui::Page::Home&&(focus==modeChooseId||focus==modeCheckedId)&&(k==VK_LEFT||k==VK_RIGHT)){
            action(k==VK_LEFT?modeChooseId:modeCheckedId);return true;
        }
        if ((k==VK_UP || k==VK_DOWN) && page==ui::Page::Home && model.totalCount()>0 && focus>=firstId) {
            int i=std::clamp(focus-firstId+(k==VK_DOWN?1:-1),0,model.totalCount()-1);
            focus=firstId+i;
            auto at=std::find_if(hits.begin(),hits.end(),[&](const Area& a){return a.id==focus;});
            if(at!=hits.end())ensureVisible(at->r.top,at->r.bottom);
            repaint();return true;
        }
        if (k==VK_RETURN || k==VK_SPACE) {
            if (focus&&std::any_of(hits.begin(),hits.end(),[&](auto a){return a.id==focus;})) {
                action(focus);
                return true;
            }
        }
        return false;
    }
