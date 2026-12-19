// SPDX-License-Identifier: BSD-3-Clause
#include "session.hpp"
#include "wire.hpp"

namespace tb {
namespace {
// Only the two anonymous pipe ends are inherited. Never search the download
// directory or PATH for an executable next to an untrusted incoming file.
struct Provider {
    Handle input,output,child;
    SRWLOCK lock=SRWLOCK_INIT;

    ULONGLONG lastUse=0, lastSend=0;

    void releaseIdle() {
        if (!TryAcquireSRWLockExclusive(&lock)) return;
        Finally release{[&]{ ReleaseSRWLockExclusive(&lock); }};
        if (child && GetTickCount64()-lastUse>=150000) {
            // EOF ends serve. No session state or payload is persisted.
            input.close(); output.close(); child.close();
        }
    }

    void start() {
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        Handle read,write;
        require(CreatePipe(&read.h,&input.h,&sa,0) && CreatePipe(&output.h,&write.h,&sa,0));
        Handle null(CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr));
        require(SetHandleInformation(input,HANDLE_FLAG_INHERIT,0) && SetHandleInformation(output,HANDLE_FLAG_INHERIT,0));
        STARTUPINFOEXW si{};
        si.StartupInfo.cb=sizeof(si);
        si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput=read;
        si.StartupInfo.hStdOutput=write;
        si.StartupInfo.hStdError=null;
        SIZE_T size=0;
        InitializeProcThreadAttributeList(nullptr,1,0,&size);
        vector<BYTE> buf(size);
        si.lpAttributeList=(LPPROC_THREAD_ATTRIBUTE_LIST)buf.data();
        require(InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&size));
        Finally free{[&]{DeleteProcThreadAttributeList(si.lpAttributeList);}};
        HANDLE handles[]={read,write,null};
        require(null && UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            handles,sizeof handles,nullptr,nullptr));
        auto dir=sessionProfile(),exe=dir+L"\\tbclip3.exe";
        auto cmd=L"\""+exe+L"\" serve \""+dir+L"\"";
        PROCESS_INFORMATION pi{};
        require(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,
            nullptr,dir.c_str(),&si.StartupInfo,&pi));
        child=Handle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    string command(string request) {
        require(request.find_first_of("\r\n")==string::npos);
        AcquireSRWLockExclusive(&lock);
        Finally release{[&]{ReleaseSRWLockExclusive(&lock);}};
        lastUse=GetTickCount64();
        if (!child || WaitForSingleObject(child,0)!=WAIT_TIMEOUT) {
            input.close(); output.close(); child.close();
            start();
        }
        string result;
        request+='\n';
        auto io=worker([&] {
            writeAll(input,request.data(),request.size());
            char chunk[8192];
            DWORD n;
            while (result.size()<352000) {
                require(ReadFile(output,chunk,sizeof chunk,&n,nullptr) && n);
                result.append(chunk,n);
                if (result.back()=='\n') { result.pop_back(); return; }
            }
            throw Error{};
        });
        DWORD code=1;
        if (WaitForSingleObject(io,4000)!=WAIT_OBJECT_0 || !GetExitCodeThread(io,&code) || code) {
            TerminateProcess(child,1);
            WaitForSingleObject(io,INFINITE);
            child.close();
            throw Error{};
        }
        return result;
    }
};
Provider engine;
struct Signal {
    SRWLOCK lock=SRWLOCK_INIT;
    Handle event{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    string expected,value;
    void expect(string prefix) {
        AcquireSRWLockExclusive(&lock);
        Finally release{[&]{ReleaseSRWLockExclusive(&lock);}};
        ResetEvent(event); expected=prefix; value.clear();
    }
    void deliver(const string& msg) {
        AcquireSRWLockExclusive(&lock);
        Finally release{[&]{ReleaseSRWLockExclusive(&lock);}};
        if (!expected.empty() && msg.starts_with(expected)) { value=msg; SetEvent(event); }
    }
    string wait() {
        HANDLE events[]={event,stopping};
        require(WaitForMultipleObjects(stopping?2:1,events,FALSE,30000)==WAIT_OBJECT_0 && unlocked(),
            tr(L"未收到确认，结果未知。请先检查手机剪贴板。",L"No acknowledgement. Check the phone before retrying."));
        AcquireSRWLockShared(&lock);
        Finally release{[&]{ReleaseSRWLockShared(&lock);}};
        return value;
    }
} signal;
void sendWire(const string& ip,const string& response) {
    require(response.starts_with("WIRE TBCLIP3|"));
    transfer(ip,newId(),response.substr(5));
}
}
void releaseIdleSession() { engine.releaseIdle(); }

bool sessionEnabled() {
    static std::atomic_bool active=false;
    if (!active.load()) {
        auto attr=GetFileAttributesW((sessionProfile()+L"\\peer").c_str());
        if (attr!=INVALID_FILE_ATTRIBUTES || (GetLastError()!=ERROR_FILE_NOT_FOUND && GetLastError()!=ERROR_PATH_NOT_FOUND))
            active=true;
    }
    return active.load();
}
string sendSession(const Peer& peer,const string& text) {
    auto net=status();
    auto route=net.identity+" "+peer.key+" ";
    auto id=newId();
    require(unlocked() && net.find(peer.key) && net.find(peer.key)->ip==peer.ip);
    try {
        signal.expect("READY "+id);
        // Only the serialized text sender advances this deadline. Incoming
        // traffic must not prolong a remote, outbound-only session.
        auto now=GetTickCount64();
        if (now-engine.lastSend>=60000) engine.command(route+"RESET "+id);
        engine.lastSend=now;
        auto start=engine.command(route+"START "+id);
        if (start!="READY "+id) {
            sendWire(peer.ip,start);
            require(signal.wait()=="READY "+id);
            auto current=status();
            require(current.identity==net.identity && current.find(peer.key) && current.find(peer.key)->ip==peer.ip);
        }
        require(unlocked());
        signal.expect("RESULT "+id+" ");
        sendWire(peer.ip,engine.command(route+"DATA "+id+" "+base64(text)));
        auto result=signal.wait();
        return result.substr(result.rfind(' ')+1);
    } catch (...) {
        try { engine.command(route+"RESET "+id); } catch (...) {}
        throw;
    }
}
void receiveSession(const string& raw,HWND owner,ClipboardSink sink) {
    auto net=status();
    auto pos=raw.rfind('|');
    if (pos==string::npos) return;
    auto header=raw.substr(0,pos);
    for (auto& phone:net.phones) {
        if (!header.ends_with("|"+phone.key+"|"+net.identity)) continue;
        string route=net.identity+" "+phone.key+" ";
        auto result=engine.command(route+"IN "+raw);
        if (result.starts_with("READY ") || result.starts_with("RESULT ")) {
            signal.deliver(result);
            return;
        }
        if (result.starts_with("WRITE ")) {
            auto id=result.substr(6,32);
            string outcome="REJECTED";
            try {
                require(unlocked());
                sink(owner,wide(decode(result.substr(39))));
                outcome="WRITTEN";
            } catch (...) {}
            result=engine.command(route+"ACK "+id+" "+outcome);
        }
        if (result.starts_with("WIRE ")) sendWire(phone.ip,result);
        return;
    }
}
}
