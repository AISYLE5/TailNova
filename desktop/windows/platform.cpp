// SPDX-License-Identifier: BSD-3-Clause
#include "../common/ui.hpp"
#include "../common/files.hpp"
#include <iphlpapi.h>

namespace tn {
wstring cli() { return known(FOLDERID_ProgramFiles)+L"\\TailNova\\core\\tailscale.exe"; }
Adapter tailAdapter() {
    const wchar_t* adapter=L"TailNova";
    ULONG size=16384;
    vector<BYTE> storage(size);
    auto flags=GAA_FLAG_SKIP_ANYCAST|GAA_FLAG_SKIP_MULTICAST|GAA_FLAG_SKIP_DNS_SERVER;
    for (;;) {
        auto list=reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
        auto result=GetAdaptersAddresses(AF_INET,flags,nullptr,list,&size);
        if (result==ERROR_BUFFER_OVERFLOW) { storage.resize(size); continue; }
        if (result!=NO_ERROR) return {};
        for (auto a=list;a;a=a->Next) {
            if (!a->IfIndex || a->OperStatus!=IfOperStatusUp || !a->FriendlyName ||
                _wcsicmp(a->FriendlyName,adapter)) continue;
            for (auto p=a->FirstUnicastAddress;p;p=p->Next) {
                auto addr=reinterpret_cast<sockaddr_in*>(p->Address.lpSockaddr);
                if (addr->sin_family!=AF_INET || !tailnetAddress(ntohl(addr->sin_addr.s_addr))) continue;
                char ip[INET_ADDRSTRLEN];
                if (InetNtopA(AF_INET,&addr->sin_addr,ip,sizeof ip)) return {ip,a->IfIndex};
            }
        }
        return {};
    }
}

wstring executablePath() {
    wstring path(32768,0);
    auto n=GetModuleFileNameW(nullptr,path.data(),path.size());
    require(n && n<path.size()); path.resize(n); return path;
}

namespace {
constexpr auto settings=L"Software\\TailNova\\Clipboard";
constexpr auto runPath=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr auto runName=L"TailNova Clipboard";
constexpr auto hotName=L"sendHotKey";
constexpr auto selectedPeerName=L"selectedPeers";
constexpr auto sendModeName=L"sendMode";
wstring receiverCommand() { return L"\""+executablePath()+L"\" --receive"; }
wstring readString(LPCWSTR path,LPCWSTR name) {
    wstring buf(32768,0);
    DWORD size=buf.size()*2;
    if (RegGetValueW(HKEY_CURRENT_USER,path,name,RRF_RT_REG_SZ,nullptr,buf.data(),&size)) return {};
    buf.resize(wcslen(buf.data()));
    return buf;
}
void writeString(LPCWSTR path,LPCWSTR name,const wstring& value) {
    require(RegSetKeyValueW(HKEY_CURRENT_USER,path,name,REG_SZ,value.c_str(),(value.size()+1)*2)==ERROR_SUCCESS);
}
} // namespace

void stopReceiver() {
    Handle stop(OpenEventW(EVENT_MODIFY_STATE,FALSE,stopName));
    if (!stop) return;
    require(SetEvent(stop));
    if(auto receiver=FindWindowExW(HWND_MESSAGE,nullptr,L"TailNova.Receiver",shortcutName))
        PostMessageW(receiver,setupQuitMessage,0,0);
    stop.close();
    for (int i=0;i<100;++i) {
        Handle active(OpenMutexW(SYNCHRONIZE,FALSE,guardName));
        Handle other(OpenEventW(SYNCHRONIZE,FALSE,stopName));
        if (!active && !other) return;
        active.close();
        other.close();
        Sleep(50);
    }
    throw Error{tr(L"旧接收器尚未退出，请稍后重试。",L"Previous receiver is still stopping. Try again shortly.")};
}

namespace {
void writeSelection(HKEY root,const wchar_t* path,const PeerKeys& keys,const wchar_t* name=selectedPeerName){
    auto value=wide(serializePeerKeys(keys));
    require(RegSetKeyValueW(root,path,name,REG_SZ,value.c_str(),(value.size()+1)*sizeof(wchar_t))==ERROR_SUCCESS);
}
PeerKeys readSelection(HKEY root,const wchar_t* path,const wchar_t* name=selectedPeerName){
    wchar_t buf[32768]{};
    DWORD size=sizeof buf;
    if(RegGetValueW(root,path,name,RRF_RT_REG_SZ,nullptr,buf,&size)!=ERROR_SUCCESS)return {};
    try{return parsePeerKeys(utf8(buf));}catch(...){return {};}
}
SendMode readSendMode(HKEY root,const wchar_t* path){
    wchar_t value[24]{};DWORD size=sizeof value;
    if(RegGetValueW(root,path,sendModeName,RRF_RT_REG_SZ,nullptr,value,&size)==ERROR_SUCCESS&&
        !wcscmp(value,L"checked"))return SendMode::Checked;
    return SendMode::ChooseEachTime;
}
void writeSendMode(HKEY root,const wchar_t* path,SendMode mode){
    const auto value=mode==SendMode::Checked?L"checked":L"choose";
    require(RegSetKeyValueW(root,path,sendModeName,REG_SZ,value,DWORD((wcslen(value)+1)*sizeof(wchar_t)))==ERROR_SUCCESS);
}
}
PeerKeys selectedPeers(const string& identity){
    if(!validPeerKey(identity))return {};
    auto name=L"selectedPeers."+wide(identity);return readSelection(HKEY_CURRENT_USER,settings,name.c_str());
}
void setSelectedPeers(const string& identity,const PeerKeys& keys) {
    require(validPeerKey(identity));auto name=L"selectedPeers."+wide(identity);writeSelection(HKEY_CURRENT_USER,settings,keys,name.c_str());
}
SendMode sendMode(){return readSendMode(HKEY_CURRENT_USER,settings);}
void setSendMode(SendMode mode){writeSendMode(HKEY_CURRENT_USER,settings,mode);}
#ifdef TN_RESIZE_TEST
void verifyPeerSelectionStorage(){
    auto path=L"Software\\TailNovaInstallerTests\\selection-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    HKEY key{};DWORD disposition=0;
    require(RegCreateKeyExW(HKEY_CURRENT_USER,path.c_str(),0,nullptr,0,KEY_READ|KEY_WRITE,nullptr,&key,&disposition)==ERROR_SUCCESS&&disposition==REG_CREATED_NEW_KEY);
    RegCloseKey(key);
    Finally clean{[&]{RegDeleteTreeW(HKEY_CURRENT_USER,path.c_str());}};
    auto put=[&](const wchar_t* name,const wchar_t* value){require(RegSetKeyValueW(HKEY_CURRENT_USER,path.c_str(),name,REG_SZ,value,DWORD((wcslen(value)+1)*sizeof(wchar_t)))==ERROR_SUCCESS);};
    require(readSelection(HKEY_CURRENT_USER,path.c_str()).empty());
    writeSelection(HKEY_CURRENT_USER,path.c_str(),{"42:one","42:two"});
    const PeerKeys remembered={"42:one","42:two"};
    require(readSelection(HKEY_CURRENT_USER,path.c_str())==remembered);
    require(readSendMode(HKEY_CURRENT_USER,path.c_str())==SendMode::ChooseEachTime);
    writeSendMode(HKEY_CURRENT_USER,path.c_str(),SendMode::Checked);
    require(readSendMode(HKEY_CURRENT_USER,path.c_str())==SendMode::Checked);
    require(readSelection(HKEY_CURRENT_USER,path.c_str())==remembered);
    writeSendMode(HKEY_CURRENT_USER,path.c_str(),SendMode::ChooseEachTime);
    require(readSendMode(HKEY_CURRENT_USER,path.c_str())==SendMode::ChooseEachTime);
    require(readSelection(HKEY_CURRENT_USER,path.c_str())==remembered);
    put(sendModeName,L"invalid");
    require(readSendMode(HKEY_CURRENT_USER,path.c_str())==SendMode::ChooseEachTime);
    const auto accountA=L"selectedPeers.42:self",accountB=L"selectedPeers.43:self";
    writeSelection(HKEY_CURRENT_USER,path.c_str(),remembered,accountA);
    require(readSelection(HKEY_CURRENT_USER,path.c_str(),accountB).empty());
    writeSelection(HKEY_CURRENT_USER,path.c_str(),{"43:other"},accountB);
    require(readSelection(HKEY_CURRENT_USER,path.c_str(),accountA)==remembered);
    writeSelection(HKEY_CURRENT_USER,path.c_str(),{},accountA);
    require(readSelection(HKEY_CURRENT_USER,path.c_str(),accountA).empty());
    require(readSelection(HKEY_CURRENT_USER,path.c_str(),accountB)==PeerKeys{"43:other"});
    writeSelection(HKEY_CURRENT_USER,path.c_str(),{});
    require(readSelection(HKEY_CURRENT_USER,path.c_str()).empty());
}
#endif
DWORD hotkey() {
    DWORD key=0,size=sizeof key;
    auto result=RegGetValueW(HKEY_CURRENT_USER,settings,hotName,RRF_RT_REG_DWORD,nullptr,&key,&size);
    if (result==ERROR_FILE_NOT_FOUND || result==ERROR_PATH_NOT_FOUND) return defaultKey;
    return !result && validKey(key)?key:0;
}
bool saveKey(DWORD code) {
    if (!validKey(code)) return false;
    DWORD old=hotkey();
    auto window=FindWindowExW(HWND_MESSAGE,nullptr,L"TailNova.Receiver",shortcutName);
    if (!window && code) {
        if (!RegisterHotKey(nullptr,93,LOWORD(code)|MOD_NOREPEAT,HIWORD(code))) return false;
        UnregisterHotKey(nullptr,93);
    }
    if (RegSetKeyValueW(HKEY_CURRENT_USER,settings,hotName,REG_DWORD,&code,sizeof code)) return false;
    DWORD_PTR result=0;
    if (!window || (SendMessageTimeoutW(window,WM_APP+1,0,0,SMTO_ABORTIFHUNG,1000,&result) && result)) return true;
    RegSetKeyValueW(HKEY_CURRENT_USER,settings,hotName,REG_DWORD,&old,sizeof old);
    PostMessageW(window,WM_APP+1,0,0);
    return false;
}
string receiveDir() {
    auto value=readString(settings,L"receiveDir");
    return value.empty()?utf8(known(FOLDERID_Downloads)+L"\\TailNova"):utf8(value);
}
bool autostartEnabled() {
    return !_wcsicmp(readString(runPath,runName).c_str(),receiverCommand().c_str());
}
static bool receiverRunning() {
    return FindWindowExW(HWND_MESSAGE,nullptr,L"TailNova.Receiver",shortcutName)!=nullptr;
}
static void startReceiver() {
    auto cmd=receiverCommand();
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    require(CreateProcessW(executablePath().c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi));
    Handle process(pi.hProcess),thread(pi.hThread);
    // Concurrent launches share the receiver mutex. Wait for its winner, even
    // if the specific process we just launched has already exited normally.
    for (int i=0;i<200;++i) {
        if (receiverRunning()) return;
        DWORD code=0;
        if (GetExitCodeProcess(process,&code) && code!=STILL_ACTIVE && code!=0) break;
        Sleep(25);
    }
    throw Error{tr(L"后台接收器未能启动。",L"Background receiver did not start.")};
}
void ensureReceiver() {
    if (!receiverRunning()) startReceiver();
}
namespace {
wstring receiptDirectory(const string& identity){
    require(validPeerKey(identity));auto leaf=wide(identity);std::replace(leaf.begin(),leaf.end(),L':',L'_');
    return known(FOLDERID_LocalAppData)+L"\\TailNova\\inbox-"+leaf;
}
}
vector<std::pair<string,string>> pendingReceipts(const string& identity){
    auto dir=receiptDirectory(identity);WIN32_FIND_DATAW info{};
    auto search=FindFirstFileW((dir+L"\\*").c_str(),&info);
    if(search==INVALID_HANDLE_VALUE){auto e=GetLastError();require(e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND);return {};}
    Finally close{[&]{FindClose(search);}};vector<std::pair<string,string>> out;
    do{
        auto id=utf8(info.cFileName);if(!validInboxID(id))continue;
        Handle file(CreateFileW((dir+L"\\"+info.cFileName).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        try{auto stamp=fileStamp(file);require(!stamp.directory&&stamp.size<=1024*1024);
        string data(size_t(stamp.size),0);DWORD n=0;
        require(ReadFile(file,data.data(),DWORD(data.size()),&n,nullptr)&&n==data.size()&&data.starts_with(id+"\n"));
        out.emplace_back(id,std::move(data));}catch(const Error&){out.emplace_back(id,string{});}
    }while(FindNextFileW(search,&info));
    require(GetLastError()==ERROR_NO_MORE_FILES);return out;
}
void saveReceipt(const string& identity,const string& id,const string& data){
    require(validInboxID(id)&&data.size()<=1024*1024);
    auto dir=receiptDirectory(identity),path=dir+L"\\"+wide(id);
    if(data.empty()){
        if(!DeleteFileW(path.c_str())){auto e=GetLastError();require(e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND);}return;
    }
    require(data.starts_with(id+"\n"));auto rc=SHCreateDirectoryExW(nullptr,dir.c_str(),nullptr);
    require(rc==ERROR_SUCCESS||rc==ERROR_ALREADY_EXISTS||rc==ERROR_FILE_EXISTS);
    auto temp=path+L"."+wide(randomReceiveName());
    Handle file(CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));require(file);
    Finally cleanup{[&]{file.close();DeleteFileW(temp.c_str());}};
    writeAll(file,data.data(),data.size());require(FlushFileBuffers(file));file.close();
    require(MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH));
}
void setReceiveDir(const string& dir) {
    require(!dir.empty() && dir.size()<30000,tr(L"收件文件夹无效。",L"Invalid receive folder."));
    try{
        auto path=wide(dir);
        auto attrs=GetFileAttributesW(path.c_str());
        require(attrs!=INVALID_FILE_ATTRIBUTES&&(attrs&FILE_ATTRIBUTE_DIRECTORY));
        receiveFileTransaction(path,L"probe",{},{},{});
    }
    catch(...){
        throw Error{tr(L"请更换为可写且支持 Zone.Identifier 安全标记的收件目录。",
                       L"Choose a writable folder that supports Zone.Identifier security marks.")};
    }
    writeString(settings,L"receiveDir",wide(dir));
    if(auto receiver=FindWindowExW(HWND_MESSAGE,nullptr,L"TailNova.Receiver",shortcutName))
        require(PostMessageW(receiver,receiveDirChangedMessage,0,0),ui::transferFailed.get());
}
void setAutostart(bool enabled) {
    if (enabled) {
        writeString(runPath,runName,receiverCommand());
    } else {
        auto result=RegDeleteKeyValueW(HKEY_CURRENT_USER,runPath,runName);
        require(result==ERROR_SUCCESS || result==ERROR_FILE_NOT_FOUND,
            ui::autostartFailed.get());
    }
}

void quitDesktop() {
    try { requestSettingsExit(); } catch (...) {} // Never strand the receiver if a settings window is gone.
    if (stopping) SetEvent(stopping);
}
void requestSettingsExit() {
    // The settings UI is a separate process; closing receipt alone does not close it.
    auto image=executablePath();
    EnumWindows([](HWND w,LPARAM ctx)->BOOL {
        wchar_t cls[64]{};
        if(!GetClassNameW(w,cls,64) || wcscmp(cls,L"TailNova.UI")) return TRUE;
        DWORD pid=0; GetWindowThreadProcessId(w,&pid);
        Handle p(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
        if(!p)return TRUE;
        wchar_t path[32768]; DWORD n=32768,again=0;
        if(QueryFullProcessImageNameW(p,0,path,&n) &&
            !_wcsicmp(path,((const wstring*)ctx)->c_str()) &&
            GetWindowThreadProcessId(w,&again) && again==pid)
            PostMessageW(w,setupQuitMessage,0,0);
        return TRUE;
    },(LPARAM)&image);
}
bool activateGui() {
    auto window=FindWindowW(L"TailNova.UI",nullptr);
    if (!window) return false;
    ShowWindow(window,SW_RESTORE);
    SetForegroundWindow(window);
    return true;
}
} // namespace tn
