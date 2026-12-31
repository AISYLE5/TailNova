// SPDX-License-Identifier: BSD-3-Clause
#define require(test) do{if(!(test)){std::fprintf(stderr,"Taildrive fixture failed at line %d: %s\n",__LINE__,#test);::tn::require(false);}}while(0)
void testTaildriveManager() {
    // Capability combinations are exercised through the shared DriveClient fixture.
    require(goodName(L"docs 2026") && !goodName(L"docs/file") && !goodName(L" wrong"));
    auto v=parseDriveShares(R"([{"name":"sets 2","path":"C:\\Data","who":"user"}])");
    require(v.size()==1&&v[0].name=="sets 2"&&v[0].path=="C:\\Data"&&v[0].who=="user");
    require(parseDriveShares("null").empty());
    require(receiverNotification(R"({"TailNovaStatusChanged":true,"OutgoingFiles":[]})").status);
    require(!receiverNotification(R"({"TailNovaStatusChanged":true,"OutgoingFiles":[]})").session);
    require(receiverNotification(R"({"TailNovaSessionChanged":true,"OutgoingFiles":[]})").session);
    require(receiverNotification(R"({"SessionID":"session","OutgoingFiles":[]})").session);
    require(!receiverNotification(R"({"OutgoingFiles":[],"State":null})").status);

    require(driveJsonString("C:\\資料")=="\"C:\\\\資料\"");
    wchar_t exe[32768];
    require(GetModuleFileNameW(nullptr, exe, 32768) > 0);
    wstring file = exe;
    file.resize(file.find_last_of(L"\\/") + 1);
    file += L"TailNova.exe";
    auto module = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
    require(module);
    Finally free{[&] { FreeLibrary(module); }};
    HWND fixtureHost=CreateWindowW(L"STATIC",L"Fixture",WS_OVERLAPPEDWINDOW,0,0,960,720,nullptr,nullptr,nullptr,nullptr);
    require(fixtureHost);Finally releaseHost{[&]{DestroyWindow(fixtureHost);}};ShowWindow(fixtureHost,SW_SHOWNOACTIVATE);
    State s;
    s.fixture = true;
    static wstring copiedWebdav;
    copiedWebdav.clear();
    s.copyText=[](HWND,const wstring& text){copiedWebdav=text;};
    s.resources = (HINSTANCE)module;
    HWND h = CreateDialogParamW(module, MAKEINTRESOURCEW(TD_DIALOG), fixtureHost, dialog, (LPARAM)&s);
    require(h);
    ShowWindow(h,SW_SHOWNOACTIVATE);
    Finally finish{[&] { DestroyWindow(h); }};
    HWND policy=GetDlgItem(h,TD_POLICY);
    require(GetDlgItem(h,TD_CONSOLE) && policy);
    auto childShown=[&](int id){return (GetWindowLongPtrW(GetDlgItem(h,id),GWL_STYLE)&WS_VISIBLE)!=0;};
    auto noGuide=[&]{require(!childShown(TD_POLICY)&&!childShown(TD_SETUP_NOTE)&&!childShown(TD_CONSOLE)&&!GetPropW(h,L"TailNova.SetupOnly"));};
    auto notice=[&]{wchar_t b[256]{};GetDlgItemTextW(h,TD_MESSAGE,b,256);return wstring(b);};
    // Exercise actual completion and layout messages without a live backend.
    noGuide();require(childShown(TD_MESSAGE)&&!childShown(TD_SHARE)&&notice()==ui::share::checking.get());
    UINT_PTR testToken=1000;
    auto complete=[&](bool known,bool publish,bool access){
        s.job=std::make_shared<Result>();s.job->token=++testToken;s.job->reading=true;s.job->capsKnown=known;
        s.job->share=publish;s.job->access=access;s.job->listed=known&&publish;s.job->done=true;
        SendMessageW(h,TN_DRIVE_DONE,s.job->token-1,0);require(bool(s.job));
        SendMessageW(h,TN_DRIVE_DONE,s.job->token,0);require(!s.job);
    };
    complete(true,true,true);noGuide();require(childShown(TD_SHARE));
    for(int pass=0;pass<3;++pass){
        SendMessageW(h,WM_SIZE,0,0);noGuide();complete(true,true,true);noGuide();
    }
    complete(false,false,false);noGuide();require(childShown(TD_MESSAGE)&&!childShown(TD_SHARE)&&notice()==ui::share::permissionsUnknown.get());
    complete(true,false,false);require(childShown(TD_POLICY)&&childShown(TD_CONSOLE)&&GetPropW(h,L"TailNova.SetupOnly"));
    ValidateRect(h,nullptr);layout(h,s);RECT dirty{};require(!GetUpdateRect(h,&dirty,FALSE));
    complete(true,true,true);noGuide();require(childShown(TD_SHARE));
    wchar_t txt[4096]{},cls[32]{};GetWindowTextW(policy,txt,4096);GetClassNameW(policy,cls,32);
    auto style=GetWindowLongPtrW(policy,GWL_STYLE);
    require(isPolicyRich(policy) && (style&ES_READONLY) && (style&ES_MULTILINE) &&
            (style&WS_TABSTOP));
    auto canon=[](wstring v){v.erase(std::remove(v.begin(),v.end(),L'\r'),v.end());return v;};
    require(canon(policyText())==canon(txt));
    s.capsKnown=true;s.mayShare=s.mayAccess=false;layout(h,s);
    for (int id : {TD_SHARE, TD_COPY_WEBDAV}) {
        SendMessageW(h, WM_COMMAND, id, 0);
        wchar_t text[256]{};
        GetDlgItemTextW(h, TD_MESSAGE, text, 256);
        require(wstring(text) == denied(id == TD_SHARE) && !s.job && copiedWebdav.empty());
    }
    s.capsKnown=s.mayShare=s.mayAccess=true;layout(h,s);
    require(GetDlgItem(h, TD_SHARE) && GetDlgItem(h, TD_COPY_WEBDAV) && GetDlgItem(h, TD_LIST) && s.size.cx > 0);
    require(!childShown(TD_NAME) && !IsWindowEnabled(GetDlgItem(h, TD_REMOVE)));
    require(guessName(L"D:\\OTHER\\BT") == L"bt" && guessName(L"C:\\中文").empty());
    require(!childShown(TD_TITLE)&&s.addressSlot.bottom<=s.card.top);
    run(h,s,TD_REFRESH);
    require(s.job&&IsWindowEnabled(GetDlgItem(h,TD_SHARE)));
    s.job.reset();
    // Inline add is the original page, with address and list retained.
    s.scope="42:fixture";s.session=string(32,'a');s.fixtureFolder=L"D:\\OTHER\\BT";
    SendMessageW(h,WM_COMMAND,TD_SHARE,0);
    require(s.draft&&s.draft->action==TD_SHARE&&childShown(TD_NAME)&&childShown(TD_WEBDAV_URL));
    require(GetParent(GetDlgItem(h,TD_NAME))==h&&!s.job&&!GetPropW(h,L"TailNova.FormMin"));
    require(IsWindowEnabled(GetDlgItem(h,TD_COPY_WEBDAV)));
    SendMessageW(h,WM_COMMAND,TD_COPY_WEBDAV,0);
    require(copiedWebdav==ui::share::webdavAddress&&s.draft&&!s.job);
    wchar_t value[130]{};GetDlgItemTextW(h,TD_NAME,value,130);require(wstring(value)==L"bt");
    require(!childShown(TD_EDITOR_HINT));
    SetDlgItemTextW(h,TD_NAME,L"D:\\OTHER\\BT");
    SendMessageW(h,WM_COMMAND,TD_CONFIRM_EDIT,0);require(s.draft&&!s.job&&childShown(TD_EDITOR_HINT));
    SendMessageW(GetDlgItem(h,TD_NAME),WM_KEYDOWN,VK_ESCAPE,0);require(!s.draft&&!s.job&&!childShown(TD_NAME));
    SendMessageW(h,WM_COMMAND,TD_SHARE,0);SetDlgItemTextW(h,TD_NAME,L"sample");
    s.session=string(32,'b');SendMessageW(h,WM_COMMAND,TD_CONFIRM_EDIT,0);require(!s.draft&&!s.job);
    s.scope="42:fixture";SendMessageW(h,WM_COMMAND,TD_SHARE,0);SetDlgItemTextW(h,TD_NAME,L"sample");
    SendMessageW(GetDlgItem(h,TD_NAME),WM_KEYDOWN,VK_RETURN,0);
    require(!s.draft&&s.job&&s.fixtureAction==TD_SHARE&&s.fixtureName==L"sample"&&s.fixturePath==L"D:\\OTHER\\BT");
    s.job.reset();busy(h,false);
    SendMessageW(h,TN_DRIVE_FIXTURE_ROWS,TRUE,0);SendMessageW(h,TN_DRIVE_FIXTURE_EDIT,2,0);
    require(s.draft&&s.draft->action==TD_RENAME&&childShown(TD_LIST)&&childShown(TD_WEBDAV_URL)&&childShown(TD_NAME));
    require(!childShown(TD_EDITOR_HINT));
    RECT saveBox{};GetWindowRect(GetDlgItem(h,TD_CONFIRM_EDIT),&saveBox);MapWindowPoints(nullptr,h,(POINT*)&saveBox,2);
    if(saveBox.left>=s.nameSlot.right)require(saveBox.top==s.nameSlot.top&&saveBox.bottom==s.nameSlot.bottom);
    SetDlgItemTextW(h,TD_NAME,L"renamed");SendMessageW(h,WM_COMMAND,TD_CONFIRM_EDIT,0);
    require(!s.draft&&s.job&&s.fixtureAction==TD_RENAME&&s.fixtureOld==s.shares[0].name&&s.fixtureRow==s.shares[0].line&&s.fixtureName==L"renamed");
    s.job.reset();busy(h,false);SendMessageW(h,TN_DRIVE_FIXTURE_ROWS,FALSE,0);
    s.capsKnown=s.mayShare=s.mayAccess=true;layout(h,s);
    auto visible=[&](int id){return (GetWindowLongPtrW(GetDlgItem(h,id),GWL_STYLE)&WS_VISIBLE)!=0;};
    require(visible(TD_COPY_WEBDAV)&&visible(TD_WEBDAV_URL)&&visible(TD_SHARE)&&(visible(TD_EMPTY)||visible(TD_LIST)));
    HWND address=GetDlgItem(h,TD_WEBDAV_URL);
    require((GetWindowLongPtrW(address,GWL_STYLE)&(ES_READONLY|WS_TABSTOP))==(ES_READONLY|WS_TABSTOP));
    wchar_t url[80]{};GetWindowTextW(address,url,80);require(wstring(url)==L"http://100.100.100.100:8080/");
    SendMessageW(address,WM_CHAR,L'x',0);GetWindowTextW(address,url,80);require(wstring(url)==ui::share::webdavAddress);
    SendMessageW(h,WM_COMMAND,TD_COPY_WEBDAV,0);
    require(copiedWebdav==ui::share::webdavAddress&&!s.job&&notice()==ui::share::webdavCopied.get());
    // Only explicit confirmation may dispatch a stop for the captured record.
    SendMessageW(h,TN_DRIVE_FIXTURE_ROWS,TRUE,0);
    HWND rows=GetDlgItem(h,TD_LIST);SendMessageW(rows,LB_SETCURSEL,0,0);
    RECT item{};require(SendMessageW(rows,LB_GETITEMRECT,0,(LPARAM)&item)!=LB_ERR);
    int rowDpi=GetDpiForWindow(rows);auto dip=[&](int n){return float(n)*96/rowDpi;};
    auto stopAction=DriveSurface::stopBox(dip(item.right-item.left),dip(item.bottom-item.top));
    int sx=item.left+int((stopAction.left+stopAction.right)*rowDpi/192),sy=item.top+int((stopAction.top+stopAction.bottom)*rowDpi/192);
    require(folderActionAt(rows,{sx,sy},0)==TD_REMOVE);
    ValidateRect(rows,nullptr);
    SendMessageW(rows,WM_MOUSEMOVE,0,MAKELPARAM(sx,sy));
    require(GetUpdateRect(rows,&dirty,FALSE)&&dirty.bottom<=item.bottom);
    SendMessageW(rows,WM_MOUSELEAVE,0,0);
    // Releasing over the stop action without its matching press must not
    // remove anything, and dragging there from the name lane must not either.
    SendMessageW(rows,WM_LBUTTONUP,0,MAKELPARAM(sx,sy));require(!s.job);
    SendMessageW(rows,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(item.left+10,item.top+10));
    SendMessageW(rows,WM_LBUTTONUP,0,MAKELPARAM(sx,sy));require(!s.job);
    SendMessageW(rows,LB_SETCURSEL,0,0);
    SendMessageW(rows,WM_KEYDOWN,VK_F2,0);require(s.draft&&s.draft->action==TD_RENAME&&!s.job);
    require(visible(TD_LIST)&&visible(TD_WEBDAV_URL)&&visible(TD_NAME));
    SendMessageW(GetDlgItem(h,TD_NAME),WM_KEYDOWN,VK_ESCAPE,0);
    require(!s.draft&&IsWindowEnabled(rows)&&!visible(TD_NAME));
    SendMessageW(rows,WM_KEYDOWN,VK_F2,0);
    SendMessageW(h,WM_COMMAND,IDCANCEL,0);
    RECT beforeStop=s.card;
    SendMessageW(rows,WM_KEYDOWN,VK_DELETE,0);require(s.draft&&s.draft->action==TD_REMOVE&&!s.job);
    require(EqualRect(&beforeStop,&s.card)&&!visible(TD_EDITOR_HINT)&&visible(TD_CONFIRM_EDIT));
    SendMessageW(h,WM_COMMAND,IDCANCEL,0);require(!s.draft&&!s.job);
    for(int row:{0,1}){
        require(SendMessageW(rows,LB_GETITEMRECT,row,(LPARAM)&item)!=LB_ERR);
        auto point=MAKELPARAM(sx,item.top+sy);
        SendMessageW(rows,WM_LBUTTONDOWN,MK_LBUTTON,point);
        SendMessageW(rows,WM_LBUTTONUP,0,point);
        require(s.draft&&s.draft->action==TD_REMOVE&&s.draft->identity==s.shares[row].line&&!s.job&&!childShown(TD_NAME));
        for(int id:{TD_LABEL,TD_PATH,TD_CANCEL_EDIT,TD_CONFIRM_EDIT}){
            HWND control=GetDlgItem(h,id);
            RECT box{};GetWindowRect(control,&box);
            POINT center{(box.left+box.right)/2,(box.top+box.bottom)/2};
            ScreenToClient(h,&center);
            require(PtInRect(&s.card,center));
            require(GetWindowTextLengthW(control)>0&&ChildWindowFromPointEx(h,center,CWP_SKIPINVISIBLE)==control);
        }
        SendMessageW(h,WM_COMMAND,TD_CANCEL_EDIT,0);require(!s.draft&&!s.job);
    }
    SendMessageW(h,WM_COMMAND,TD_REMOVE,0);require(s.draft&&!s.job);
    SendMessageW(h,WM_COMMAND,TD_CONFIRM_EDIT,0);
    require(s.job&&s.fixtureAction==TD_REMOVE&&s.fixtureOld==s.shares[1].name&&s.fixtureRow==s.shares[1].line);
    require(!s.draft&&!IsWindowEnabled(rows)&&!IsWindowEnabled(GetDlgItem(h,TD_SHARE)));
    auto pending=s.job;SendMessageW(h,WM_COMMAND,TD_REMOVE,0);require(s.job==pending);
    s.job.reset();busy(h,false);SendMessageW(h,TN_DRIVE_FIXTURE_ROWS,FALSE,0);
    s.mayAccess=false;layout(h,s);require(visible(TD_SHARE)&&!visible(TD_WEBDAV_URL)&&!visible(TD_COPY_WEBDAV));
    s.mayAccess=true;s.mayShare=false;layout(h,s);require(!visible(TD_SHARE)&&visible(TD_WEBDAV_URL)&&visible(TD_COPY_WEBDAV));
    s.mayShare=true;layout(h,s);
}
#undef require
