// SPDX-License-Identifier: BSD-3-Clause
// Test fixture uses only synthetic peers and a private, never-displayed desktop.
#include "../../../desktop/windows/flyout.hpp"
#include <cstdio>
#include <cwchar>
#include <cstdlib>
#include <oleacc.h>

using namespace tn;
namespace {
void expect(bool ok, const char *what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s (Win32 %lu)\n", what, GetLastError());
        std::exit(1);
    }
}
ui::Devices fixture() {
    Network net;
    net.online = net.hasAccount = net.textReady = true;
    net.backend = "Running"; net.pc = "100.64.0.1"; net.identity = "42:self";
    net.protocol = tailnovaProtocol; net.session = string(32,'a');
    net.peers = {{"42:a", "100.64.0.10", L"Studio PC", false, true, false},
                 {"42:b", "100.64.0.11", L"Pixel 9", true, true, true},
                 {"42:c", "100.64.0.12", L"客厅电脑", false, false, true}};
    return ui::Devices::from(std::move(net));
}
int px(int n, UINT dpi) { return MulDiv(n, dpi, 96); }
// Drive only the calling thread's real native menu. No SendInput, mouse moves,
// clipboard access, desktop switch, network calls or changes to user settings.
// The observer and timer are both restricted to the test thread.
struct MenuRun {
    int stage = 0;
    bool cancel = false, sawAccessibility = false, sawDrawer = false;
    HWND target = nullptr, popup = nullptr;
    HMENU tracked = nullptr;
};
MenuRun menu;
LRESULT CALLBACK observe(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        auto *m = reinterpret_cast<CWPSTRUCT *>(lp);
        if (m->message == WM_ENTERIDLE && m->wParam == MSGF_MENU)
            menu.popup = HWND(m->lParam);
        if (m->message == WM_DRAWITEM) {
            auto *draw = reinterpret_cast<DRAWITEMSTRUCT *>(m->lParam);
            if (draw->CtlType == ODT_MENU && draw->itemData) {
                menu.target = m->hwnd;
                menu.tracked = reinterpret_cast<HMENU>(draw->hwndItem);
                menu.sawDrawer = true;
                const auto *a = reinterpret_cast<const MSAAMENUINFO *>(draw->itemData);
                if (a->dwMSAASignature == MSAA_MENU_SIG && a->pszWText && wcsstr(a->pszWText, L"100.64.0.11"))
                    menu.sawAccessibility = true;
            }
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}
VOID CALLBACK drive(HWND, UINT, UINT_PTR, DWORD) {
    if (++menu.stage > 35) {
        EndMenu();
        return;
    }
    if (!menu.tracked || !menu.target)
        return;
    if (menu.stage == 2 && menu.popup && GetMenuItemID(menu.tracked, 0) == ui::Open) {
        RECT box{}, first{};
        if (GetWindowRect(menu.popup, &box) && GetMenuItemRect(nullptr, menu.tracked, 0, &first)) {
            std::printf("Tray at %u DPI: %ld x %ld px, item %ld px\n", GetDpiForWindow(menu.popup),
                        box.right - box.left, box.bottom - box.top, first.bottom - first.top);
            expect(first.bottom - first.top == px(28, GetDpiForWindow(menu.target)), "native tray row height");
        }
    }
    if (menu.cancel) {
        PostMessageW(menu.target, WM_KEYDOWN, VK_ESCAPE, 0);
        return;
    }
    if (menu.stage == 2) {
        PostMessageW(menu.target, WM_KEYDOWN, VK_HOME, 0);
        return;
    }
    if (menu.stage > 2) {
        if (GetMenuState(menu.tracked, 2, MF_BYPOSITION) & MF_HILITE)
            PostMessageW(menu.target, WM_KEYDOWN, VK_RETURN, 0);
        else
            PostMessageW(menu.target, WM_KEYDOWN, VK_DOWN, 0);
    }
}
void interactive(const flyout::Rows &devices) {
    HIGHCONTRASTW hc{sizeof hc};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON))
        return;
    auto hook = SetWindowsHookExW(WH_CALLWNDPROC, observe, nullptr, GetCurrentThreadId());
    expect(hook != nullptr, "thread menu observer");
    auto test = [&](const flyout::Rows &rows, bool esc) {
        menu = {};
        menu.cancel = esc;
        UINT_PTR timer = SetTimer(nullptr, 0, 40, drive);
        expect(timer != 0, "fixture timer");
        int id = flyout::show(nullptr, {120, 120}, rows);
        KillTimer(nullptr, timer);
        return id;
    };
    expect(test(devices, false) == 2, "Down/Enter chose the second device");
    expect(menu.sawDrawer && menu.sawAccessibility, "native menu exposes device names and IPs");
    expect(test(devices, true) == 0, "Escape canceled without selecting a target");
    expect(test(flyout::tray(defaultKey), false) == ui::Files, "tray keyboard order");
    expect(test(flyout::tray(0), true) == 0, "cancel tray menu");
    UnhookWindowsHookEx(hook);
}
} // namespace
int wmain(int argc, wchar_t **argv) {
    try {
        auto name = L"TailNova.MenuFixture." + std::to_wstring(GetCurrentProcessId());
        // COM can leave hidden windows on this thread. The process owns the desktop until exit.
        HDESK desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        expect(desk && SetThreadDesktop(desk), "isolated desktop");
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        expect(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), "COM");
        chinese = true;
        auto model = fixture();
        auto devices = flyout::devices(model);
        auto actions = flyout::tray(defaultKey);
        expect(devices.size() == 4 && devices[2].kind == flyout::Kind::Mobile, "mobile row");
        auto key=model.onlineChoice(devices[2].id - 1,true);
        expect(key && devices[2].detail == L"100.64.0.11" && *key == "42:b",
               "choice maps to stable peer key");
        auto text=flyout::devices(model,true), files=flyout::devices(model,false);
        expect(text.size()==3&&text[1].id==2&&text[2].id==3,
               "text chooser filters capabilities without renumbering stable choices");
        expect(files.size()==3&&files[1].id==1&&files[2].id==2,
               "file chooser filters capabilities without renumbering stable choices");
        expect(!model.onlineChoice(-1,true)&&!model.onlineChoice(3,false)&&!model.onlineChoice(0,true)&&!model.onlineChoice(2,false),"invalid choice rejected");
        expect(actions.size() == std::size(ui::tray), "tray command count");
        for (size_t i = 0; i < actions.size(); ++i)
            expect(actions[i].id == UINT(ui::tray[i].action == ui::Separator ? 0 : ui::tray[i].action),
                   "tray command order");
        expect(!actions[1].detail.empty() && flyout::tray(0)[1].detail.empty(), "actual shortcut only");
        int total = 0;
        for (auto &row : actions)
            total += flyout::height(row);
        expect(total <= 192 && flyout::width(actions) <= 152, "compact tray dimensions");
        expect(flyout::height(flyout::tray(0)[1]) == 28, "no empty shortcut line");
        std::puts("PASS flyout model: capability filters, stable IDs and menu layout");
        std::fflush(stdout);
        interactive(devices);
        CoUninitialize();
        std::puts("PASS Windows flyouts: light/dark, DPI, accessibility, keyboard selection and cancel");
        return 0;
    } catch (const Error &error) {
        if (error.hasMessage())
            std::fwprintf(stderr, L"FAIL: %ls\n", error.why);
        else
            std::fputs("FAIL: unknown error\n", stderr);
        return 1;
    }
}
