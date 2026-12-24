// Default test uses private named events. Shell/Start inspection is explicitly dedicated-machine only.
#include "../../../desktop/windows/start-pin.cpp"
#include <cstdio>
#include <set>
static BOOL CALLBACK addFolder(HWND h,LPARAM param){
    wchar_t cls[80]{};GetClassNameW(h,cls,80);
    if(!wcscmp(cls,L"CabinetWClass")||!wcscmp(cls,L"ExploreWClass"))
        reinterpret_cast<std::set<HWND>*>(param)->insert(h);
    return TRUE;
}
static std::set<HWND> folders(){
    std::set<HWND> out;EnumWindows(addFolder,reinterpret_cast<LPARAM>(&out));return out;
}
static int signals(){
    GUID g{};if(FAILED(CoCreateGuid(&g)))return 1;wchar_t id[40]{};
    if(!StringFromGUID2(g,id,40))return 1;
    tn::Handle yes(CreateEventW(nullptr,TRUE,FALSE,tn::signalName(id,true).c_str()));
    tn::Handle no(CreateEventW(nullptr,TRUE,FALSE,tn::signalName(id,false).c_str()));
    if(!yes||!no)return 1;
    tn::signalPin(id,false);
    if(WaitForSingleObject(no,200)!=WAIT_OBJECT_0||WaitForSingleObject(yes,0)!=WAIT_TIMEOUT)return 1;
    ResetEvent(no);tn::signalPin(id,true);
    if(WaitForSingleObject(yes,200)!=WAIT_OBJECT_0||WaitForSingleObject(no,0)!=WAIT_TIMEOUT)return 1;
    std::puts("PASS: distinct confirmed/unconfirmed return signals; no Start layout changes");
    return 0;
}
int wmain(int argc,wchar_t** argv){
    if(argc==2 && !wcscmp(argv[1],L"--signals"))return signals();
    if(argc!=4 || wcscmp(argv[1],L"--dedicated-test-machine") || FAILED(OleInitialize(nullptr))){
        std::puts("Usage: start-pin-menu-test --signals | --dedicated-test-machine --unindexed <empty fixture directory> | --dedicated-test-machine <shortcut> <target.exe>");
        return 2;
    }
    ++argv;
    tn::Finally close{[]{OleUninitialize();}};
    try {
        if(!wcscmp(argv[1],L"--unindexed")){
            wchar_t self[32768]{};if(!GetModuleFileNameW(nullptr,self,32768))return 2;
            auto link=std::wstring(argv[2])+L"\\TailNova.lnk";
            if(GetFileAttributesW(link.c_str())!=INVALID_FILE_ATTRIBUTES)return 2;
            tn::ComPtr<IShellLinkW> l;
            tn::check(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&l)));
            tn::check(l->SetPath(self));tn::ComPtr<IPersistFile> f;tn::check(l.As(&f));
            tn::check(f->Save(link.c_str(),TRUE));
            tn::Finally remove{[&]{DeleteFileW(link.c_str());}};
            // This test executable is not the registered TailNova. The .lnk
            // exists, but its Start entry cannot yet be resolved: full first-run path.
            if(!tn::trustedLink(link,self)||!tn::programEntry(self).empty())return 1;
            auto before=folders();
            if(tn::requestPin(link,self))return 1;
            Sleep(400);
            if(before!=folders())return 1;
            std::puts("PASS: unindexed fresh shortcut returned unconfirmed, no Explorer folder opened");return 0;
        }
        if(!tn::trustedLink(argv[1],argv[2]))return 1;
        auto registered=tn::programEntry(argv[2]);
        if(!registered.empty()){
            tn::ShellMenu app;app.read(registered);
            std::printf("Start-registered item resolved; pin state=%d\n",int(app.state));
        }
        tn::ShellMenu m;m.read(argv[1]);
        if(m.state==tn::PinState::Missing){std::puts("Windows did not expose a Start verb here");return 3;}
        std::puts(m.state==tn::PinState::Available?"PASS: native Shell provides a user-selectable Pin to Start command":"PASS: Shell recognizes an existing pin");
        return 0;
    }catch(...){return 1;}
}
