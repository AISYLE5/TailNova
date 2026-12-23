// SPDX-License-Identifier: BSD-3-Clause
#include "tray.hpp"
#include <uiautomation.h>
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
constexpr LPCWSTR trays[]={L"Shell_TrayWnd",L"TopLevelWindowForOverflowXamlIsland",L"NotifyIconOverflowWindow"};
bool nearTray(POINT pt) {
    RECT r;
    for (auto name:trays) {
        HWND w=FindWindowW(name,nullptr);
        if (w && IsWindowVisible(w) && GetWindowRect(w,&r)) {
            InflateRect(&r,384,384);
            if (PtInRect(&r,pt)) return true;
        }
    }
    return false;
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
    bool find(RECT& result) {
        result={};
        for (auto name:trays) {
            HWND hwnd=FindWindowW(name,nullptr);
            if (!hwnd || !IsWindowVisible(hwnd)) continue;
            ComPtr<IUIAutomationElement> root;
            check(uia->ElementFromHandle(hwnd,&root));
            ComPtr<IUIAutomationElementArray> list;
            check(root->FindAllBuildCache(TreeScope_Descendants,condition.Get(),cache.Get(),&list));
            int count=0;
            check(list->get_Length(&count));
            if (!count) {
                // Legacy Explorer exposes buttons inside the notification toolbar.
                HWND parent=FindWindowExW(hwnd,nullptr,L"TrayNotifyWnd",nullptr);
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
                if (!matchesIcon(label)) continue;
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
thread_local bool dragEvent=false;
void CALLBACK dragStart(HWINEVENTHOOK,DWORD,HWND,LONG,LONG,DWORD,DWORD) { dragEvent=true; }
bool down() { return (GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0; }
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
    RECT slot{};
    POINT start{};
    bool pressed=false,dragging=false,over=false,valid=false,busy=false;
    ULONGLONG release=0,next=0;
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
    bool lookup(RECT& r) {
        r={};
        if (iconWindow) {
            NOTIFYICONIDENTIFIER id{};
            id.cbSize=sizeof id; id.hWnd=iconWindow; id.uID=1;
            RECT rect{};
            if (SUCCEEDED(Shell_NotifyIconGetRect(&id,&rect)) && !IsRectEmpty(&rect)) {
                r=rect;
                return true;
            }
        }
        try {
            if (!automation) automation=std::make_unique<Automation>();
            return automation->find(r);
        } catch (...) { automation.reset(); return false; }
    }
    void hide() {
        over=valid=false;
        if (!IsRectEmpty(&slot)) ShowWindow(window,SW_HIDE);
        slot={};
        SetLayeredWindowAttributes(window,0,3,LWA_ALPHA);
    }
    void reset() {
        hide(); dragging=pressed=false; release=next=0;
    }
    void tick() {
        if (busy) return;
        if (!down() || locked) {
            if (over && !locked) {
                if (!release) release=GetTickCount64()+250;
                if (GetTickCount64()<release) return;
            }
            if (pressed || over) reset();
            dragEvent=false;
            return;
        }
        if (release) reset();
        POINT pt;
        if (!GetCursorPos(&pt)) return;
        if (!pressed) { start=pt; pressed=true; }
        if (dragEvent || abs(pt.x-start.x)>GetSystemMetrics(SM_CXDRAG) ||
            abs(pt.y-start.y)>GetSystemMetrics(SM_CYDRAG)) dragging=true;
        dragEvent=false;
        if (!dragging || over || GetTickCount64()<next) return;
        if (!nearTray(pt)) {
            if (!IsRectEmpty(&slot)) hide();
            return;
        }
        busy=true;
        RECT r{};
        bool ok=lookup(r);
        busy=false;
        if (over || !pressed || !down()) return;
        next=GetTickCount64()+(ok?400:120);
        if (!ok) { hide(); return; }
        if (EqualRect(&slot,&r)) return;
        slot=r;
        int radius=std::max(4L,std::min(r.right-r.left,r.bottom-r.top)/2);
        HRGN mask=CreateRoundRectRgn(0,0,r.right-r.left+1,r.bottom-r.top+1,radius,radius);
        if(mask&&!SetWindowRgn(window,mask,FALSE))DeleteObject(mask);
        SetWindowPos(window,HWND_TOPMOST,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_SHOWWINDOW|SWP_NOACTIVATE);
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data,DWORD keys,POINTL pt,DWORD* effect) override {
        valid=false;
        for (CLIPFORMAT f:{CF_HDROP,CF_UNICODETEXT,CF_TEXT}) {
            FORMATETC fmt{f,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
            if (data->QueryGetData(&fmt)==S_OK) { valid=true; break; }
        }
        return DragOver(keys,pt,effect);
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD,POINTL pt,DWORD* effect) override {
        bool allowed=valid && (*effect&DROPEFFECT_COPY) && PtInRect(&slot,{pt.x,pt.y});
        if (!over) SetLayeredWindowAttributes(window,0,allowed?242:3,LWA_ALPHA);
        over=true;
        *effect=allowed?DROPEFFECT_COPY:DROPEFFECT_NONE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        over=false; SetLayeredWindowAttributes(window,0,3,LWA_ALPHA); return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data,DWORD,POINTL pt,DWORD* effect) override {
        RECT original=slot,current{};
        DWORD allowed=valid?*effect:DROPEFFECT_NONE;
        *effect=DROPEFFECT_NONE;
        reset();
        if ((allowed&DROPEFFECT_COPY) && unlocked() && lookup(current))
            *effect=dispatchDrop(data,original,current,{pt.x,pt.y},allowed);
        return S_OK;
    }
};
}
bool locate(RECT& r) { return Automation().find(r); }
DWORD dispatchDrop(IDataObject* data,const RECT& original,const RECT& current,POINT pt,DWORD allowed) {
    if (!(allowed&DROPEFFECT_COPY) || !PtInRect(&original,pt) || !EqualRect(&original,&current)) return DROPEFFECT_NONE;
    try {
        enqueue(extract(data),trayDropWindow);
        return DROPEFFECT_COPY;
    } catch (Error& e) { notify(e.why); } catch (...) { notify(nullptr); }
    return DROPEFFECT_NONE;
}
void tray(HWND iconWindow) {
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
    Finally destroy{[&]{DestroyWindow(target.window);}};
    target.hide();
    check(RegisterDragDrop(target.window,&target));
    Finally revoke{[&]{RevokeDragDrop(target.window);}};
    auto hook=SetWinEventHook(EVENT_SYSTEM_DRAGDROPSTART,EVENT_SYSTEM_DRAGDROPSTART,nullptr,
        dragStart,0,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
    Finally unhook{[&]{if (hook) UnhookWinEvent(hook);}};
    // Accessibility drag events are optional. Raw mouse button activity
    // also wakes this STA for OLE sources which never emit drag events.
    RAWINPUTDEVICE mouse{1,2,RIDEV_INPUTSINK,target.window};
    bool raw=!GetSystemMetrics(SM_REMOTESESSION) && RegisterRawInputDevices(&mouse,1,sizeof mouse);
    Finally unregister{[&]{
        if (raw) {
            RAWINPUTDEVICE remove{1,2,RIDEV_REMOVE,nullptr};
            RegisterRawInputDevices(&remove,1,sizeof remove);
        }
    }};
    // Defer COM automation and Explorer queries until a drag approaches the tray.
    while (!stopped()) {
        DWORD wait=target.pressed?16:INFINITE;
        if (MsgWaitForMultipleObjectsEx(1,&stopping,wait,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==WAIT_OBJECT_0) break;
        MSG msg;
        bool checkButton=target.pressed;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            if (msg.message==WM_QUIT) return;
            if (msg.message==WM_INPUT && !checkButton) {
                RAWINPUT input{};
                UINT size=sizeof input;
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(msg.lParam),RID_INPUT,&input,&size,
                        sizeof(RAWINPUTHEADER))==sizeof input)
                    checkButton=(input.data.mouse.usButtonFlags&RI_MOUSE_LEFT_BUTTON_DOWN)!=0;
            }
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
        if (checkButton || dragEvent) target.tick();
    }
}
}
