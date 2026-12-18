// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <oleacc.h>
#include <servprov.h>

namespace tb {
// ABI prefix of IAccessibleText (Linux Foundation's public IA2 IDL).
// These are accessibility queries; TailBridge never changes selection.
constexpr IID ia2TextId{0x24fd2ffb,0x3aad,0x4a08,{0x83,0x35,0xa3,0xad,0x89,0xc0,0xfb,0x4b}};
constexpr int screenCoordinates=0;
struct Ia2Text : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE addSelection(LONG,LONG)=0; // ABI slot, never called.
    virtual HRESULT STDMETHODCALLTYPE get_attributes(LONG,LONG*,LONG*,BSTR*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_caretOffset(LONG*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_characterExtents(LONG,int,LONG*,LONG*,LONG*,LONG*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_nSelections(LONG*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_offsetAtPoint(LONG,LONG,int,LONG*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_selection(LONG,LONG*,LONG*)=0;
    virtual HRESULT STDMETHODCALLTYPE get_text(LONG,LONG,BSTR*)=0;
};
namespace {
VARIANT self() {
    VARIANT value{};
    value.vt=VT_I4; value.lVal=CHILDID_SELF;
    return value;
}
bool safeState(IAccessible* object,VARIANT item) {
    VARIANT state{};
    Finally clear{[&]{VariantClear(&state);}};
    if (object->get_accState(item,&state)!=S_OK || state.vt!=VT_I4) return false;
    if (state.lVal&STATE_SYSTEM_PROTECTED)
        throw Error{tr(L"不会发送密码框中的内容。",L"Password-field contents are never sent.")};
    return !(state.lVal&(STATE_SYSTEM_INVISIBLE|STATE_SYSTEM_OFFSCREEN|STATE_SYSTEM_UNAVAILABLE));
}
ComPtr<IAccessible> resolveChild(ComPtr<IAccessible> object,const VARIANT& child) {
    ComPtr<IAccessible> target;
    if (child.vt==VT_DISPATCH && child.pdispVal)
        child.pdispVal->QueryInterface(IID_PPV_ARGS(&target));
    else if (child.vt==VT_I4 && child.lVal!=CHILDID_SELF) {
        if (!object || !safeState(object.Get(),child)) return {};
        ComPtr<IDispatch> dispatch;
        if (SUCCEEDED(object->get_accChild(child,&dispatch)) && dispatch) dispatch.As(&target);
        if (!target) target=std::move(object); // Simple child has no separate COM object.
    } else target=std::move(object);
    return target;
}
ComPtr<Ia2Text> textInterface(IAccessible* object) {
    ComPtr<Ia2Text> text;
    if (SUCCEEDED(object->QueryInterface(ia2TextId,reinterpret_cast<void**>(text.GetAddressOf()))) && text) return text;
    ComPtr<IServiceProvider> service;
    if (SUCCEEDED(object->QueryInterface(IID_PPV_ARGS(&service))))
        service->QueryService(IID_IAccessible,ia2TextId,reinterpret_cast<void**>(text.ReleaseAndGetAddressOf()));
    return text;
}
std::optional<Payload> readLegacyRanges(Ia2Text* reader,const POINT* point) {
    LONG n=0,offset=-1;
    if (reader->get_nSelections(&n)!=S_OK || n<=0) return {};
    const auto sizeError=tr(L"选中的文本最多 256 KiB。",L"Select text up to 256 KiB.");
    require(n<=256,sizeError);
    if (point && (reader->get_offsetAtPoint(point->x,point->y,screenCoordinates,&offset)!=S_OK || offset<0))
        return {};
    vector<std::pair<LONG,LONG>> ranges;
    bool hit=!point;
    size_t units=0;
    for (LONG i=0;i<n;++i) {
        LONG start=-1,end=-1;
        if (reader->get_selection(i,&start,&end)!=S_OK || start<0 || end<=start) return {};
        units+=size_t(end-start);
        require(units<=textLimit,sizeError);
        if (!hit && start<=offset && offset<end) {
            LONG x=0,y=0,width=0,height=0;
            auto bounds=reader->get_characterExtents(offset,screenCoordinates,&x,&y,&width,&height);
            hit=bounds!=S_OK || (width>0 && height>0 && point->x>=x && point->y>=y &&
                static_cast<long long>(point->x)<static_cast<long long>(x)+width &&
                static_cast<long long>(point->y)<static_cast<long long>(y)+height);
        }
        ranges.emplace_back(start,end);
    }
    if (!hit) return {};
    Payload item;
    for (auto [start,end]:ranges) {
        BSTR value=nullptr;
        Finally free{[&]{SysFreeString(value);}};
        if (reader->get_text(start,end,&value)!=S_OK || !value) return {};
        const auto length=SysStringLen(value);
        require(length<=textLimit && wcsnlen(value,length)==length,sizeError);
        const wstring piece(value,length);
        if (piece.empty() || piece.find(L'\uFFFC')!=wstring::npos) return {};
        auto utf=utf8(piece);
        if (!item.text.empty()) item.text+='\n';
        require(item.text.size()+utf.size()<=textLimit,sizeError);
        item.text+=utf;
    }
    if (item.text.empty()) return {};
    return item;
}
bool belongs(IAccessible* object,HWND foreground) {
    HWND native=nullptr;
    return SUCCEEDED(WindowFromAccessibleObject(object,&native)) && native &&
        GetAncestor(native,GA_ROOT)==foreground;
}
std::optional<Payload> fromLegacy(ComPtr<IAccessible> object,HWND foreground,const POINT* point,ULONGLONG deadline) {
    for (int depth=0;depth<10 && object && GetTickCount64()<deadline;++depth) {
        if (!belongs(object.Get(),foreground) || !safeState(object.Get(),self())) return {};
        if (auto text=textInterface(object.Get()))
            if (auto item=readLegacyRanges(text.Get(),point)) return item;
        ComPtr<IDispatch> parent;
        ComPtr<IAccessible> next;
        if (FAILED(object->get_accParent(&parent)) || !parent || FAILED(parent.As(&next))) break;
        object=std::move(next);
    }
    return {};
}
}
std::optional<Payload> legacyTextSelection(HWND foreground,HWND focus,const POINT* cursor) {
    if (GetForegroundWindow()!=foreground || FAILED(CoEnableCallCancellation(nullptr))) return {};
    Finally disable{[]{CoDisableCallCancellation(nullptr);}};
    Handle finished(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    if (!finished) return {};
    const auto thread=GetCurrentThreadId();
    auto watchdog=worker([thread,event=finished.h] {
        if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return;
        Finally uninit{[]{CoUninitialize();}};
        if (WaitForSingleObject(event,800)==WAIT_TIMEOUT) CoCancelCall(thread,0);
    });
    Finally join{[&]{SetEvent(finished); WaitForSingleObject(watchdog,INFINITE);}};
    const auto deadline=GetTickCount64()+750;

    ComPtr<IAccessible> provider,focused;
    if (focus && GetAncestor(focus,GA_ROOT)==foreground &&
        SUCCEEDED(AccessibleObjectFromWindow(focus,OBJID_CLIENT,IID_PPV_ARGS(&provider))) && provider) {
        VARIANT child{};
        Finally release{[&]{VariantClear(&child);}};
        if (!safeState(provider.Get(),self())) return {};
        if (provider->get_accFocus(&child)==S_OK)
            focused=resolveChild(provider,child);
        if (focused && !safeState(focused.Get(),self())) return {};
    }
    if (cursor && GetTickCount64()<deadline && GetAncestor(WindowFromPoint(*cursor),GA_ROOT)==foreground) {
        ComPtr<IAccessible> target;
        VARIANT child{};
        Finally release{[&]{VariantClear(&child);}};
        if (SUCCEEDED(AccessibleObjectFromPoint(*cursor,&target,&child)) && target) {
            auto actual=resolveChild(std::move(target),child);
            if (auto item=fromLegacy(std::move(actual),foreground,cursor,deadline)) return item;
        }
    }
    return fromLegacy(std::move(focused),foreground,nullptr,deadline);
}
}
