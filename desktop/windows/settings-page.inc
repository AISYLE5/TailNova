// SPDX-License-Identifier: BSD-3-Clause
    void row(const ui::Row& spec,float y) {
        const auto label=spec.label.get();
        if(y>cardTop)line(labelX,y,right-16,y,c.line);
        if(ui::networkControl(spec.control)){networkRow(spec,y);return;}
        if(spec.control==ui::Control::Folder){
            rowIcon(spec.control,y,spec.height);
            float start=compact?labelX:right-182;
            float mid=compact?(start+right-12)/2:right-100;
            float top=y+(compact?51:11);
            float end=compact?right-12:start-8;
            text(label,{labelX,y+4,end,y+27},c.ink,Medium);
            text(recvPath,{labelX,y+26,end,y+48},c.muted,Small);
            button(openFolderId,{start,top,mid-4,top+36},tr(L"打开",L"Open"),false,true,false,Small);
            button(receiveDirId,{mid+4,top,right-12,top+36},ui::change.get(),false,true,false,Small);
            return;
        }
        if(spec.control==ui::Control::Autostart){
            Rect bounds{pad+5,y+3,right-5,y+spec.height-3};
            if(hover==autostartId||focused(autostartId))box(bounds,8,pressed==autostartId?c.tint:c.subtle,focused(autostartId)?c.focus:0);
            rowIcon(spec.control,y,spec.height);
            hits.push_back({autostartId,bounds,label,ROLE_SYSTEM_CHECKBUTTON,startOn});
            text(label,{labelX,y,right-66,y+spec.height},c.ink,Medium);
            toggle(autostartId,{right-54,y+15,right-10,y+37},startOn);return;
        }
        // The label and action share a row at normal widths. On a narrow
        // window the entire text lane is available, with the same action below.
        Rect action=compact?Rect{labelX,y+51,right-16,y+86}:Rect{right-16-ui::actionWidth,y+11,right-16,y+47};
        const float end=compact?right-16:action.left-12;
        const wchar_t* caption=L"";wstring sub;int id=0;bool enabled=true,primary=false,bad=false;
        switch(spec.control){
        case ui::Control::Account:
            id=accountId;sub=accountProcess?tr(L"正在处理账号请求…",L"Working…"):model.accountLabel();
            caption=model.signedIn?tr(L"退出登录",L"Sign out"):tr(L"登录账号",L"Sign in");
            if(confirmLogout){sub=tr(L"此设备将断开连接；按 Esc 可取消。",L"This device will disconnect. Esc cancels.");caption=tr(L"确认退出",L"Confirm sign out");}
            enabled=model.serviceReady&&!accountProcess&&!netEdit;primary=!model.signedIn;break;
        case ui::Control::AppUpdate:case ui::Control::CoreUpdate:{
            bool app=spec.control==ui::Control::AppUpdate;
            id=app?appUpdateId:coreUpdateId;sub=app?ui::appVersion():wstring(model.coreVersionLabel());
            enabled=app?!appCheckProcess:(!updateProcess&&!netEdit&&model.serviceReady);
            caption=(app?bool(appCheckProcess):bool(updateProcess))?tr(L"检查中…",L"Checking…"):tr(L"检查更新",L"Check updates");break;}
        case ui::Control::Drive:
            id=driveId;sub=tr(L"本机共享与 WebDAV 地址",L"Local shares and WebDAV address");caption=tr(L"管理",L"Manage");break;
        case ui::Control::Shortcut:
            id=recordId;keyBounds=action;bad=invalid;
            sub=shortcutHint.empty()?keyLabel(code):shortcutHint;
            if(editing&&shortcutHint.empty())sub=tr(L"按组合键，Enter 保存；Esc 取消。",L"Press keys; Enter saves, Esc cancels.");
            caption=editing?tr(L"保存",L"Save"):ui::setKey.get();enabled=!editing||!invalid;break;
        default:return;
        }
        rowIcon(spec.control,y,spec.height,enabled);
        text(label,{labelX,y+4,end,y+27},c.ink,Medium);
        text(sub,{labelX,y+26,end,y+48},bad?c.bad:c.muted,Small);
        button(id,action,caption,primary,enabled,false,Small,id==accountId&&model.signedIn);
        if(enabled)hits.back().label=wstring(label)+L" · "+sub+L" · "+caption;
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
