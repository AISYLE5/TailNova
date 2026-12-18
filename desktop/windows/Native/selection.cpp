// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <exdisp.h>
#include <servprov.h>
#include <shlguid.h>
#include <uiautomation.h>
#include <cmath>

namespace tb {
namespace {
const wchar_t* filesUnavailable() {
    return tr(L"无法读取选中的文件。请在资源管理器中选中本地文件后重试。",
              L"Cannot read the selected files. Select local files in File Explorer and try again.");
}
bool isEdit(HWND window) {
    wchar_t type[64]{};
    GetClassNameW(window,type,64);
    return !_wcsicmp(type,L"Edit") || !_wcsnicmp(type,L"RichEdit",8);
}

bool chromiumWindow(HWND window) {
    wchar_t type[64]{};
    GetClassNameW(window,type,64);
    return !_wcsicmp(type,L"Chrome_WidgetWin_1") || !_wcsicmp(type,L"Chrome_RenderWidgetHostHWND");
}

bool inFolderView(HWND foreground,HWND focus) {
    for (auto parent=focus;parent && parent!=foreground;parent=GetParent(parent)) {
        wchar_t kind[64]{};
        GetClassNameW(parent,kind,64);
        if (!_wcsicmp(kind,L"SHELLDLL_DefView") || !_wcsicmp(kind,L"SysListView32")) return true;
    }
    return false;
}

std::optional<Payload> explorerSelection(HWND foreground,HWND focus) {
    if (!inFolderView(foreground,focus)) return {};
    ComPtr<IShellWindows> windows;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows,nullptr,CLSCTX_ALL,IID_PPV_ARGS(&windows)))) return {};
    LONG count=0;
    if (FAILED(windows->get_Count(&count))) return {};
    ComPtr<IFolderView2> selectedView,fallbackView;
    LONG matchingTabs=0;
    for (LONG i=0;i<count;++i) {
        VARIANT index{}; index.vt=VT_I4; index.lVal=i;
        ComPtr<IDispatch> item;
        if (FAILED(windows->Item(index,&item)) || !item) continue;
        ComPtr<IWebBrowser2> window;
        SHANDLE_PTR handle=0;
        if (FAILED(item.As(&window)) || FAILED(window->get_HWND(&handle)) ||
            GetAncestor(reinterpret_cast<HWND>(handle),GA_ROOT)!=foreground) continue;
        ++matchingTabs;
        ComPtr<IServiceProvider> service;
        ComPtr<IShellBrowser> browser;
        ComPtr<IShellView> view;
        HWND viewWindow=nullptr;
        if (FAILED(item.As(&service)) ||
            FAILED(service->QueryService(SID_STopLevelBrowser,IID_PPV_ARGS(&browser))) || !browser ||
            FAILED(browser->QueryActiveShellView(&view)) || !view) continue;
        ComPtr<IFolderView2> folder;
        if (FAILED(view.As(&folder))) continue;
        if (SUCCEEDED(view->GetWindow(&viewWindow)) && viewWindow &&
            IsWindowVisible(viewWindow) && (focus==viewWindow || IsChild(viewWindow,focus))) {
            if (selectedView && selectedView.Get()!=folder.Get()) throw Error{filesUnavailable()};
            selectedView=std::move(folder);
        } else if (!viewWindow) {
            // Explorer can expose an active folder view without exposing its HWND
            // across COM. Only use it when the focused file pane has one host tab.
            fallbackView=std::move(folder);
        }
    }
    if (!selectedView && matchingTabs==1) selectedView=std::move(fallbackView);
    if (!selectedView) return {};
    ComPtr<IShellItemArray> items;
    auto result=selectedView->GetSelection(FALSE,&items);  // Never send the parent folder.
    require(SUCCEEDED(result),filesUnavailable());
    if (result==S_FALSE || !items) return {};
    auto paths=selectionPaths(items.Get());
    if (paths.empty()) return {};
    Payload payload;
    payload.paths=std::move(paths);
    return payload;
}

