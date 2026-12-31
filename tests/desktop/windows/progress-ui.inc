// SPDX-License-Identifier: BSD-3-Clause
void verifyProgressWindow(){
    ProgressWindow progress;
    Payload item;item.paths={L"安装包.apk",L"照片.zip"};
    auto task=progress.add(item);task->preparing();task->target(L"Pixel 9 Pro");
    task->file(1,L"安装包.apk",128*1024*1024);
    auto now=SendProgress::Clock::now();
    task->bytes(1,40*1024*1024,128*1024*1024,false,now-std::chrono::seconds(1));
    task->bytes(1,48*1024*1024,128*1024*1024,false,now);
    progress.toggle();require(progress.visible());
    progress.toggle();require(!progress.visible()&&task->snapshot().phase==SendPhase::Sending);
    progress.toggle();require(progress.visible());
    auto w=progress.view->hwnd;
    require((GetWindowLongPtrW(w,GWL_STYLE)&WS_POPUP)&&(GetWindowLongPtrW(w,GWL_EXSTYLE)&WS_EX_TOPMOST));
    require(task->snapshot().speed==8*1024*1024);
    RedrawWindow(w,nullptr,nullptr,RDW_INVALIDATE|RDW_UPDATENOW|RDW_ALLCHILDREN);
    SendMessageW(progress.view->dismiss,WM_KEYDOWN,VK_ESCAPE,0);require(!progress.visible()&&task->snapshot().phase==SendPhase::Sending);
    progress.toggle();require(progress.visible()&&task->snapshot().fraction()==0.375);
    auto cancel=progress.view->buttons.at(task->snapshot().id);
    SendMessageW(cancel,BM_CLICK,0,0);require(task->snapshot().phase==SendPhase::Cancelling);
    task->fail({});progress.view->update(false);
    require(task->snapshot().phase==SendPhase::Cancelled&&progress.view->buttons.empty());
    SendMessageW(w,WM_CLOSE,0,0);
}
