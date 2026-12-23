// SPDX-License-Identifier: BSD-3-Clause
#include "modern-prompt.hpp"
#include "core.hpp"

namespace tn {
int runApplication(int argc,wchar_t** argv) {
    if (argc==2 && NativeView(argv[1])==L"--query-backend") {
        // Exit codes only: stable launcher and GUI share a single SCM decision.
        try {
            switch (activeBackend()) {
            case Backend::Private: return 10;
            case Backend::Official: return 11;
            default: break;
            }
        } catch (...) {}
        return 12;
    }
    WSADATA sockets{};
    if (WSAStartup(MAKEWORD(2,2),&sockets)) return 1;
    Finally cleanup{[]{WSACleanup();}};
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(OleInitialize(nullptr))) return 1;
    Finally ole{[]{OleUninitialize();}};
    auto mode=command(argc,argv);
    if(argc==2||argc==3){
        NativeView flag(argv[1]);
        bool broker=flag==L"--setup-open"||flag==L"--setup-pin";
        if(broker||flag==L"--desktop-open"||flag==L"--desktop-pin"){
            if(argc==3&&flag!=L"--desktop-pin")return 2;
            auto action=flag.ends_with(L"-pin")?SetupAction::Pin:SetupAction::Open;
            auto next=afterSetup(broker,action,argc==3?argv[2]:L"");
            if(next!=SetupNext::OpenApp)return next==SetupNext::Done?0:1;
            mode=Command::Window;
        }
    }
    try {
        if (argc>1 && NativeView(argv[1])==L"--receive") return receive();
        if (mode==Command::Background) ensureReceiver();
        else if (mode==Command::Window) {
            if (activateGui()) return 0;
            ensureReceiver();
            dialog();
        } else if (mode==Command::SendClipboard) {
            ensureReceiver();
            auto receiver=FindWindowExW(HWND_MESSAGE,nullptr,L"TailNova.Receiver",shortcutName);
            require(receiver && PostMessageW(receiver,WM_APP+8,0,0),
                tr(L"后台接收器未就绪。",L"The background receiver is not ready."));
        } else if (mode==Command::SendFiles) {
            return sendFiles(argv+2,argv+argc);
        } else if (mode==Command::Quit) {
            requestSettingsExit();
            stopReceiver();
        } else if (mode==Command::Check) {
            require(connected(status(),tailAdapter()));
        } else return 2;
        return 0;
    } catch (...) {
        if (mode==Command::Window || mode==Command::SendFiles)
            modernPrompt(nullptr,tr(L"操作失败，请检查文件、设备和 Tailscale。",L"Check your files, devices and Tailscale."),title,MB_ICONERROR);
        return 1;
    }
}
} // namespace tn
