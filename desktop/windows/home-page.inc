// SPDX-License-Identifier: BSD-3-Clause
    bool sendActionAvailable() const {
        // Checked mode with no saved recipients is still an intentional
        // action: the receiver explains why it did not send. Offline or
        // loading local state remains disabled like the previous Home view.
        return mode==SendMode::Checked?model.state==ui::State::Connected:model.available();
    }
    void drawSendMode(float y){
        auto option=[&](int id,SendMode candidate,const wchar_t* label,Rect r){
            bool active=mode==candidate,hot=hover==id||pressed==id;
            hits.push_back({id,r,label,ROLE_SYSTEM_RADIOBUTTON,active});
            float strength=amount(id,active);
            box(r,8,blend(hot?c.bg:c.panel,c.tint,strength),
                focused(id)?c.focus:highContrast?c.line:0);
            text(label,r,active?c.accent:c.muted,Small,true);
        };
        text(ui::sendModeLabel.get(),{pad+12,y+2,right-10,y+22},c.ink,Medium);
        if(right-pad>=245){
            float mid=(pad+right)/2;
            option(modeChooseId,SendMode::ChooseEachTime,ui::sendChooseEachTime.get(),{pad+8,y+28,mid-4,y+68});
            option(modeCheckedId,SendMode::Checked,ui::sendChecked.get(),{mid+4,y+28,right-8,y+68});
        }else{
            option(modeChooseId,SendMode::ChooseEachTime,ui::sendChooseEachTime.get(),{pad+8,y+24,right-8,y+47});
            option(modeCheckedId,SendMode::Checked,ui::sendChecked.get(),{pad+8,y+50,right-8,y+73});
        }
    }
    void home(){
        const auto layout=ui::homeLayout(model.totalCount(),connectionHeight());
        float y=layout.connection;
        const auto dot=model.state==ui::State::Connected?c.good:model.state==ui::State::Failed?c.bad:c.muted;
        const float cy=y+14;
        box({pad+2,cy-4,pad+10,cy+4},4,dot);
        text(model.subtitle,{pad+18,cy-14,right,cy+14},c.ink,Medium);
        if(model.signedIn){
            Rect account{pad,cy+12,right,cy+36};
            text(model.accountLabel(),account,c.muted,Body);
        }
        if(auto layout=conflictLayout(right-pad-28)){
            dc->DrawTextLayout({pad+14,y+warningTop()},layout.Get(),paint(c.bad),D2D1_DRAW_TEXT_OPTIONS_CLIP);
            DWRITE_TEXT_METRICS m{};check(layout->GetMetrics(&m));
            float top=y+warningTop()+std::ceil(m.height)+6,left=pad+14,last=right-14;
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
        line(pad,layout.clipboard-12,right,layout.clipboard-12,c.line);
        auto actionRect=[&](float top){return Rect{pad,top,right,top+ui::homeQuickHeight};};
        button(clipboardId,actionRect(layout.clipboard),ui::send.get(),true,sendActionAvailable());
        button(filesId,actionRect(layout.files),ui::sendFilesLabel.get(),false,mode==SendMode::Checked?sendActionAvailable():model.available(false),true);
        box({pad,float(layout.mode),right,float(layout.bottom-16)},10,c.panel,c.line);
        drawSendMode(float(layout.mode));
        y=layout.devices;
        line(pad+12,y,right-12,y,c.line);
        if(!model.totalCount()){
            bool login=model.serviceReady&&!model.signedIn;
            if(login)button(settingsId,{right-96,y+12,right-12,y+48},ui::sections[int(ui::Page::Settings)].get());
            text(login&&compact?tr(L"请先登录",L"Sign in first"):model.emptyMessage(),
                {pad+12,y,right-(login?100:12),y+ui::homeDeviceHeight},c.muted,Small);
        }
        const bool selectable=mode==SendMode::Checked;
        // Preserve off-screen keyboard/MSAA rows, but recompute geometry and
        // selection only on actual layout/model/selection changes.
        if(selectable){
            if(peerHitRevision!=peerRevision||peerHitPad!=pad||peerHitRight!=right||peerHitTop!=y||peerHitSelection!=selection||peerHitCache.size()!=size_t(model.totalCount())){
                peerHitCache.clear();peerHitCache.reserve(model.totalCount());
                for(int i=0;i<model.totalCount();++i){
                    float top=y+i*ui::homeDeviceHeight;auto d=model.device(i);
                    peerHitCache.push_back({firstId+i,{pad+3,top+2,right-3,top+ui::homeDeviceHeight-2},{},ROLE_SYSTEM_CHECKBUTTON,containsPeerKey(selection,d->key)});
                }
                peerHitRevision=peerRevision;peerHitPad=pad;peerHitRight=right;peerHitTop=y;peerHitSelection=selection;
            }
            hits.insert(hits.end(),peerHitCache.begin(),peerHitCache.end());
        }
        const int first=std::max(0,(scroll-layout.devices)/ui::homeDeviceHeight);
        for(int i=first;i<model.totalCount();++i){
            float top=y+i*ui::homeDeviceHeight;
            if(top>scroll+viewport)break;
            auto d=model.device(i);
            const int id=firstId+i;
            Rect hitRow{pad+3,top+2,right-3,top+ui::homeDeviceHeight-2};
            bool checked=selectable&&peerHitCache[i].checked;
            if(i)line(pad+12,top,right-12,top,c.line);
            if(selectable&&(hover==id||focused(id)||pressed==id))box(hitRow,8,pressed==id?c.tint:c.subtle,focused(id)?c.focus:0);
            float cy=top+ui::homeDeviceHeight/2.f;
            iconTile(ui::deviceIcon(d->mobile),pad+12,cy,d->online);
            const float nameX=pad+54,textEnd=right-(selectable?68:12);
            float addressWidth=8.f*float(d->address.size())+10;
            if(!d->address.empty()&&textEnd-nameX>=addressWidth+100){
                text(d->name.empty()?d->label:d->name,{nameX,top+6,textEnd-addressWidth,top+30},c.ink,Medium);
                text(d->address,{textEnd-addressWidth,top+6,textEnd,top+30},c.muted,Small,false,true);
            }else text(d->label,{nameX,top+6,textEnd,top+30},c.ink,Medium);
            text(d->presence(),{nameX,top+30,textEnd,top+54},d->online?c.good:c.muted,Small);
            if(selectable)toggle(id,{right-56,top+19,right-12,top+41},checked);
        }
    }
