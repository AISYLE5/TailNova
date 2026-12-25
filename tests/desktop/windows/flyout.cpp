// SPDX-License-Identifier: BSD-3-Clause
// Test fixture uses only synthetic peers and a private, never-displayed desktop.
#include "../../../desktop/windows/flyout.hpp"
#include <cstdio>
#include <cstdlib>
#include <oleacc.h>

using namespace tn;
namespace {
void expect(bool ok,const char* what){if(!ok){std::fprintf(stderr,"FAIL: %s (Win32 %lu)\n",what,GetLastError());std::exit(1);}}
ui::Devices fixture(){
    Network net; net.online=true;
    net.peers={{"a","100.64.0.10",L"Studio PC",false},{"b","100.64.0.11",L"Pixel 9",true},
               {"c","100.64.0.12",L"客厅电脑",false}};
    return ui::Devices::from(std::move(net));
}
int px(int n,UINT dpi){return MulDiv(n,dpi,96);}
void preview(const flyout::Rows& devices,const flyout::Rows& actions,UINT dpi,const wchar_t* path){
    int w=px(358+flyout::width(actions),dpi),h=px(652,dpi);
    BITMAPINFO bi{}; bi.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};
    void* bits=nullptr;auto dc=CreateCompatibleDC(nullptr);
    auto bm=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&bits,nullptr,0);expect(dc&&bm&&bits,"create offscreen surface");
    auto prev=SelectObject(dc,bm);
    visual::Canvas canvas;
    for(int band=0;band<2;++band){
        const bool dark=band==1;RECT bandRect{0,px(326*band,dpi),w,px(326*(band+1),dpi)};
        auto bg=CreateSolidBrush(dark?RGB(22,22,22):RGB(239,239,239));
        FillRect(dc,&bandRect,bg);DeleteObject(bg);
        for(int col=0;col<2;++col){
            const auto& rows=col?actions:devices;
            const int x=col?342:16,width=flyout::width(rows);
            int y=326*band+14;
            for(size_t i=0;i<rows.size();++i){
                RECT r{px(x,dpi),px(y,dpi),px(x+width,dpi),px(y+flyout::height(rows[i]),dpi)};
                flyout::draw(canvas,dc,r,dpi,rows[i],dark,i==2);
                y+=flyout::height(rows[i]);
            }
        }
    }
    GdiFlush();
    auto pixel=[&](int x,int y){return static_cast<const DWORD*>(bits)[px(y,dpi)*w+px(x,dpi)]&0xffffff;};
    expect(pixel(18,16)==visual::day.panel && pixel(18,342)==visual::night.panel,"light/dark panels");
    expect(pixel(280,123)==visual::day.tint && pixel(280,449)==visual::night.tint,"selected rows");
    if(path){
        auto f=_wfopen(path,L"wb");expect(f!=nullptr,"open preview");const DWORD n=DWORD(w*h*4);
        BITMAPFILEHEADER bf{0x4d42,DWORD(sizeof bf+sizeof bi.bmiHeader+n),0,0,DWORD(sizeof bf+sizeof bi.bmiHeader)};
        fwrite(&bf,sizeof bf,1,f);fwrite(&bi.bmiHeader,sizeof bi.bmiHeader,1,f);fwrite(bits,1,n,f);
        expect(!ferror(f)&&fclose(f)==0,"write preview");
    }
    SelectObject(dc,prev);DeleteObject(bm);DeleteDC(dc);
}