const wchar_t* privateSelection() {
    return tr(L"不会发送密码框中的内容。",L"Password-field contents are never sent.");
}
bool selectedRangeHits(IUIAutomationTextRange* range,const POINT& point) {
    SAFEARRAY* boxes=nullptr;
    if (FAILED(range->GetBoundingRectangles(&boxes)) || !boxes) return false;
    Finally free{[&]{SafeArrayDestroy(boxes);}};
    LONG first=0,last=0;
    if (SafeArrayGetDim(boxes)!=1 || SafeArrayGetElemsize(boxes)!=sizeof(double) ||
        FAILED(SafeArrayGetLBound(boxes,1,&first)) || FAILED(SafeArrayGetUBound(boxes,1,&last))) return false;
    const auto n=static_cast<long long>(last)-first+1;
    if (n<=0 || n>4096 || n%4) return false;
    double* data=nullptr;
    if (FAILED(SafeArrayAccessData(boxes,reinterpret_cast<void**>(&data))) || !data) return false;
    Finally unlock{[&]{SafeArrayUnaccessData(boxes);}};
    for (long long i=0;i<n;i+=4) {
        const auto x=data[i],y=data[i+1],w=data[i+2],h=data[i+3];
        if (std::isfinite(x) && std::isfinite(y) && std::isfinite(w) && std::isfinite(h) &&
            w>0 && h>0 && point.x>=x && point.x<=x+w && point.y>=y && point.y<=y+h) return true;
    }
    return false;
}
std::optional<Payload> readTextPattern(IUIAutomationTextPattern* pattern,const POINT* point) {
    ComPtr<IUIAutomationTextRangeArray> ranges;
    if (FAILED(pattern->GetSelection(&ranges)) || !ranges) return {};
    int count=0;
    if (FAILED(ranges->get_Length(&count))) return {};
    const auto sizeError=tr(L"选中的文本最多 256 KiB。",L"Select text up to 256 KiB.");
    require(count>=0 && count<=1024,sizeError);
    vector<ComPtr<IUIAutomationTextRange>> selected;
    bool hit=!point;
    for (int i=0;i<count;++i) {
        ComPtr<IUIAutomationTextRange> range;
        if (FAILED(ranges->GetElement(i,&range)) || !range) return {};
        if (!hit && selectedRangeHits(range.Get(),*point)) hit=true;
        selected.push_back(std::move(range));
    }
    if (!hit) return {};
    Payload payload;
    for (auto& range:selected) {
        BSTR value=nullptr;
        if (FAILED(range->GetText(int(textLimit+1),&value))) return {};
        Finally free{[&]{SysFreeString(value);}};
        if (!value || !SysStringLen(value)) continue;
        auto length=SysStringLen(value);
        require(length<=textLimit && wcsnlen(value,length)==length,sizeError);
        auto line=utf8(wstring(value,length));
        if (!payload.text.empty()) payload.text+='\n';
        require(payload.text.size()+line.size()<=textLimit,sizeError);
        payload.text+=line;
    }
    if (payload.text.empty()) return {};
    return payload;
}
std::optional<Payload> textSelection(HWND foreground,const POINT* cursor) {
    ComPtr<IUIAutomation> automation;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8),nullptr,CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&automation)))) return {};
    ComPtr<IUIAutomation2> limits;
    if (SUCCEEDED(automation.As(&limits))) {
        limits->put_ConnectionTimeout(450);
        limits->put_TransactionTimeout(450);
    }
    ComPtr<IUIAutomationElement> root;
    if (FAILED(automation->ElementFromHandle(foreground,&root)) || !root) return {};
    ComPtr<IUIAutomationTreeWalker> parents;
    automation->get_RawViewWalker(&parents);
    ComPtr<IUIAutomationElement> focused;
    automation->GetFocusedElement(&focused);
    if (focused) {
        BOOL password=FALSE;
        if (SUCCEEDED(focused->get_CurrentIsPassword(&password)) && password) throw Error{privateSelection()};
    }
    auto from=[&](ComPtr<IUIAutomationElement> element,const POINT* point)->std::optional<Payload> {
        const auto end=GetTickCount64()+1100;
        bool anchored=false;
        vector<ComPtr<IUIAutomationElement>> ancestors;
        // An embedded renderer need not have the same PID as its host. Verify
        // its accessibility ancestry and real HWNDs against the foreground
        // window instead of treating the renderer's PID as a window boundary.
        for (int depth=0;depth<14 && element && GetTickCount64()<end;++depth) {
            BOOL password=TRUE; UIA_HWND nativeWindow=nullptr;
            if (FAILED(element->get_CurrentIsPassword(&password))) return {};
            if (password) throw Error{privateSelection()};
            if (SUCCEEDED(element->get_CurrentNativeWindowHandle(&nativeWindow)) && nativeWindow) {
                if (GetAncestor(reinterpret_cast<HWND>(nativeWindow),GA_ROOT)!=foreground) {
                    if (anchored) break;
                    return {};
                }
                anchored=true;
            }
            ancestors.push_back(element);
            BOOL same=FALSE;
            if (SUCCEEDED(automation->CompareElements(element.Get(),root.Get(),&same)) && same) {
                anchored=true;
                break;
            }
            ComPtr<IUIAutomationElement> parent;
            if (!parents || FAILED(parents->GetParentElement(element.Get(),&parent))) break;
            element=std::move(parent);
        }
        if (!anchored) return {};
        const auto readDeadline=GetTickCount64()+800;
        for (auto& candidate:ancestors) {
            if (GetTickCount64()>=readDeadline) break;
            ComPtr<IUIAutomationTextPattern> pattern;
            if (SUCCEEDED(candidate->GetCurrentPatternAs(UIA_TextPatternId,IID_PPV_ARGS(&pattern))) && pattern) {
                if (auto text=readTextPattern(pattern.Get(),point)) return text;
                CONTROLTYPEID type=0;
                if (!point && SUCCEEDED(candidate->get_CurrentControlType(&type)) && type==UIA_EditControlTypeId)
                    return {};
            }
        }
        return {};
    };
    // A browser or chat composer can keep keyboard focus while a different
    // visible message/document range is selected with the mouse.
    if (cursor && GetAncestor(WindowFromPoint(*cursor),GA_ROOT)==foreground) {
        ComPtr<IUIAutomationElement> pointed;
        if (SUCCEEDED(automation->ElementFromPoint(*cursor,&pointed)))
            if (auto text=from(std::move(pointed),cursor)) return text;
    }
    return from(std::move(focused),nullptr);
}
}
PathList selectionPaths(IShellItemArray* items) {
    DWORD count=0;
    require(items && SUCCEEDED(items->GetCount(&count)) && count<=4096,filesUnavailable());
    PathList paths;
    size_t bytes=0;
    for (DWORD i=0;i<count;++i) {
        ComPtr<IShellItem> item;
        PWSTR path=nullptr;
        require(SUCCEEDED(items->GetItemAt(i,&item)) && item &&
            SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path)) && path,filesUnavailable());
        Finally free{[&]{CoTaskMemFree(path);}};
        auto length=wcsnlen(path,32768);
        bytes+=length*sizeof(wchar_t);
        require(length && length<32768 && bytes<=8*1024*1024,filesUnavailable());
        paths.emplace_back(path,length);
    }
    return paths;
}
HWND selectionFocus(HWND foreground) {
    GUITHREADINFO info{sizeof(GUITHREADINFO)};
    auto thread=GetWindowThreadProcessId(foreground,nullptr);
    if (thread && GetGUIThreadInfo(thread,&info) && info.hwndFocus &&
        GetAncestor(info.hwndFocus,GA_ROOT)==foreground) return info.hwndFocus;
    if (GetGUIThreadInfo(0,&info) && info.hwndFocus &&
        GetAncestor(info.hwndFocus,GA_ROOT)==foreground) return info.hwndFocus;
    return nullptr;
}
bool explorerWindow(HWND foreground) {
    wchar_t kind[64]{};
    GetClassNameW(foreground,kind,64);
    return !_wcsicmp(kind,L"CabinetWClass") || !_wcsicmp(kind,L"ExploreWClass");
}
std::optional<Payload> activeSelection(HWND foreground,HWND focus,const POINT* cursor) {
    if (!foreground) return {};
    bool edit=focus && isEdit(focus);
    if (edit && (GetWindowLongPtrW(focus,GWL_STYLE)&ES_PASSWORD)) throw Error{privateSelection()};
    const bool folder=!edit && explorerWindow(foreground);
    // Explorer's per-tab GetWindow calls return RPC_E_CANTCALLOUT_ININPUTSYNCCALL
    // from an MTA on Windows 11. Run Shell COM in an STA so the focused view
    // can be matched to its exact tab. UI Automation uses a windowless MTA.
    check(CoInitializeEx(nullptr,folder?COINIT_APARTMENTTHREADED:COINIT_MULTITHREADED));
    Finally com{[]{CoUninitialize();}};
    if (folder) return focus?explorerSelection(foreground,focus):std::nullopt;
    if (auto text=textSelection(foreground,cursor)) return text;
    if (auto text=legacyTextSelection(foreground,focus,cursor)) return text;
    if (!chromiumWindow(foreground) && !chromiumWindow(focus)) return {};

    // Chromium can initialize its accessibility tree asynchronously on the
    // first UIA/MSAA query. Retry a fresh query on the same foreground window
    // before asking for a manual copy. Do not use a previous selection or the clipboard.
    const auto deadline=GetTickCount64()+500;
    for (DWORD delay:{60,120,180}) {
        Sleep(delay);
        if (GetTickCount64()>=deadline || GetForegroundWindow()!=foreground ||
            selectionFocus(foreground)!=focus || !unlocked()) break;
        if (auto text=textSelection(foreground,cursor)) return text;
    }
    return {};
}
Payload shortcutPayload(std::optional<Payload> selected,ClipboardObject getClipboard) {
    if (selected) return std::move(*selected);
    auto item=capture(getClipboard);
    item.previewClipboard=true;
    return item;
}
}