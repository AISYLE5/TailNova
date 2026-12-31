// SPDX-License-Identifier: BSD-3-Clause
// Request the registered app's own Pin to Start verb as the interactive user.
// Never navigate Explorer, manipulate the Start layout, or bypass a refusal.
#include "native.hpp"
#include <exdisp.h>
#include <shldisp.h>
#include <shlguid.h>
#include <servprov.h>
#include <sddl.h>
#include <propkey.h>
#undef ShellExecute // shldisp COM method, not the shellapi A/W macro

namespace tn { namespace {
bool elevated(){
    HANDLE raw=nullptr;require(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&raw));
    Handle token(raw);TOKEN_ELEVATION value{};DWORD count=0;
    require(GetTokenInformation(token,TokenElevation,&value,sizeof value,&count));return value.TokenIsElevated!=0;
}
struct Variant:VARIANT {Variant(){VariantInit(this);}~Variant(){VariantClear(this);}
    void text(const wchar_t* t){vt=VT_BSTR;bstrVal=SysAllocString(t);require(bstrVal!=nullptr);}
};
// Ask the already-running desktop Explorer to start the UI as the *interactive*
// user, including when different administrator credentials were used for setup.
void launchAsDesktop(const wstring& exe,const wstring& command){
    ComPtr<IShellWindows> shells;
    check(CoCreateInstance(CLSID_ShellWindows,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&shells)));
    Variant loc,empty;loc.vt=VT_I4;loc.lVal=CSIDL_DESKTOP;
    long hwnd=0;ComPtr<IDispatch> desk;
    check(shells->FindWindowSW(&loc,&empty,SWC_DESKTOP,&hwnd,SWFO_NEEDDISPATCH,&desk));require(desk.Get()!=nullptr);
    ComPtr<IServiceProvider> provider;check(desk.As(&provider));
    ComPtr<IShellBrowser> browser;check(provider->QueryService(SID_STopLevelBrowser,IID_PPV_ARGS(&browser)));
    ComPtr<IShellView> view;check(browser->QueryActiveShellView(&view));
    ComPtr<IDispatch> bg;check(view->GetItemObject(SVGIO_BACKGROUND,IID_PPV_ARGS(&bg)));
    ComPtr<IShellFolderViewDual> folder;check(bg.As(&folder));
    ComPtr<IDispatch> app;check(folder->get_Application(&app));ComPtr<IShellDispatch2> shell;check(app.As(&shell));
    Variant ex,args;ex.text(exe.c_str());args.text(command.c_str());
    check(shell->ShellExecute(ex.bstrVal,args,empty,empty,empty));
}
bool trustedLink(const wstring& link,const wstring& exe){
    ComPtr<IShellLinkW> l;check(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&l)));
    ComPtr<IPersistFile> f;check(l.As(&f));check(f->Load(link.c_str(),STGM_READ));
    wchar_t dst[32768]{},args[32768]{};check(l->GetPath(dst,32768,nullptr,SLGP_RAWPATH));check(l->GetArguments(args,32768));
    return !*args && !_wcsicmp(dst,exe.c_str());
}
enum class PinState { Missing,Available,Pinned };
struct ShellMenu{
    ComPtr<IContextMenu> ctx;HMENU menu=nullptr;wstring pinVerb;PinState state=PinState::Missing;
    ~ShellMenu(){if(menu)DestroyMenu(menu);}
    void read(const wstring& path){
        ComPtr<IShellItem> it;check(SHCreateItemFromParsingName(path.c_str(),nullptr,IID_PPV_ARGS(&it)));
        check(it->BindToHandler(nullptr,BHID_SFUIObject,IID_PPV_ARGS(&ctx)));menu=CreatePopupMenu();require(menu!=nullptr);
        check(ctx->QueryContextMenu(menu,0,1,0x7fff,CMF_NORMAL));
        for(int i=0;i<GetMenuItemCount(menu);i++){
            auto item=GetMenuItemID(menu,i);if(item==0||item==UINT(-1))continue;
            if(GetMenuState(menu,item,MF_BYCOMMAND)&(MF_DISABLED|MF_GRAYED))continue;
            wchar_t verb[128]{},label[256]{};ctx->GetCommandString(item-1,GCS_VERBW,nullptr,reinterpret_cast<char*>(verb),128);
            GetMenuStringW(menu,item,label,256,MF_BYCOMMAND);wstring text(label);text.erase(std::remove(text.begin(),text.end(),L'&'),text.end());
            // Canonical names work independently of Windows display language.
            // Some Shell extensions provide only a display label: limit the
            // fallback to unambiguous strings in the two supported UI languages.
            if(!_wcsicmp(verb,L"unpinfromstart")||!_wcsicmp(verb,L"unpinfromstartscreen")||
               !_wcsicmp(text.c_str(),L"Unpin from Start")||(text.find(L"开始")!=wstring::npos&&text.find(L"取消固定")!=wstring::npos)){
                state=PinState::Pinned;return;
            }
            if(!_wcsicmp(verb,L"pintostartscreen")||!_wcsicmp(verb,L"pintostartmenu")||
               !_wcsicmp(text.c_str(),L"Pin to Start")||(text.rfind(L"固定到",0)==0&&text.find(L"开始")!=wstring::npos)){
                state=PinState::Available;
                // Never execute a default or text-only command. Only a positive,
                // enabled canonical Pin to Start verb can be invoked.
                if(!_wcsicmp(verb,L"pintostartscreen") || !_wcsicmp(verb,L"pintostartmenu"))pinVerb=verb;
            }
        }
    }
};
wstring programEntry(const wstring& exe) {
    // Resolve the actual Start/All apps item, not an arbitrary loose shortcut.
    wchar_t folderId[40]{};require(StringFromGUID2(FOLDERID_ProgramFilesX64,folderId,40));
    auto name=wstring(L"shell:AppsFolder\\")+folderId+L"\\TailNova\\TailNova.exe";
    ComPtr<IShellItem2> it;
    if(FAILED(SHCreateItemFromParsingName(name.c_str(),nullptr,IID_PPV_ARGS(&it))))return {};
    wchar_t* target=nullptr;
    if(FAILED(it->GetString(PKEY_Link_TargetParsingPath,&target))||!target)return {};
    Finally release{[&]{CoTaskMemFree(target);}};
    return !_wcsicmp(target,exe.c_str())?name:L"";
}
bool pinnedAt(const wstring& name){
    try{ShellMenu m;m.read(name);return m.state==PinState::Pinned;}catch(...){return false;}
}
bool requestPin(const wstring& link,const wstring& exe){
    require(trustedLink(link,exe));
    SHChangeNotify(SHCNE_UPDATEITEM,SHCNF_PATHW|SHCNF_FLUSHNOWAIT,link.c_str(),nullptr);
    // The All apps entry may lag behind the .lnk on a clean install. Do not
    // open Programs or treat the physical link as a replacement for Start.
    wstring app;
    for(int i=0;i<8;++i){app=programEntry(exe);if(!app.empty())break;if(i!=7)Sleep(200);}
    if(app.empty())return false;
    ShellMenu m;m.read(app);
    if(m.state==PinState::Pinned)return true;
    if(m.state!=PinState::Available || m.pinVerb.empty())return false;
    CMINVOKECOMMANDINFOEX cmd{};cmd.cbSize=sizeof cmd;
    cmd.fMask=CMIC_MASK_UNICODE|CMIC_MASK_FLAG_NO_UI;
    const std::string ascii(m.pinVerb.begin(),m.pinVerb.end()); // exact allow-listed ASCII verb
    cmd.lpVerb=ascii.c_str();cmd.lpVerbW=m.pinVerb.c_str();
    cmd.nShow=SW_SHOWNORMAL;
    if(FAILED(m.ctx->InvokeCommand(reinterpret_cast<CMINVOKECOMMANDINFO*>(&cmd))))return false;
    for(int i=0;i<10;++i){if(pinnedAt(app))return true;if(i!=9)Sleep(150);}
    return false; // an accepted request alone is not proof of a home pin
}
wstring signalName(const wstring& token,bool yes){
    GUID guid{};require(token.size()==38 && SUCCEEDED(CLSIDFromString(token.c_str(),&guid)));
    wchar_t canonical[40]{};require(StringFromGUID2(guid,canonical,40) && !_wcsicmp(token.c_str(),canonical));
    return wstring(L"Local\\TailNova.Setup.Pin.")+canonical+(yes?L".Yes":L".No");
}
// The administrator process does not inspect the administrator's pins. It waits
// for one bounded, status-only signal from the same-session desktop helper.
// No registry, temporary status file, commands, paths or credentials cross here.
bool brokerPin(const wstring& exe){
    GUID guid{};check(CoCreateGuid(&guid));wchar_t token[40]{};require(StringFromGUID2(guid,token,40));
    PSECURITY_DESCRIPTOR sd=nullptr;
    require(ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x00000002;;;IU)S:(ML;;NW;;;ME)",SDDL_REVISION_1,&sd,nullptr));
    Finally freeSd{[&]{LocalFree(sd);}};SECURITY_ATTRIBUTES sa{sizeof(sa),sd,FALSE};
    Handle yes(CreateEventW(&sa,TRUE,FALSE,signalName(token,true).c_str()));require(yes&&GetLastError()!=ERROR_ALREADY_EXISTS);
    Handle no(CreateEventW(&sa,TRUE,FALSE,signalName(token,false).c_str()));require(no&&GetLastError()!=ERROR_ALREADY_EXISTS);
    launchAsDesktop(exe,wstring(L"--desktop-pin ")+token);
    HANDLE events[]={yes,no};return WaitForMultipleObjects(2,events,FALSE,10000)==WAIT_OBJECT_0;
}
void signalPin(const wstring& token,bool pinned){
    Handle event(OpenEventW(EVENT_MODIFY_STATE,FALSE,signalName(token,pinned).c_str()));
    if(event)SetEvent(event);
}
}
SetupNext afterSetup(bool broker,SetupAction action,const wstring& token){
    try{
        auto exe=known(FOLDERID_ProgramFiles)+L"\\TailNova\\TailNova.exe";
        if(elevated()){
            require(broker); // never open an elevated receiver or edit the admin's layout
            if(action==SetupAction::Pin)return brokerPin(exe)?SetupNext::Done:SetupNext::Failed;
            launchAsDesktop(exe,L"--desktop-open");
            return SetupNext::Done;
        }
        if(action==SetupAction::Open)return SetupNext::OpenApp;
        auto link=known(FOLDERID_CommonPrograms)+L"\\TailNova.lnk";
        if(!token.empty())signalName(token,false); // reject malformed calls before acting
        bool pinned=requestPin(link,exe);
        if(!token.empty())signalPin(token,pinned);
        return pinned?SetupNext::Done:SetupNext::Failed;
    }catch(...){
        if(action==SetupAction::Pin&&!token.empty()){try{signalPin(token,false);}catch(...){}}
        return SetupNext::Failed;
    }
}
} // namespace tn