// Drive only the calling thread's real native menu. No SendInput, mouse moves,
// clipboard access, desktop switch, network calls or changes to user settings.
thread_local int stage=0;
thread_local bool cancel=false, sawAccessibility=false, sawDrawer=false;
thread_local HWND target=nullptr;
thread_local HMENU tracked=nullptr;
LRESULT CALLBACK observe(int code,WPARAM wp,LPARAM lp){
    if(code==HC_ACTION){
        auto* m=reinterpret_cast<CWPSTRUCT*>(lp);
        if(m->message==WM_DRAWITEM){
            auto* draw=reinterpret_cast<DRAWITEMSTRUCT*>(m->lParam);
            if(draw->CtlType==ODT_MENU && draw->itemData){
                target=m->hwnd;tracked=reinterpret_cast<HMENU>(draw->hwndItem);sawDrawer=true;
                const auto* a=reinterpret_cast<const MSAAMENUINFO*>(draw->itemData);
                if(a->dwMSAASignature==MSAA_MENU_SIG && a->pszWText && wcsstr(a->pszWText,L"100.64.0.11"))
                    sawAccessibility=true;
            }
        }
    }
    return CallNextHookEx(nullptr,code,wp,lp);
}
VOID CALLBACK drive(HWND,UINT,UINT_PTR,DWORD){
    if(++stage>35){EndMenu();return;}
    if(!tracked||!target)return;
    if(cancel){PostMessageW(target,WM_KEYDOWN,VK_ESCAPE,0);return;}
    if(stage==2){PostMessageW(target,WM_KEYDOWN,VK_HOME,0);return;}
    if(stage>2){
        if(GetMenuState(tracked,2,MF_BYPOSITION)&MF_HILITE)PostMessageW(target,WM_KEYDOWN,VK_RETURN,0);
        else PostMessageW(target,WM_KEYDOWN,VK_DOWN,0);
    }
}
void interactive(const flyout::Rows& devices){
    HIGHCONTRASTW hc{sizeof hc};
    if(SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof hc,&hc,0)&&(hc.dwFlags&HCF_HIGHCONTRASTON))return;
    auto hook=SetWindowsHookExW(WH_CALLWNDPROC,observe,nullptr,GetCurrentThreadId());expect(hook!=nullptr,"thread menu observer");
    auto test=[&](bool esc){
        stage=0;target=nullptr;tracked=nullptr;cancel=esc;
        UINT_PTR timer=SetTimer(nullptr,0,40,drive);expect(timer!=0,"fixture timer");
        int id=flyout::show(nullptr,{120,120},devices);
        KillTimer(nullptr,timer);return id;
    };
    expect(test(false)==2,"Down/Enter chose the second device");
    expect(test(true)==0,"Escape canceled without selecting a target");
    expect(sawDrawer&&sawAccessibility,"native menu exposes device names and IPs");
    UnhookWindowsHookEx(hook);
}
}
int wmain(int argc,wchar_t** argv){
    auto name=L"TailNova.MenuFixture."+std::to_wstring(GetCurrentProcessId());
    HDESK desk=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    expect(desk&&SetThreadDesktop(desk),"isolated desktop"); // closed by process exit
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    expect(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"COM");
    chinese=true;
    auto model=fixture();auto devices=flyout::devices(model);auto actions=flyout::tray(defaultKey);
    expect(devices.size()==4&&devices[2].kind==flyout::Kind::Mobile,"mobile row");
    expect(devices[2].detail==L"100.64.0.11"&&*model.onlineChoice(devices[2].id-1)=="b","choice maps to stable peer key");
    expect(actions.size()==8 && actions[1].id==ui::Open && actions[2].id==ui::Send && actions[3].id==ui::Files && actions[4].id==ui::ReceiveFolder && actions[5].id==ui::Progress && actions.back().id==ui::Quit,"tray commands");
    expect(!actions[2].detail.empty()&&flyout::tray(0)[2].detail.empty(),"actual shortcut only");
    preview(devices,actions,96,nullptr);
    preview(devices,actions,144,argc==2?argv[1]:nullptr);
    std::puts("PASS rendering: 100% and 150% DPI, light and dark");std::fflush(stdout);
    interactive(devices);
    CoUninitialize();
    std::puts("PASS Windows flyouts: light/dark, DPI, accessibility, keyboard selection and cancel");
    return 0;
}
