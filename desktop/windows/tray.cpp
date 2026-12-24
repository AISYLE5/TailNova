// SPDX-License-Identifier: BSD-3-Clause
#include "tray.hpp"
#include <uiautomation.h>
#include <dwmapi.h>
namespace tn {
HWND trayDropWindow=nullptr;
bool matchesIcon(wstring s) {
    auto start=s.find_first_not_of(L" \t\r\n");
    if (start==wstring::npos || _wcsnicmp(s.c_str()+start,L"TailNova",8)) return false;
    s.erase(0,start+8);
    if (s.empty() || wcschr(L":：,，\r\n",s[0])) return true;
    if (!iswspace(s[0])) return false;
    auto i=s.find_first_not_of(L" \r\n\t");
    return i==wstring::npos || wcschr(L"-–—(（",s[i]);
}
namespace {
constexpr LPCWSTR trays[]={L"Shell_TrayWnd",L"Shell_SecondaryTrayWnd",L"TopLevelWindowForOverflowXamlIsland",L"NotifyIconOverflowWindow"};
struct Surface { HWND root; RECT area; };
using Surfaces=std::vector<Surface>;
bool visibleWindow(HWND window) {
    DWORD cloaked=0;
    return IsWindowVisible(window) &&
        (FAILED(DwmGetWindowAttribute(window,DWMWA_CLOAKED,&cloaked,sizeof cloaked)) || !cloaked);
}
Surfaces traySurfaces() {
    Surfaces result;
    for (auto name:trays) {
        HWND root=nullptr;
        while ((root=FindWindowExW(nullptr,root,name,nullptr))) {
            if (!visibleWindow(root)) continue;
            HWND host=root;
            if (!wcscmp(name,L"Shell_TrayWnd") || !wcscmp(name,L"Shell_SecondaryTrayWnd")) {
                auto notify=FindWindowExW(root,nullptr,L"TrayNotifyWnd",nullptr);
                if (notify && IsWindowVisible(notify)) host=notify;
            }
            RECT r{},visible{};
            MONITORINFO monitor{sizeof monitor};
            if (!GetWindowRect(host,&r) || IsRectEmpty(&r) ||
                !GetMonitorInfoW(MonitorFromRect(&r,MONITOR_DEFAULTTONULL),&monitor) ||
                !IntersectRect(&visible,&r,&monitor.rcMonitor)) continue;
            result.push_back({root,visible});
        }
    }
    return result;
}
bool nearTray(const Surfaces& areas,POINT pt) {
    for (const auto& surface:areas) {
        const auto& r=surface.area;
        auto margin=std::clamp(std::min(r.right-r.left,r.bottom-r.top)*2,64L,192L);
        if (traydrop::nearRect(r,pt,margin)) return true;
    }
    return false;
}
bool visibleSlot(const Surfaces& areas,const RECT& r) {
    return std::any_of(areas.begin(),areas.end(),[&](const Surface& surface){return traydrop::contains(surface.area,r);});
}
bool fromTray(POINT pt) {
    auto root=GetAncestor(WindowFromPoint(pt),GA_ROOT);
    wchar_t name[80]{};
    if (!root || !GetClassNameW(root,name,80)) return false;
    for (auto tray:trays) if (!wcscmp(name,tray)) return true;
    return false;
}
bool systemGesture() {
    GUITHREADINFO info{sizeof info};
    return GetGUIThreadInfo(0,&info) && (info.flags&(GUI_INMOVESIZE|GUI_INMENUMODE|GUI_SYSTEMMENUMODE|GUI_POPUPMENUMODE));
}
struct Automation {
    ComPtr<IUIAutomation> uia;
    ComPtr<IUIAutomationCondition> condition;
    ComPtr<IUIAutomationCacheRequest> cache;
    Automation() {
        check(CoCreateInstance(__uuidof(CUIAutomation8),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&uia)));
        ComPtr<IUIAutomation2> v2;
        if (SUCCEEDED(uia.As(&v2))) {
            v2->put_ConnectionTimeout(600);
            v2->put_TransactionTimeout(600);
        }
        VARIANT v{};
        v.vt=VT_BSTR; v.bstrVal=SysAllocString(L"NotifyItemIcon");
        Finally cleanup{[&]{VariantClear(&v);}};
        check(uia->CreatePropertyCondition(UIA_AutomationIdPropertyId,v,&condition));
        check(uia->CreateCacheRequest(&cache));
        check(cache->put_AutomationElementMode(AutomationElementMode_None));
        for (auto id:{UIA_NamePropertyId,UIA_BoundingRectanglePropertyId,UIA_IsOffscreenPropertyId})
            check(cache->AddProperty(id));
    }
    bool find(const Surfaces& areas,RECT& result) {
        result={};
        for (const auto& surface:areas) {
            HWND hwnd=surface.root;
            if (!visibleWindow(hwnd)) continue;
            ComPtr<IUIAutomationElement> root;
            check(uia->ElementFromHandle(hwnd,&root));
            ComPtr<IUIAutomationElementArray> list;
            check(root->FindAllBuildCache(TreeScope_Descendants,condition.Get(),cache.Get(),&list));
            int count=0;
            check(list->get_Length(&count));
            if (!count) {
                // Legacy Explorer exposes buttons inside the notification toolbar.
                HWND parent=FindWindowExW(hwnd,nullptr,L"TrayNotifyWnd",nullptr);
                wchar_t name[80]{};GetClassNameW(hwnd,name,80);
                if (!parent && !wcscmp(name,L"NotifyIconOverflowWindow")) parent=hwnd;
                if (!parent) continue;
                check(uia->ElementFromHandle(parent,&root));
                VARIANT type{}; type.vt=VT_I4; type.lVal=UIA_ButtonControlTypeId;
                ComPtr<IUIAutomationCondition> buttons;
                check(uia->CreatePropertyCondition(UIA_ControlTypePropertyId,type,&buttons));
                check(root->FindAllBuildCache(TreeScope_Descendants,buttons.Get(),cache.Get(),&list));
                check(list->get_Length(&count));
            }
            LONG slot=0;
            RECT found{};
            for (int i=0;i<count;++i) {
                ComPtr<IUIAutomationElement> item;
                check(list->GetElement(i,&item));
                RECT r{};
                BOOL hidden=TRUE;
                if (FAILED(item->get_CachedBoundingRectangle(&r)) || IsRectEmpty(&r) ||
                    FAILED(item->get_CachedIsOffscreen(&hidden)) || hidden) continue;
                LONG w=r.right-r.left,h=r.bottom-r.top;
                if (w*10<=h*11) slot=std::max(slot,w);
                BSTR label=nullptr;
                if (FAILED(item->get_CachedName(&label)) || !label) continue;
                Finally free{[&]{SysFreeString(label);}};
                if (!matchesIcon(label) || !traydrop::contains(surface.area,r)) continue;
                if (!IsRectEmpty(&found) || !IsRectEmpty(&result)) return false;
                found=r;
            }
            if (IsRectEmpty(&found)) continue;
            auto width=found.right-found.left;
            if (!slot && width*2>(found.bottom-found.top)*3) return false;
            if (slot) found.right=found.left+std::min(width,slot);
            result=found;
        }
        return !IsRectEmpty(&result);
    }
};
enum class DragEvent { None, Start, End };
thread_local DragEvent dragEvent=DragEvent::None;
void CALLBACK dragChanged(HWINEVENTHOOK,DWORD event,HWND,LONG,LONG,DWORD,DWORD) {
    dragEvent=event==EVENT_SYSTEM_DRAGDROPSTART?DragEvent::Start:DragEvent::End;
}
bool down() { return ((GetAsyncKeyState(VK_LBUTTON)|GetAsyncKeyState(VK_RBUTTON))&0x8000)!=0; }
LRESULT CALLBACK overlay(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg==WM_PAINT) {
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(w,&ps);
        RECT r; GetClientRect(w,&r);
        auto brush=CreateSolidBrush(RGB(24,24,24));
        FillRect(dc,&r,brush); DeleteObject(brush);
        SetBkMode(dc,TRANSPARENT); SetTextColor(dc,RGB(255,255,255));
        HFONT font=CreateFontW(-std::max(8L,r.right*(chinese?38:32)/100),0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,
            0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
        auto old=SelectObject(dc,font);
        DrawTextW(dc,tr(L"发送",L"Send"),-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        SelectObject(dc,old); DeleteObject(font); EndPaint(w,&ps); return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
struct Target final:IDropTarget {
    HWND window=nullptr;
    HWND iconWindow=nullptr;
    RECT slot{},candidate{};
    Surfaces areas;
    traydrop::Gesture gesture;
    bool over=false,valid=false,highlight=false,busy=false;
    ULONGLONG release=0,next=0,nextAreas=0;
    std::unique_ptr<Automation> automation;
    ULONG refs=1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** value) override {
        if (!value) return E_POINTER;
        *value=nullptr;
        if (id!=IID_IUnknown && id!=IID_IDropTarget) return E_NOINTERFACE;
        *value=this; AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { return --refs; }
    bool lookup(const Surfaces& surfaces,RECT& r) {
        r={};
        if (surfaces.empty()) return false;
        if (iconWindow) {
            NOTIFYICONIDENTIFIER id{};
            id.cbSize=sizeof id; id.hWnd=iconWindow; id.uID=1;
            RECT rect{};
            if (SUCCEEDED(Shell_NotifyIconGetRect(&id,&rect)) && !IsRectEmpty(&rect)) {
                // Explorer returns coordinates outside the screen for hidden
                // overflow icons. This is authoritative, not a clickable slot.
                if (!visibleSlot(surfaces,rect)) return false;
                r=rect;
                return true;
            }
        }
        try {
            if (!automation) automation=std::make_unique<Automation>();
            return automation->find(surfaces,r);
        } catch (...) { automation.reset(); return false; }
    }
    void feedback(bool allowed) {
        if (highlight==allowed) return;
        highlight=allowed;
        SetLayeredWindowAttributes(window,0,highlight?242:3,LWA_ALPHA);
    }
    void hide() {
        over=valid=false;
        if (!IsRectEmpty(&slot)) ShowWindow(window,SW_HIDE);
        slot={};
        feedback(false);
    }
    void reset() {
        hide(); gesture.clear(); candidate={}; areas.clear(); release=next=nextAreas=0;
    }
    void press(POINT pt) {
        if (release) reset();
        if (!gesture.tracking) gesture.begin(pt,fromTray(pt));
    }
    void cancel() {
        hide(); gesture.cancel(); candidate={}; areas.clear(); release=next=nextAreas=0;
    }
    void show(RECT r) {
        if (EqualRect(&slot,&r)) return;
        // The whole exact notification slot is a valid drop target, including
        // its corners. Never extend it into the neighbouring tray icons.
        slot=r;
        if (!SetWindowPos(window,HWND_TOPMOST,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_SHOWWINDOW|SWP_NOACTIVATE)) hide();
    }
    void tick() {
        if (busy) return;
        const auto event=std::exchange(dragEvent,DragEvent::None);
        const bool held=down();
        auto now=GetTickCount64();
        if (locked || stopped()) {
            if (held) cancel(); else reset();
            return;
        }
        if (!held) {
            // Raw mouse-up can race both DragEnter and Drop. Give an eligible
            // hover 150 ms to finish; a fast release directly on a prearmed
            // slot gets just 50 ms. Other releases hide the layer immediately.
            POINT point{};
            bool entering=gesture.dragging && !over && event!=DragEvent::End &&
                GetPhysicalCursorPos(&point) && PtInRect(&slot,point);
            if ((over && highlight) || entering) {
                if (!release) release=now+(over?150:50);
                if (now<release) return;
            }
            if (gesture.tracking || over || !IsRectEmpty(&slot)) reset();
            return;
        }
        if (release) reset();
        POINT pt{};
        if (!GetPhysicalCursorPos(&pt)) {hide();return;}
        if (!gesture.tracking) gesture.begin(pt,event!=DragEvent::Start && fromTray(pt));
        if (event==DragEvent::End || (GetAsyncKeyState(VK_ESCAPE)&0x8000)) {cancel();return;}
        if (gesture.cancelled) return;
        const auto dx=GetSystemMetrics(SM_CXDRAG),dy=GetSystemMetrics(SM_CYDRAG);
        const bool moved=std::abs(pt.x-gesture.start.x)>dx || std::abs(pt.y-gesture.start.y)>dy;
        if (!gesture.update(pt,dx,dy,event==DragEvent::Start,
                !gesture.confirmed && moved && systemGesture())) {hide();return;}
        if (over) {
            // A stale DragLeave must not leave an invisible layer on the tray.
            if (PtInRect(&slot,pt)) return;
            hide();
        }
        // Refresh notification/overflow bounds only during a probable drag,
        // and defer Shell/UIA work until it actually approaches that area.
        if (now>=nextAreas) {areas=traySurfaces();nextAreas=now+100;}
        if (!nearTray(areas,pt)) {hide();candidate={};next=0;return;}
        if (now>=next) {
            busy=true;
            RECT r{};
            // UIA calls may pump STA messages, including Drop resetting the
            // target. Hold a snapshot rather than iterating mutable members.
            const auto surfaces=areas;
            bool ok=lookup(surfaces,r);
            busy=false;
            if (over || !gesture.tracking || gesture.cancelled || !down() || locked) return;
            candidate=ok?r:RECT{};
            next=GetTickCount64()+(ok?120:200);
            if (!GetPhysicalCursorPos(&pt)) {hide();return;}
        }
        if (!visibleSlot(areas,candidate) || !traydrop::nearRect(candidate,pt,traydrop::approach(candidate))) {hide();return;}
        show(candidate);
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data,DWORD keys,POINTL pt,DWORD* effect) override {
        valid=supportsTrayDrop(data);
        return DragOver(keys,pt,effect);
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD,POINTL pt,DWORD* effect) override {
        *effect=traydrop::effect(valid,!locked && !stopped(),slot,{pt.x,pt.y},*effect);
        over=true;
        feedback(*effect==DROPEFFECT_COPY);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        over=valid=false;feedback(false);return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data,DWORD,POINTL pt,DWORD* effect) override {
        RECT original=slot,current{};
        DWORD allowed=valid?*effect:DROPEFFECT_NONE;
        *effect=DROPEFFECT_NONE;
        reset();
        if ((allowed&DROPEFFECT_COPY) && unlocked() && lookup(traySurfaces(),current))
            *effect=dispatchDrop(data,original,current,{pt.x,pt.y},allowed);
        return S_OK;
    }
};
}
bool supportsTrayDrop(IDataObject* data) {
    if (!data) return false;
    const auto has=[&](UINT f) {
        FORMATETC fmt{CLIPFORMAT(f),nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
        return f && data->QueryGetData(&fmt)==S_OK;
    };
    // Match the extractor: local file lists and Shell PIDLs take precedence.
    // Don't advertise COPY for a virtual attachment with only a text preview.
    if (has(CF_HDROP) || has(RegisterClipboardFormatW(CFSTR_SHELLIDLIST))) return true;
    if (has(RegisterClipboardFormatW(L"FileGroupDescriptorW")) || has(RegisterClipboardFormatW(L"FileGroupDescriptor"))) return false;
    return has(CF_UNICODETEXT) || has(CF_TEXT);
}
DWORD dispatchDrop(IDataObject* data,const RECT& original,const RECT& current,POINT pt,DWORD allowed) {
    if (!(allowed&DROPEFFECT_COPY) || !traydrop::sameTarget(original,current,pt) || !supportsTrayDrop(data)) return DROPEFFECT_NONE;
    try {
        enqueue(extract(data),trayDropWindow);
        return DROPEFFECT_COPY;
    } catch (Error& e) { notify(e.why); } catch (...) { notify(nullptr); }
    return DROPEFFECT_NONE;
}
void tray(HWND iconWindow) {
    // UIA and OLE report physical screen coordinates, including at mixed DPI.
    // Keep Win32 cursor/window geometry in that same space only on this STA.
    auto previousDpi=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (!previousDpi) previousDpi=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE);
    require(previousDpi!=nullptr);
    Finally dpi{[&]{SetThreadDpiAwarenessContext(previousDpi);}};
    check(OleInitialize(nullptr));
    Finally ole{[]{OleUninitialize();}};
    WNDCLASSW cls{};
    cls.lpfnWndProc=overlay; cls.hInstance=GetModuleHandleW(nullptr); cls.lpszClassName=L"TailNova.Drop";
    RegisterClassW(&cls);
    Target target;
    target.iconWindow=iconWindow;
    target.window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_LAYERED|WS_EX_TOOLWINDOW|WS_EX_TOPMOST,
        cls.lpszClassName,L"",WS_POPUP,0,0,1,1,nullptr,nullptr,cls.hInstance,nullptr);
    require(target.window);
    trayDropWindow=target.window;
    Finally destroy{[&]{trayDropWindow=nullptr;DestroyWindow(target.window);}};
    SetLayeredWindowAttributes(target.window,0,3,LWA_ALPHA);
    target.hide();
    check(RegisterDragDrop(target.window,&target));
    Finally revoke{[&]{RevokeDragDrop(target.window);}};
    auto hook=SetWinEventHook(EVENT_SYSTEM_DRAGDROPSTART,EVENT_SYSTEM_DRAGDROPEND,nullptr,
        dragChanged,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
    Finally unhook{[&]{if (hook) UnhookWinEvent(hook);}};
    // Accessibility drag events are optional. Raw mouse button activity
    // also wakes this STA for OLE sources which never emit drag events.
    RAWINPUTDEVICE mouse{1,2,RIDEV_INPUTSINK,target.window};
    bool raw=RegisterRawInputDevices(&mouse,1,sizeof mouse)!=FALSE;
    Finally unregister{[&]{
        if (raw) {
            RAWINPUTDEVICE remove{1,2,RIDEV_REMOVE,nullptr};
            RegisterRawInputDevices(&remove,1,sizeof remove);
        }
    }};
    // Defer COM automation and Explorer queries until a drag approaches the tray.
    while (!stopped()) {
        // Idle local sessions do not poll. If raw input is unavailable (some
        // remote sessions), a low-rate button check remains functional.
        DWORD wait=target.gesture.tracking?16:raw?INFINITE:64;
        auto woke=MsgWaitForMultipleObjectsEx(1,&stopping,wait,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        if (woke==WAIT_OBJECT_0 || woke==WAIT_FAILED) break;
        MSG msg{};
        bool checkButton=target.gesture.tracking || !raw;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            if (msg.message==WM_QUIT) return;
            if (msg.message==WM_INPUT && (!target.gesture.tracking || target.release)) {
                RAWINPUT input{};
                UINT size=sizeof input;
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(msg.lParam),RID_INPUT,&input,&size,
                        sizeof(RAWINPUTHEADER))==sizeof input && input.header.dwType==RIM_TYPEMOUSE) {
                    if (input.data.mouse.usButtonFlags&(RI_MOUSE_LEFT_BUTTON_DOWN|RI_MOUSE_RIGHT_BUTTON_DOWN)) {
                        // MSG.pt is the position at the down event, not the
                        // possibly already-moved cursor when this STA wakes.
                        target.press(msg.pt);
                        checkButton=true;
                    }
                }
            }
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
        if (checkButton || dragEvent!=DragEvent::None) target.tick();
    }
}
}
