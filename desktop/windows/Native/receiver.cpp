// SPDX-License-Identifier: BSD-3-Clause
#include "wire.hpp"
#include "session.hpp"
#include <map>
namespace tb {
string readFile(const wstring& path,DWORD limit) {
    Handle file(CreateFileW(path.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    require(file && GetFileInformationByHandle(file,&info) && !(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)
        && !info.nFileSizeHigh && info.nFileSizeLow && info.nFileSizeLow<=limit);
    string raw(info.nFileSizeLow,0);
    DWORD read=0;
    require(ReadFile(file,raw.data(),info.nFileSizeLow,&read,nullptr) && read==info.nFileSizeLow);
    return raw;
}
namespace {
void archive(const wstring& path) {
    wstring dir=recoveryDirectory();
    require(MoveFileExW(path.c_str(),(dir+L"\\"+path.substr(path.size()-47,8)+wide(newId())+L".used").c_str(),MOVEFILE_COPY_ALLOWED));
}
struct Challenge {
    string phone,pc,request,secret,node;
    Clock time;
    ~Challenge() { SecureZeroMemory(secret.data(),secret.size()); }
};
struct Inbox {
    ClipboardSink sink;
    std::map<string,Challenge> issued;
    std::map<string,Clock> delivered;
    Clock next=0;
    void process(HWND owner,const wstring& path,const string& id) {
        auto time=now();
        auto raw=readFile(path,350000);
        if (raw.starts_with("TBCLIP3|")) {
            if (sessionEnabled()) receiveSession(raw,owner,sink);
            archive(path);
            return;
        }
        if (sessionEnabled()) return;
        Packet packet(raw,id);
        if (packet.kind==Packet::Reply) return; // Belongs to the outgoing worker.
        if (packet.kind==Packet::Ask) {
            require(issued.size()<64 && time>=next);
            for (auto& pair:issued) require(pair.second.request!=id);
            next=time+1000;
            auto net=status();
            require(net.pc==packet.to && unlocked());
            string node;
            for (auto& p:net.phones) if (p.ip==packet.from) node=p.key;
            require(!node.empty());
            auto dataId=newId();
            auto& c=issued[dataId];
            c={packet.from,net.pc,id,randomBytes(32),node,time};
            try {
                auto encrypted=wrap(packet.content,c.secret);
                transfer(c.phone,id,header(id,c.pc,c.phone)+"KEY:"+dataId+":"+base64(encrypted));
            } catch (...) { issued.erase(dataId); throw; }
        } else {
            auto it=issued.find(id);
            require(it!=issued.end());
            auto& c=it->second;
            require(packet.from==c.phone && packet.to==c.pc && fresh(c.time,0,time) && packet.time<=time+15000);
            auto value=packet.open(c.secret);
            if (fresh(packet.time,delivered[c.node],time)) {
                require(unlocked());
                sink(owner,wide(value));
                delivered[c.node]=packet.time;
            }
            issued.erase(it);
        }
        archive(path);
    }
    bool scan(HWND owner,const wstring& dir) {
        auto time=now();
        std::erase_if(issued,[&](auto& entry){return !fresh(entry.second.time,0,time);});
        WIN32_FIND_DATAW data{};
        auto h=FindFirstFileW((dir+L"\\TBCLIP?-*.tbclip").c_str(),&data);
        if (h==INVALID_HANDLE_VALUE) return false;
        Finally close{[&]{FindClose(h);}};
        vector<std::pair<ULONGLONG,wstring>> files;
        do {
            wstring name=data.cFileName;
            if (name.size()!=47 || !name.starts_with(sessionEnabled()?L"TBCLIP3-":L"TBCLIP2-") || !name.ends_with(L".tbclip") ||
                name.substr(8,32).find_first_not_of(L"0123456789abcdef")!=wstring::npos ||
                (data.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))) continue;
            ULARGE_INTEGER stamp{};
            stamp.LowPart=data.ftLastWriteTime.dwLowDateTime;
            stamp.HighPart=data.ftLastWriteTime.dwHighDateTime;
            files.emplace_back(stamp.QuadPart,std::move(name));
        } while (FindNextFileW(h,&data));
        std::sort(files.rbegin(),files.rend());
        bool retry=false;
        for (auto& [stamp,name]:files) {
            if (!unlocked()) break;
            try { process(owner,dir+L"\\"+name,utf8(name.substr(8,32))); }
            catch (...) { if (Clock(stamp/10000)-11644473600000LL>=time-120000) retry=true; }
        }
        return retry;
    }
};
}
void watch(HWND owner,ClipboardSink sink) {
    auto dir=inboxDirectory();
    Inbox inbox{sink};
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    while (!stopped()) {
        Handle folder(CreateFileW(dir.c_str(),FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OVERLAPPED,nullptr));
        if (!folder || !event) {
            releaseIdleSession();
            if (unlocked()) inbox.scan(owner,dir);
            WaitForSingleObject(stopping,5000);
            continue;
        }
        OVERLAPPED op{};
        op.hEvent=event;
        DWORD buffer[4096];
        bool pending=false;
        Finally cancel{[&] {
            if (pending) {
                DWORD n;
                CancelIoEx(folder,&op); GetOverlappedResult(folder,&op,&n,TRUE);
            }
        }};
        ULONGLONG nextScan=0;
        DWORD retryDelay=20;
        while (!stopped()) {
            if (!pending) {
                ResetEvent(event);
                pending=ReadDirectoryChangesW(folder,buffer,sizeof buffer,FALSE,
                    FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_SIZE|FILE_NOTIFY_CHANGE_LAST_WRITE,nullptr,&op,nullptr)!=0;
                if (!pending) break;
            }
            if (GetTickCount64()>=nextScan) {
                releaseIdleSession();
                bool open=unlocked();
                bool retry=open && inbox.scan(owner,dir);
                nextScan=GetTickCount64()+(!open?5000:retry?retryDelay:30000);
                retryDelay=retry?std::min<DWORD>(retryDelay*2,5000):20;
            }
            HANDLE wait[]={stopping,event};
            auto nowTick=GetTickCount64();
            DWORD r=WaitForMultipleObjects(2,wait,FALSE,nextScan>nowTick?DWORD(nextScan-nowTick):0);
            if (r==WAIT_TIMEOUT) continue;
            if (r!=WAIT_OBJECT_0+1) break;
            DWORD n;
            pending=false;
            if (!GetOverlappedResult(folder,&op,&n,FALSE)) break;
            // Ignore unrelated downloads without postponing the safety scan.
            if (!n) nextScan=0;
            for (DWORD i=0;i<n;) {
                auto f=reinterpret_cast<FILE_NOTIFY_INFORMATION*>((BYTE*)buffer+i);
                if ((f->Action==FILE_ACTION_ADDED || f->Action==FILE_ACTION_RENAMED_NEW_NAME || f->Action==FILE_ACTION_MODIFIED)
                    && f->FileNameLength==47*sizeof(wchar_t) && !wmemcmp(f->FileName,L"TBCLIP",6)) {
                    nextScan=0;
                    retryDelay=20;
                }
                if (!f->NextEntryOffset) break;
                i+=f->NextEntryOffset;
            }
        }
        if (!stopped()) {
            releaseIdleSession();
            if (unlocked()) inbox.scan(owner,dir);
            WaitForSingleObject(stopping,5000);
        }
    }
}
void sendText(const Peer& peer,const string& pc,const string& text) {
    if (sessionEnabled()) {
        auto outcome=sendSession(peer,text);
        if (outcome=="UNVERIFIED") {
            OutputDebugStringW(L"TailBridge: clipboard write unverified.\\n");
            return;
        }
        require(outcome=="WRITTEN",tr(L"手机未接受写入。",L"The phone rejected the write."));
        return;
    }
    auto id=newId();
    auto path=inboxDirectory()+L"\\TBCLIP2-"+wide(id)+L".tbclip";
    auto changes=FindFirstChangeNotificationW(inboxDirectory().c_str(),FALSE,
        FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_LAST_WRITE|FILE_NOTIFY_CHANGE_SIZE);
    Finally closeChanges{[&]{if (changes!=INVALID_HANDLE_VALUE) FindCloseChangeNotification(changes);}};
    Rsa rsa;
    try { transfer(peer.ip,id,header(id,pc,peer.ip)+"ASK:"+base64(rsa.modulus())); }
    catch (const Error&) {
        throw Error{tr(L"文本未发送：Taildrop 未能把验证请求送到手机。",
            L"Text not sent: Taildrop could not deliver the verification request to the phone.")};
    }
    auto until=GetTickCount64()+30000;
    while (GetTickCount64()<until && unlocked()) {
        string raw;
        try { raw=readFile(path,512); } catch (Error&) {
            HANDLE events[]={changes,stopping};
            DWORD ms=GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES?25:1000;
            if (changes==INVALID_HANDLE_VALUE) Sleep(200);
            else if (WaitForMultipleObjects(stopping?2:1,events,FALSE,ms)==WAIT_OBJECT_0 &&
                    !FindNextChangeNotification(changes)) {
                FindCloseChangeNotification(changes);
                changes=INVALID_HANDLE_VALUE;
            }
            continue;
        }
        Packet p(raw,id);
        require(p.kind==Packet::Reply && p.from==peer.ip && p.to==pc);
        auto key=rsa.unwrap(p.content);
        Finally clear{[&]{SecureZeroMemory(key.data(),key.size());}};
        archive(path);
        auto net=status();
        auto current=net.find(peer.key);
        require(current && current->ip==peer.ip && net.pc==pc && unlocked());
        transfer(peer.ip,p.dataId,seal(header(p.dataId,pc,peer.ip),key,text));
        return;
    }
    if (!unlocked()) throw Error{tr(L"文本未发送：电脑已锁定或接收器已停止。",
        L"Text not sent: the PC locked or the receiver stopped.")};
    throw Error{tr(L"文本未发送：等待 30 秒未收到手机验证回复。请确认手机重启后已首次解锁、Tailscaled Reborn 模块正在运行，再重试。",
        L"Text not sent: no verification reply within 30 seconds. Make sure the phone has been unlocked since boot and the Tailscaled Reborn module is running, then retry.")};
}
}
