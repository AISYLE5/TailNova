// SPDX-License-Identifier: BSD-3-Clause
#include "../common/ui.hpp"
#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <shobjidl.h>
#include <cmath>

namespace tn {
namespace {
using Rect=D2D1_RECT_F;
constexpr DWORD windowStyle=WS_OVERLAPPEDWINDOW;
constexpr int pickerRows=5, itemHeight=44;
SIZE windowSize(int width,int height,UINT dpi) {
    RECT r{0,0,MulDiv(width,dpi,96),MulDiv(height,dpi,96)};
    AdjustWindowRectExForDpi(&r,windowStyle,FALSE,0,dpi);
    return {r.right-r.left,r.bottom-r.top};
}

enum {
    refreshId=1,peerId=2,sendClipboardId=3,receiveDirId=4,autostartId=5,
    recordId=6,offId=7,resetId=8,firstId=100
};
struct Color {
    unsigned bg,panel,ink,muted,line,accent,tint,button,hoverButton,onButton,good,bad;
};
constexpr Color day{0xf2f5fa,0xffffff,0x152033,0x667085,0xe1e6ee,0x246bfd,0xeaf2ff,
                    0x246bfd,0x1b57d6,0xffffff,0x0e9f6e,0xd92d20};
constexpr Color night{0x0d1117,0x161c26,0xf2f5f9,0x98a2b3,0x2a3340,0x6ea8ff,0x1a2b45,
                      0x3b82f6,0x60a5fa,0xffffff,0x32d583,0xff8a8a};
bool isDark() {
    DWORD light=1,n=sizeof light;
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&n);
    return !light;
}
wstring keyLabel(DWORD code) {
    if (!code) return tr(L"已停用",L"Disabled");
    auto k=HIWORD(code);
    string key=k==VK_SPACE?"space":k>=VK_F1?"F"+std::to_string(k-VK_F1+1):string(1,char(k));
    return wide(Shortcut{LOWORD(code),key}.label());
}
struct Canvas {
    ComPtr<ID2D1Factory> factory;
    ComPtr<IDWriteFactory> write;
    ComPtr<ID2D1DCRenderTarget> dc;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<IDWriteTextFormat> fonts[7][3];
    Canvas() {
        check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory.GetAddressOf()));
        check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(write.GetAddressOf())));
    }
    void begin(HDC target,RECT bounds,float dpi) {
        if (!dc) {
            auto props=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE));
            check(factory->CreateDCRenderTarget(&props,&dc));
            check(dc->CreateSolidColorBrush(D2D1::ColorF(0),&brush));
        }
        check(dc->BindDC(target,&bounds));
        dc->SetDpi(dpi,dpi);
        dc->BeginDraw();
    }
    ID2D1Brush* paint(unsigned color) { brush->SetColor(D2D1::ColorF(color)); return brush.Get(); }
    void box(Rect r,float radius,unsigned fill,unsigned border=0,float stroke=1) {
        auto rr=D2D1::RoundedRect(r,radius,radius);
        dc->FillRoundedRectangle(rr,paint(fill));
        if (border) dc->DrawRoundedRectangle(rr,paint(border),stroke);
    }
    void line(float x,float y,float X,float Y,unsigned color,float weight=1) {
        dc->DrawLine({x,y},{X,Y},paint(color),weight);
    }
    enum Style { Label,Small,Body,Medium,Heading,Title,Symbol };
    void text(const wstring& s,Rect r,unsigned color,Style style=Body,bool center=false,bool right=false) {
        int align=right?2:center?1:0;
        auto& font=fonts[style][align];
        if (!font) {
            constexpr float sizes[]={12,13,14,14,16,23,17};
            check(write->CreateTextFormat(style==Symbol?L"Segoe MDL2 Assets":chinese?L"Microsoft YaHei UI":L"Segoe UI",
                nullptr,(style==Label || (style>=Medium && style<=Title))?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,sizes[style],chinese?L"zh-CN":L"en-US",&font));
            font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            font->SetTextAlignment(align==1?DWRITE_TEXT_ALIGNMENT_CENTER:align==2?DWRITE_TEXT_ALIGNMENT_TRAILING:DWRITE_TEXT_ALIGNMENT_LEADING);
            ComPtr<IDWriteInlineObject> mark;
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
            if (SUCCEEDED(write->CreateEllipsisTrimmingSign(font.Get(),&mark))) font->SetTrimming(&trim,mark.Get());
        }
        dc->DrawText(s.c_str(),s.size(),font.Get(),r,paint(color),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
};
struct Result { ui::Devices model; std::atomic_bool ready=false; };
struct Area { int id; Rect r; };
struct Window:Canvas {
    HWND hwnd=nullptr;
    UINT dpi=96;
    bool dark=isDark(),open=false,choosingForSend=false;
    bool editing=false,invalid=false;
    DWORD code=defaultKey;
    wstring shortcutHint;
    Color c=day;
    vector<Area> hits;
    ui::Devices model;
    std::shared_ptr<Result> query;
    int offset=0,hover=0,pressed=0,focus=0;
    int rowCount() const { return model.rows(choosingForSend); }
    Rect deviceBounds{};
    float origin=0,right=0;
    int scroll=0,viewport=ui::contentHeight,wheel=0;
    void scrollTo(int position) {
        int next=std::clamp(position,0,std::max(0,ui::contentHeight-viewport));
        if (scroll==next) return;
        scroll=next;
        hover=0;
        hits.clear();
        SetScrollPos(hwnd,SB_VERT,scroll,TRUE);
        repaint();
    }
    void ensureVisible(float top,float bottom) {
        if (top<scroll) scrollTo(int(top));
        else if (bottom>scroll+viewport) scrollTo(int(std::ceil(bottom))-viewport);
    }
    void closePicker() {
        if (!open) return;
        focus=choosingForSend?sendClipboardId:peerId;
        open=choosingForSend=false;
        repaint();
    }
    void showPicker(int index) {
        focus=firstId+index;
        reveal(index);
        ensureVisible(deviceBounds.top-4,deviceBounds.bottom+16+std::min(rowCount(),pickerRows)*itemHeight);
    }
    bool startOn=false;
    wstring recvPath;
    void readSettings() {
        startOn=autostartEnabled();
        recvPath=wide(receiveDir());
        code=hotkey();
    }
    void repaint() { InvalidateRect(hwnd,nullptr,FALSE); }
    void theme() {
        dark=isDark();
        BOOL d=dark;
        DwmSetWindowAttribute(hwnd,20,&d,sizeof d);
        c=dark?night:day;
        repaint();
    }
    void reload() {
        if (query) return;
        open=false;
        choosingForSend=false;
        readSettings();
        model={};
        query=std::make_shared<Result>();
        worker([q=query,w=hwnd] {
            q->model=ui::Devices::load();
            q->ready=true;
            PostMessageW(w,WM_APP+5,0,0);
        });
        repaint();
    }
    void loaded() {
        if (!query || !query->ready) return;
        model=std::move(query->model);
        model.select(defaultPeer());
        query.reset();
        offset=0;
        repaint();
    }
    int hit(int x,int y) {
        float a=x*96.f/dpi-origin,b=y*96.f/dpi+scroll;
        for (auto it=hits.rbegin();it!=hits.rend();++it) {
            auto r=it->r;
            if (a>=r.left && a<r.right && b>=r.top && b<r.bottom) return it->id;
        }
        return 0;
    }
    void button(int id,Rect r,const wstring& s,bool primary=false,bool enabled=true,bool flat=false,
                Style style=Medium,bool danger=false) {
        if (enabled) hits.push_back({id,r});
        bool hot=enabled && (hover==id || pressed==id);
        unsigned fill=primary?(enabled?(hot?c.hoverButton:c.button):c.tint):hot?c.tint:c.panel;
        unsigned ink=!enabled?c.muted:primary?c.onButton:danger?c.bad:flat?c.accent:c.ink;
        if (primary && enabled && focus==id) box({r.left-3,r.top-3,r.right+3,r.bottom+3},12,c.bg,c.accent);
        box(r,10,fill,primary?0:flat?0:enabled && focus==id?c.accent:c.line);
        text(s,r,ink,style,true);
    }
    void toggle(Rect r,bool on) {
        box(r,11,on?c.accent:c.line);
        float cx=on?r.right-11:r.left+11;
        box({cx-8,r.top+3,cx+8,r.bottom-3},8,0xffffff,c.line);
    }
    void header() {
        text(title,{ui::inset,16,right-96,46},c.ink,Title);
        box({ui::inset,53,ui::inset+6,59},3,model.busy()?c.muted:model.state==ui::State::Connected?c.good:c.bad);
        text(model.subtitle,{ui::inset+14,48,right-96,70},c.muted,Small);
        button(refreshId,{right-88,24,right,58},ui::refresh.get(),false,!model.busy(),false,Small);
    }
    void card(float y,float height) {
        box({ui::inset,y,right,y+height},16,c.panel,c.line);
    }
    static constexpr float labelX=ui::inset+18,controlX=ui::inset+16;
    void row(const ui::Row& row,float y) {
        auto label=row.label.get();
        switch (row.control) {
        case ui::Control::Device: {
            deviceBounds={ui::inset,y+6,right,y+row.height-6};
            if (hover==peerId && !model.busy()) box({ui::inset+6,y+6,right-6,deviceBounds.bottom},12,c.tint);
            if (!model.busy()) hits.push_back({peerId,deviceBounds});
            auto split=labelX+std::min(170.f,(right-labelX)*0.36f);
            text(label,{labelX,y+6,split-8,deviceBounds.bottom},c.ink,Body);
            text(model.busy()?tr(L"正在读取设备…",L"Loading devices…"):model.label(model.selected,false),
                 {split,y+6,right-32,deviceBounds.bottom},c.ink,Body,false,true);
            text(open?L"\uE70E":L"\uE70D",{right-26,y+6,right-4,deviceBounds.bottom},c.muted,Symbol,true);
            break;
        }
        case ui::Control::Folder:
            if (hover==receiveDirId) box({ui::inset+6,y,right-6,y+52},12,c.tint);
            text(label,{labelX,y+4,right-132,y+26},c.ink,Body);
            text(recvPath,{labelX,y+26,right-132,y+44},c.muted,Small);
            button(receiveDirId,{right-122,y+6,right-16,y+37},ui::change.get(),false,true,false,Small);
            break;
        case ui::Control::Autostart:
            if (hover==autostartId) box({ui::inset+6,y,right-6,y+46},12,c.tint);
            hits.push_back({autostartId,{ui::inset,y,right,y+46}});
            text(label,{labelX,y,right-66,y+46},c.ink,Body);
            toggle({right-54,y+10,right-10,y+32},startOn);
            break;
        case ui::Control::Shortcut: shortcut(label,y); break;
        case ui::Control::Send:
            button(sendClipboardId,{controlX,y+12,right-16,y+52},label,true,model.available());
            break;
        }
    }
    void shortcut(ui::Text label,float y) {
        text(label,{labelX,y+8,right-194,y+32},c.ink,Heading);
        button(offId,{right-188,y+8,right-128,y+38},tr(L"停用",L"Off"),false,true,true,Small);
        button(resetId,{right-122,y+8,right-16,y+38},tr(L"恢复默认",L"Reset"),false,true,true,Small);
        Rect key{controlX,y+44,right-16,y+88};
        hits.push_back({recordId,key});
        box(key,10,editing?c.tint:c.bg,(editing || focus==recordId)?c.accent:c.line,editing?1.5f:1);
        text(editing && shortcutHint.empty()?tr(L"按下组合键",L"Press a shortcut"):keyLabel(code),
            key,c.ink,Medium,true);
        wstring help;
        if (!shortcutHint.empty()) help=shortcutHint;
        else if (editing) help=tr(L"按 Ctrl/Alt + 字母、数字、空格或 F1–F11，Shift 可选。",L"Use Ctrl or Alt + key; Shift optional.");
        else help=tr(L"点击输入框录入，Enter 保存，Esc 取消。",L"Click to record. Enter saves, Esc cancels.");
        text(help,{labelX,y+94,right-16,y+112},invalid?c.bad:c.muted,Small);
    }
    void picker() {
        hits.clear();
        hits.push_back({peerId,deviceBounds});
        int count=std::min(pickerRows,rowCount());
        float top=deviceBounds.bottom+10;
        box({ui::inset,top-6,right,top+count*itemHeight},12,c.panel,c.line);
        for (int i=0;i<count;++i) {
            int j=offset+i;
            float y=top+i*itemHeight;
            Rect r{ui::inset+6,y,right-6,y+itemHeight};
            hits.push_back({firstId+j,r});
            if ((!choosingForSend && j==model.selected) || hover==firstId+j || focus==firstId+j)
                box(r,8,c.tint);
            text(model.label(j,choosingForSend),{labelX,y,right-16,y+itemHeight},c.ink,Body);
        }
    }
    void draw(HDC h,RECT r) {
        c=dark?night:day;
        hits.clear();
        begin(h,r,float(dpi));
        dc->Clear(D2D1::ColorF(c.bg));
        float width=(r.right-r.left)*96.f/dpi;
        float page=std::min(width,float(ui::maxPageWidth));
        origin=std::floor((width-page)/2);
        right=page-ui::inset;
        dc->SetTransform(D2D1::Matrix3x2F::Translation(origin,float(-scroll)));
        ui::layout(*this);
        if (open && !model.busy()) picker();
        if (FAILED(dc->EndDraw())) dc.Reset();
    }
    wstring chooseFolder() {
        ComPtr<IFileOpenDialog> dialog;
        check(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog)));
        DWORD options=0;
        check(dialog->GetOptions(&options));
        options|=FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_PICKFOLDERS;
        check(dialog->SetOptions(options));
        dialog->SetTitle(ui::chooseFolder.get());
        HRESULT shown=dialog->Show(hwnd);
        if (shown==HRESULT_FROM_WIN32(ERROR_CANCELLED)) return L"";
        check(shown);
        ComPtr<IShellItem> item;
        check(dialog->GetResult(&item));
        PWSTR path=nullptr;
        check(item->GetDisplayName(SIGDN_FILESYSPATH,&path));
        Finally free{[&]{CoTaskMemFree(path);}};
        return path;
    }
    void reveal(int i) {
        int count=pickerRows;
        if (i<offset) offset=i;
        if (i>=offset+count) offset=i-count+1;
        offset=std::clamp(offset,0,std::max(0,rowCount()-count));
    }
    void edit(bool enabled) {
        editing=enabled;
        if (editing) SetPropW(hwnd,fieldName,hwnd);
        else RemovePropW(hwnd,fieldName);
    }
    void cancelEdit() {
        if (!editing) return;
        edit(false);
        code=hotkey();
        shortcutHint.clear();
        invalid=false;
    }
    void commit(DWORD value) {
        edit(false);
        invalid=!saveKey(value);
        code=hotkey();
        shortcutHint=invalid?tr(L"快捷键已被占用或无法保存，原设置已保留。",L"Shortcut unavailable. Previous setting kept."):
            value?tr(L"快捷键已保存。",L"Shortcut saved."):tr(L"全局快捷键已停用。",L"Global shortcut disabled.");
        focus=recordId;
    }
    void recorded(DWORD value) {
        if (!editing) return;
        invalid=!value || !validKey(value);
        if (!invalid) code=value;
        shortcutHint=invalid?tr(L"请使用 Ctrl 或 Alt 加字母、数字、空格或 F1–F11。",L"Use Ctrl or Alt with a letter, digit, Space or F1–F11."):
            tr(L"按 Enter 保存，Esc 取消。",L"Enter saves, Esc cancels.");
        repaint();
    }
    void sendTo(const string& key) {
        require(requestClipboard(hwnd,key),tr(L"后台接收器未就绪，请稍后重试。",
            L"Background receiver not ready. Try again shortly."));
    }
    void action(int id) {
        if (editing && id!=recordId && id!=offId && id!=resetId) cancelEdit();
        if (open && id<firstId && id!=peerId) { closePicker(); return; }
        try {
            if (id>=firstId) {
                if (!open) return;
                auto key=model.choice(id-firstId,choosingForSend);
                if (!key) return;
                open=false;
                focus=peerId;
                if (std::exchange(choosingForSend,false)) sendTo(*key);
                else {
                    setPeer(*key);
                    model.select(*key);
                }
                repaint();
                return;
            }
            focus=id;
            switch (id) {
            case peerId:
                if (!model.busy()) {
                    open=!open;
                    choosingForSend=false;
                    if (open) showPicker(model.selected);
                }
                break;
            case refreshId: reload(); break;
            case recordId:
                if (!editing) {
                    edit(true);
                    code=hotkey();
                    shortcutHint.clear();
                    invalid=false;
                }
                break;
            case offId: commit(0); break;
            case resetId: commit(defaultKey); break;
            case sendClipboardId: {
                model.sendClipboard([&](const string& key){sendTo(key);},[&] {
                    choosingForSend=open=true;
                    offset=0;
                    showPicker(0);
                });
                break;
            }
            case receiveDirId: {
                auto folder=chooseFolder();
                if (!folder.empty() && folder!=recvPath) { setReceiveDir(utf8(folder)); recvPath=folder; }
                break;
            }
            case autostartId: setAutostart(!startOn); startOn=autostartEnabled(); break;
            default: break;
            }
        } catch (Error& e) {
            notify(e.why?e.why:tr(L"操作失败，请检查文件、设备和 Tailscale。",L"Check your files, devices and Tailscale."));
        } catch (...) {
            notify(nullptr);
        }
        repaint();
    }
    bool key(int k) {
        if (k==VK_ESCAPE) {
            if (open) { closePicker(); return true; }
            if (editing) { cancelEdit(); repaint(); return true; }
            return false;
        }
        if (editing && k!=VK_TAB) {
            if (k==VK_RETURN) { if (!invalid) commit(code); }
            else if (k==VK_F4 && GetKeyState(VK_MENU)<0) return false;
            else if (k!=VK_CONTROL && k!=VK_MENU && k!=VK_SHIFT) {
                int mods=(GetKeyState(VK_CONTROL)<0?MOD_CONTROL:0)|(GetKeyState(VK_MENU)<0?MOD_ALT:0)|
                    (GetKeyState(VK_SHIFT)<0?MOD_SHIFT:0);
                recorded(MAKELONG(mods,k));
            }
            repaint();
            return true;
        }
        if (k==VK_TAB && !hits.empty()) {
            if (editing) cancelEdit();
            int i=0,count=int(hits.size());
            while (i<count && hits[i].id!=focus) ++i;
            auto next=hits[i==count?0:(i+(GetKeyState(VK_SHIFT)<0?count-1:1))%count];
            focus=next.id;
            ensureVisible(next.r.top-6,next.r.bottom+6);
            repaint();
            return true;
        }
        if ((k==VK_UP || k==VK_DOWN) && open && !query && rowCount()>0) {
            int current=focus>=firstId?focus-firstId:model.selected;
            int next=std::clamp(current+(k==VK_DOWN?1:-1),0,rowCount()-1);
            focus=firstId+next;
            reveal(next);
            repaint();
            return true;
        }
        if (k==VK_RETURN || k==VK_SPACE) {
            if (focus) {
                action(focus);
                return true;
            }
        }
        return false;
    }
    LRESULT handle(UINT msg,WPARAM wp,LPARAM lp) {
        int x=short(LOWORD(lp)),y=short(HIWORD(lp));
        switch (msg) {
        case WM_GETMINMAXINFO: {
            auto size=windowSize(ui::minWidth,ui::minHeight,dpi);
            size.cx+=GetSystemMetricsForDpi(SM_CXVSCROLL,dpi);
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize={size.cx,size.cy};
            return 0;
        }
        case WM_SIZE: {
            if (wp==SIZE_MINIMIZED) return 0;
            closePicker();
            hits.clear();
            hover=pressed=0;
            viewport=std::max(1,MulDiv(HIWORD(lp),96,dpi));
            SCROLLINFO info{sizeof info,SIF_RANGE|SIF_PAGE|SIF_POS,0,ui::contentHeight-1,UINT(viewport),scroll};
            scroll=SetScrollInfo(hwnd,SB_VERT,&info,TRUE);
            repaint();
            return 0;
        }
        case WM_VSCROLL: {
            closePicker();
            switch (LOWORD(wp)) {
            case SB_LINEUP: scrollTo(scroll-24); break;
            case SB_LINEDOWN: scrollTo(scroll+24); break;
            case SB_PAGEUP: scrollTo(scroll-viewport); break;
            case SB_PAGEDOWN: scrollTo(scroll+viewport); break;
            case SB_THUMBTRACK: case SB_THUMBPOSITION: scrollTo(HIWORD(wp)); break;
            case SB_TOP: scrollTo(0); break;
            case SB_BOTTOM: scrollTo(ui::contentHeight); break;
            }
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto h=BeginPaint(hwnd,&ps);
            Finally end{[&]{EndPaint(hwnd,&ps);}};
            RECT r;
            GetClientRect(hwnd,&r);
            if (!IsRectEmpty(&r)) draw(h,r);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_SETTINGCHANGE: case WM_THEMECHANGED: theme(); return 0;
        case WM_DPICHANGED: {
            dpi=HIWORD(wp);
            auto r=(RECT*)lp;
            SetWindowPos(hwnd,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);
            repaint();
            return 0;
        }
        case WM_APP+5: loaded(); return 0;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT t{sizeof t,TME_LEAVE,hwnd,0}; TrackMouseEvent(&t);
            int id=hit(x,y);
            if (hover!=id) { hover=id; repaint(); }
            SetCursor(LoadCursorW(nullptr,id?IDC_HAND:IDC_ARROW));
            return 0;
        }
        case WM_MOUSELEAVE: hover=0; repaint(); return 0;
        case WM_LBUTTONDOWN:
            pressed=hit(x,y); SetCapture(hwnd); repaint(); return 0;
        case WM_LBUTTONUP: {
            int id=std::exchange(pressed,0); ReleaseCapture();
            if (id==hit(x,y)) action(id);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            wheel+=GET_WHEEL_DELTA_WPARAM(wp);
            int steps=wheel/WHEEL_DELTA;
            wheel%=WHEEL_DELTA;
            if (open && !query) {
                offset=std::clamp(offset-steps,0,std::max(0,rowCount()-pickerRows));
                repaint();
            } else scrollTo(scroll-steps*48);
            return 0;
        }
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
            if (key(int(wp))) return 0;
            break;
        case WM_APP+2: recorded(DWORD(wp)); return 0;
        case WM_KILLFOCUS: closePicker(); return 0;
        }
        return DefWindowProcW(hwnd,msg,wp,lp);
    }
};
LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto self=(Window*)GetWindowLongPtrW(hwnd,GWLP_USERDATA);
    if (msg==WM_NCCREATE) {
        self=(Window*)((CREATESTRUCTW*)lp)->lpCreateParams;
        self->hwnd=hwnd;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,(LONG_PTR)self);
    }
    if (!self) return DefWindowProcW(hwnd,msg,wp,lp);
    try { return self->handle(msg,wp,lp); }
    catch (...) {
        if (msg==WM_PAINT) DestroyWindow(hwnd);
        else MessageBoxW(hwnd,tr(L"操作失败，请检查当前用户权限。",L"Operation failed. Check permissions."),title,MB_ICONERROR);
        return 0;
    }
}
}
void dialog() {
    Window state;
    WNDCLASSW cls{};
    cls.lpfnWndProc=proc; cls.hInstance=GetModuleHandleW(nullptr);
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.hIcon=LoadIconW(cls.hInstance,MAKEINTRESOURCEW(101));
    cls.lpszClassName=L"TailNova.UI";
    RegisterClassW(&cls);
    POINT pt{}; GetCursorPos(&pt);
    MONITORINFO mon{sizeof mon};
    GetMonitorInfoW(MonitorFromPoint(pt,MONITOR_DEFAULTTOPRIMARY),&mon);
    auto r=mon.rcWork;
    auto hwnd=CreateWindowExW(0,cls.lpszClassName,title,windowStyle,r.left,r.top,1,1,nullptr,nullptr,cls.hInstance,&state);
    require(hwnd);
    state.dpi=GetDpiForWindow(hwnd);
    auto size=windowSize(ui::defaultWidth,ui::contentHeight,state.dpi);
    int w=std::min(size.cx,r.right-r.left),h=std::min(size.cy,r.bottom-r.top);
    SetWindowPos(hwnd,HWND_TOP,(r.left+r.right-w)/2,(r.top+r.bottom-h)/2,w,h,SWP_NOACTIVATE);
    state.theme(); state.reload();
    ShowWindow(hwnd,SW_SHOWNORMAL);
    DWORD foreground=GetWindowThreadProcessId(GetForegroundWindow(),nullptr);
    DWORD self=GetCurrentThreadId();
    bool attached=foreground && foreground!=self && AttachThreadInput(self,foreground,TRUE);
    BringWindowToTop(hwnd); SetForegroundWindow(hwnd);
    if (attached) AttachThreadInput(self,foreground,FALSE);
    while (IsWindow(hwnd)) {
        if (stopping && MsgWaitForMultipleObjectsEx(1,&stopping,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==WAIT_OBJECT_0) {
            DestroyWindow(hwnd); break;
        }
        MSG msg;
        if (stopping) {
            if (!PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) continue;
            if (msg.message==WM_QUIT) break;
        } else if (GetMessageW(&msg,nullptr,0,0)<=0) break;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
}
// Used only by the offline test executable, with synthetic device names.
void preview(HDC h,RECT r,UINT dpi,bool dark) {
    Window w;
    w.dpi=dpi; w.dark=dark; w.c=dark?night:day;
    w.startOn=true;
    w.recvPath=L"C:\\Users\\Public\\Downloads\\TailNova";
    Network net;
    net.pc="100.64.0.1";
    net.online=true;
    net.peers={{"1","100.64.0.15",L"Pixel 9 Pro"},{"2","100.64.0.24",L"Ubuntu"},
               {"3","100.64.0.32",L"Windows"}};
    w.model=ui::Devices::from(std::move(net));
    w.model.select("1");
    w.draw(h,r);
}
}
