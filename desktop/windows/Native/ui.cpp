// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <cmath>
namespace tb {
wstring clipboardLabel(const Payload& item) {
    if (!item.paths.empty()) {
        const auto& first=item.paths.front();
        auto pos=first.find_last_of(L"\\/");
        auto label=pos==wstring::npos?first:first.substr(pos+1);
        if (item.paths.size()>1) label+=L" +"+std::to_wstring(item.paths.size()-1);
        return label;
    }
    if (item.text.empty()) return tr(L"PNG 图片",L"PNG image");
    auto preview=wide(item.text);
    const auto size=std::min<size_t>(preview.size(),44);
    preview.resize(size);
    if (!preview.empty() && preview.back()>=0xD800 && preview.back()<=0xDBFF) preview.pop_back();
    for (auto& ch:preview) if (ch<32 || ch==0x2028 || ch==0x2029) ch=L' ';
    return preview;
}
namespace {
using Rect=D2D1_RECT_F;
constexpr int width=504,height=464;
constexpr int installId=1,removeId=2,devices=3,refresh=4,record=5,save=6,off=7,reset=8,
    cancel=9,sendId=10,up=11,down=12,clipboardId=13,first=100;
struct Color {
    unsigned bg,panel,ink,muted,line,accent,tint,button,hoverButton,onButton,good,bad;
};
constexpr Color day{0xf5f5f5,0xffffff,0x171717,0x606060,0xdadada,0x121212,0xeaeaea,
                    0x101010,0x363636,0xffffff,0x097750,0xb12932};
constexpr Color night{0x101010,0x1e1e1e,0xf5f5f5,0xbcbcbc,0x404040,0xffffff,0x373737,
                      0xfafafa,0xdcdcdc,0x101010,0x70daac,0xff9299};
bool isDark() {
    DWORD light=1,n=sizeof light;
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&n);
    return !light;
}
wstring keyLabel(DWORD code) {
    if (!code) return tr(L"已停用",L"Disabled");
    wstring s;
    if (code&MOD_CONTROL) s+=L"Ctrl  +  ";
    if (code&MOD_ALT) s+=L"Alt  +  ";
    if (code&MOD_SHIFT) s+=L"Shift  +  ";
    if (HIWORD(code)>=VK_F1) s+=L"F"+std::to_wstring(HIWORD(code)-VK_F1+1);
    else s+=wchar_t(HIWORD(code));
    return s;
}
struct Canvas {
    ComPtr<ID2D1Factory> factory;
    ComPtr<IDWriteFactory> write;
    ComPtr<ID2D1DCRenderTarget> dc;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<IDWriteTextFormat> fonts[6][2];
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
    enum Style { Small,Body,Medium,Heading,Title,Symbol };
    void text(const wstring& s,Rect r,unsigned color,Style style=Body,bool center=false) {
        auto& font=fonts[style][center];
        if (!font) {
            constexpr float sizes[]={13,14,14,16,23,17};
            check(write->CreateTextFormat(style==Symbol?L"Segoe MDL2 Assets":chinese?L"Microsoft YaHei UI":L"Segoe UI",
                nullptr,(style>=Medium && style<=Title)?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,sizes[style],chinese?L"zh-CN":L"en-US",&font));
            font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            if (center) font->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            ComPtr<IDWriteInlineObject> mark;
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
            if (SUCCEEDED(write->CreateEllipsisTrimmingSign(font.Get(),&mark))) font->SetTrimming(&trim,mark.Get());
        }
        dc->DrawText(s.c_str(),s.size(),font.Get(),r,paint(color),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    void logo(const Color& colors) {
        box({24,23,72,71},13,colors.button);
        line(34,42,60,42,colors.onButton,3);
        line(53,34,61,43,colors.onButton,3);
        line(36,52,62,52,colors.onButton,3);
        line(43,60,35,51,colors.onButton,3);
    }
};
struct Result { Network net; bool failed=false; std::atomic_bool ready=false; };
struct Area { int id; Rect r; };
struct Window:Canvas {
    HWND hwnd=nullptr;
    UINT dpi=96;
    bool dark=isDark(),active=installed(),open=false,editing=false,invalid=false;
    DWORD code=hotkey();
    const Payload* item=nullptr;
    vector<Area> hits;
    std::shared_ptr<Result> query;
    vector<Peer> rows;
    int index=0,offset=0,hover=0,pressed=0,focus=0;
    string selected;
    wstring hint;
    Color c=day;
    bool picker() const { return item!=nullptr; }
    void bindingHint() {
        if (picker() || !active) return;
        auto w=FindWindowExW(HWND_MESSAGE,nullptr,L"TailBridge.Receiver",shortcutName);
        DWORD_PTR result=0;
        if (!w || !SendMessageTimeoutW(w,WM_APP+3,0,0,SMTO_ABORTIFHUNG,500,&result)) {
            invalid=true;
            hint=tr(L"未检测到接收器，请点重新安装。",L"Receiver unavailable. Choose Reinstall.");
        } else if (!result) {
            invalid=true;
            hint=tr(L"快捷键已被占用，请更换组合键。",L"Shortcut in use. Choose another combination.");
        }
    }
    void repaint() { InvalidateRect(hwnd,nullptr,FALSE); }
    void theme() {
        dark=isDark();
        BOOL d=dark;
        DwmSetWindowAttribute(hwnd,20,&d,sizeof d);
        repaint();
    }
    void reload() {
        if (query) return;
        open=false;
        query=std::make_shared<Result>();
        worker([q=query,w=hwnd] {
            try { q->net=status(); }
            catch (...) { q->failed=true; }
            q->ready=true;
            PostMessageW(w,WM_APP+5,0,0);
        });
        repaint();
    }
    bool failed=false;
    void loaded() {
        if (!query || !query->ready) return;
        failed=query->failed;
        auto key=picker()?string():defaultPeer();
        rows=std::move(query->net.phones);
        query.reset();
        if (!picker()) rows.insert(rows.begin(),{"","",tr(L"每次询问",L"Ask every time")});
        index=offset=0;
        if (!key.empty()) {
            for (size_t i=1;i<rows.size();++i) if (rows[i].key==key) index=int(i);
            if (!index) {
                index=int(rows.size());
                rows.push_back({key,"",tr(L"已保存设备 · 离线",L"Saved device · offline")});
            }
        }
        repaint();
    }
    int hit(int x,int y) {
        float a=x*96.f/dpi,b=y*96.f/dpi;
        for (auto it=hits.rbegin();it!=hits.rend();++it) {
            auto r=it->r;
            if (a>=r.left && a<r.right && b>=r.top && b<r.bottom) return it->id;
        }
        return 0;
    }
    void button(int id,Rect r,const wstring& s,bool primary=false,bool enabled=true,bool flat=false,Style style=Medium) {
        if (enabled) hits.push_back({id,r});
        bool hot=enabled && (hover==id || pressed==id);
        unsigned fill=primary && enabled?(hot?c.hoverButton:c.button):hot?c.tint:flat?c.panel:!enabled?c.bg:c.panel;
        unsigned ink=!enabled?c.muted:primary?c.onButton:flat?c.accent:c.ink;
        if (primary && enabled && focus==id) {
            // Separate the keyboard focus ring from the solid button.
            box({r.left-3,r.top-3,r.right+3,r.bottom+3},11,c.bg,c.accent);
        }
        box(r,8,fill,primary?0:enabled && focus==id?c.accent:flat?0:c.line);
        text(s,r,ink,style,true);
    }
    void heading(float top,LPCWSTR symbol,LPCWSTR label) {
        text(symbol,{40,top,62,top+26},c.accent,Symbol);
        text(label,{68,top,320,top+26},c.ink,Heading);
    }
    void settingsView() {
        logo(c);
        text(title,{86,18,310,51},c.ink,Title);
        box({87,59,94,66},3.5f,active?c.good:c.muted);
        text(active?tr(L"已安装 · 登录时启动",L"Installed · Starts at sign-in"):
            tr(L"尚未安装插件",L"Plugin not installed"),{101,50,308,74},c.muted,Small);
        if (active) {
            button(installId,{310,28,400,66},tr(L"重新安装",L"Reinstall"));
            button(removeId,{408,28,484,66},tr(L"卸载",L"Uninstall"));
        } else button(installId,{368,28,484,66},tr(L"安装插件",L"Install"),true);
        box({20,94,484,234},14,c.panel,c.line);
        heading(109,L"\uE8EA",tr(L"默认发送设备",L"Default device"));
        bool ready=!query && !rows.empty();
        wstring value=ready?rows[index].name:tr(L"正在读取设备…",L"Loading devices…");
        if (ready && !rows[index].ip.empty()) value+=L"    "+wide(rows[index].ip);
        Rect field{40,146,388,188};
        box(field,8,hover==devices?c.tint:c.panel,focus==devices || open?c.accent:c.line);
        text(value,{54,146,350,188},c.ink);
        text(open?L"\uE70E":L"\uE70D",{347,146,385,188},c.muted,Symbol,true);
        if (ready) hits.push_back({devices,field});
        button(refresh,{398,146,464,188},tr(L"刷新",L"Refresh"),false,!query);
        text(failed?tr(L"无法获取设备，请检查 Tailscale 后刷新。",L"Check Tailscale and refresh the device list."):
            index?tr(L"快捷键直接发送到默认设备，离线时不发送。",L"Shortcut sends directly to this device only when online."):
            tr(L"未设置默认设备，快捷键不发送。",L"The shortcut needs a default device."),
            {40,194,466,222},failed?c.bad:c.muted,Small);
        box({20,248,484,401},14,c.panel,c.line);
        heading(265,L"\uE765",tr(L"剪贴板发送快捷键",L"Clipboard shortcut"));
        button(off,{321,262,382,294},tr(L"停用",L"Off"),false,true,true);
        button(reset,{384,262,468,294},tr(L"恢复默认",L"Reset"),false,true,true);
        Rect key{40,305,365,349};
        hits.push_back({record,key});
        box(key,8,editing?c.tint:c.panel,(editing || focus==record)?c.accent:c.line,editing?1.5f:1);
        text(editing && hint.empty()?tr(L"请按下组合键",L"Press a shortcut"):keyLabel(code),key,c.ink,Medium,true);
        button(save,{375,305,464,349},tr(L"保存",L"Save"),active);
        text(hint.empty()?(editing?tr(L"按 Ctrl 或 Alt 加字母、数字或 F1–F11，可加 Shift。",L"Ctrl or Alt + letter, digit or F1–F11. Shift is optional."):
            tr(L"点击输入框录入组合键，按 Enter 保存，Esc 取消。",L"Click to record a shortcut. Enter saves and Esc cancels.")):hint,
            {40,356,468,388},invalid?c.bad:c.muted,Small);
        text(L"\uE896",{24,412,50,450},c.accent,Symbol);
        text(tr(L"可拖到 Tailscale 托盘图标发送。",L"Drop on the Tailscale tray icon."),
            {52,412,300,450},c.muted,Small);
        button(clipboardId,{305,412,484,450},tr(L"发送剪贴板",L"Send clipboard"),false,active);
        if (open) {
            hits.clear();
            hits.push_back({devices,field});
            int count=std::min<int>(5,rows.size());
            box({40,192,388,202.f+count*38},9,c.panel,c.line);
            for (int i=0;i<count;++i) {
                int j=offset+i;
                float y=197.f+i*38;
                Rect r{45,y,383,y+38};
                hits.push_back({first+j,r});
                if (j==index || hover==first+j || focus==first+j) box(r,6,c.tint);
                text(rows[j].name,{56,y,rows[j].ip.empty()?344.f:214.f,y+38},c.ink);
                text(wide(rows[j].ip),{217,y,346,y+38},c.muted,Small);
                if (j==index) text(L"\uE73E",{350,y,375,y+38},c.accent,Symbol,true);
            }
        }
    }
    void pickerView() {
        text(tr(L"发送到手机",L"Send to phone"),{24,17,400,52},c.ink,Title);
        wstring desc;
        if (!item->paths.empty()) desc=std::to_wstring(item->paths.size())+tr(L" 个项目",L" selected");
        else desc=item->png.empty()?tr(L"剪贴板文本",L"Text"):tr(L"PNG 图片",L"PNG image");
        if (item->previewClipboard) desc=wstring(tr(L"确认剪贴板：",L"Confirm clipboard: "))+clipboardLabel(*item);
        if (item->defaultUnavailable) desc=wstring(tr(L"默认设备不可用 · ",L"Default device unavailable · "))+desc;
        else if (!item->previewClipboard) desc+=L"  ·  "+wstring(tr(L"选择一台在线设备",L"Choose an online device"));
        text(desc,{25,52,380,78},c.muted);
        button(refresh,{399,27,480,65},tr(L"刷新",L"Refresh"),false,!query);
        box({20,96,484,382},14,c.panel,c.line);
        if (query || rows.empty()) {
            text(L"\uE8EA",{30,177,474,218},c.accent,Symbol,true);
            text(query?tr(L"正在读取设备…",L"Loading devices…"):failed?tr(L"无法连接 Tailscale",L"Cannot reach Tailscale"):
                tr(L"没有在线的 Android 手机",L"No Android phones online"),{30,220,474,250},c.ink,Heading,true);
            if (!query) text(tr(L"请检查设备连接后点击刷新。",L"Check the connection and refresh."),
                {30,252,474,280},c.muted,Small,true);
        } else {
            for (int i=0;i<4 && i+offset<int(rows.size());++i) {
                auto j=i+offset;
                float y=106.f+i*67;
                Rect r{30,y,474,y+62};
                hits.push_back({first+j,r});
                if (index==j || hover==first+j || focus==first+j) box(r,9,index==j?c.tint:c.bg,index==j?c.accent:0);
                text(L"\uE8EA",{38,y,82,y+62},index==j?c.accent:c.muted,Symbol,true);
                text(rows[j].name,{84,y+4,420,y+33},c.ink,Heading);
                text(wide(rows[j].ip),{84,y+31,420,y+56},c.muted,Small);
                if (index==j) text(L"\uE73E",{427,y,465,y+62},c.accent,Symbol,true);
            }
        }
        if (rows.size()>4 && !query) {
            button(up,{22,404,62,444},L"\uE70E",false,offset>0,false,Symbol);
            button(down,{70,404,110,444},L"\uE70D",false,offset+4<int(rows.size()),false,Symbol);
        }
        button(cancel,{274,404,363,444},tr(L"取消",L"Cancel"));
        button(sendId,{373,404,484,444},tr(L"发送",L"Send"),true,!query && !rows.empty());
    }
    void draw(HDC h,RECT r) {
        c=dark?night:day;
        hits.clear();
        begin(h,r,float(dpi));
        dc->Clear(D2D1::ColorF(c.bg));
        if (picker()) pickerView(); else settingsView();
        if (FAILED(dc->EndDraw())) dc.Reset();
    }
    void edit(bool enabled) {
        editing=enabled;
        if (editing) SetPropW(hwnd,fieldName,hwnd);
        else RemovePropW(hwnd,fieldName);
    }
    void commit(DWORD value) {
        edit(false);
        invalid=!saveKey(value);
        code=hotkey();
        hint=invalid?tr(L"快捷键已被占用或无法保存，原设置已保留。",L"Shortcut unavailable. Your previous setting was kept."):
            value?tr(L"快捷键已保存。",L"Shortcut saved."):tr(L"全局快捷键已停用。",L"Global shortcut disabled.");
        focus=save;
    }
    void reveal(int i) {
        int count=picker()?4:5;
        if (i<offset) offset=i;
        if (i>=offset+count) offset=i-count+1;
        offset=std::clamp(offset,0,std::max(0,int(rows.size())-count));
    }
    void action(int id) {
        if (editing && id!=record) edit(false);
        if (open && id<first && id!=devices) { open=false; repaint(); return; }
        focus=id;
        if (id>=first && id-first<int(rows.size()) && !query) {
            if (picker()) index=id-first;
            else {
                setPeer(rows[id-first].key);
                index=id-first; open=false; focus=devices;
            }
        } else switch (id) {
        case installId: case removeId:
            if (id==removeId && MessageBoxW(hwnd,tr(L"卸载插件并清除默认设备和快捷键设置？",
                L"Uninstall and clear the default device and shortcut?"),title,MB_OKCANCEL|MB_ICONQUESTION)!=IDOK) break;
            install(id==installId);
            active=installed(); code=hotkey(); hint.clear(); invalid=false; bindingHint(); reload(); break;
        case devices:
            if (!query && !rows.empty()) {
                open=!open;
                if (open) { focus=first+index; reveal(index); }
            }
            break;
        case refresh: reload(); break;
        case clipboardId:
            if (!requestClipboard(hwnd)) {
                invalid=true;
                hint=tr(L"接收器未就绪，请稍后重试。",L"Receiver not ready. Try again shortly.");
            }
            break;
        case record: edit(true); hint.clear(); invalid=false; break;
        case save: commit(code); break;
        case off: commit(0); break;
        case reset: commit(defaultKey); break;
        case up: case down:
            offset=std::clamp(offset+(id==up?-1:1),0,std::max(0,int(rows.size())-4));
            index=std::clamp(index,offset,offset+3);
            break;
        case sendId:
            if (query || rows.empty()) break;
            selected=rows[index].key;
            DestroyWindow(hwnd); return;
        case cancel: DestroyWindow(hwnd); return;
        }
        repaint();
    }
    void recorded(DWORD value) {
        if (!editing) return;
        invalid=!value || !validKey(value);
        if (!invalid) code=value;
        hint=invalid?tr(L"请使用 Ctrl 或 Alt 加字母、数字或 F1–F11。",L"Use Ctrl or Alt with a letter, digit or F1–F11."):
            tr(L"按 Enter 保存，Esc 取消。",L"Enter saves and Esc cancels.");
        repaint();
    }
    bool key(int k) {
        if (k==VK_ESCAPE) {
            if (open) { open=false; focus=devices; }
            else if (editing || (!picker() && code!=hotkey())) {
                edit(false); code=hotkey(); hint.clear(); invalid=false;
            } else { DestroyWindow(hwnd); return true; }
        } else if (editing && k!=VK_TAB) {
            if (k==VK_RETURN) { if (!invalid) commit(code); }
            else if (k==VK_F4 && GetKeyState(VK_MENU)<0) return false;
            else if (k!=VK_CONTROL && k!=VK_MENU && k!=VK_SHIFT) {
                int mods=(GetKeyState(VK_CONTROL)<0?MOD_CONTROL:0)|(GetKeyState(VK_MENU)<0?MOD_ALT:0)|
                    (GetKeyState(VK_SHIFT)<0?MOD_SHIFT:0);
                recorded(MAKELONG(mods,k));
            }
        } else if (k==VK_TAB && !hits.empty()) {
            if (editing) edit(false);
            int i=0,count=int(hits.size());
            while (i<count && hits[i].id!=focus) ++i;
            focus=hits[(i==count?0:(i+(GetKeyState(VK_SHIFT)<0?count-1:1))%count)].id;
        } else if ((k==VK_UP || k==VK_DOWN) && !query && !rows.empty()) {
            if (!picker() && !open) action(devices);
            else {
                int i=std::clamp((picker()?index:std::max(0,focus-first))+(k==VK_DOWN?1:-1),0,int(rows.size())-1);
                if (picker()) index=i;
                focus=first+i; reveal(i);
            }
        } else if (k==VK_RETURN || k==VK_SPACE) {
            if (picker() && (focus==0 || (focus>=first && k==VK_RETURN))) action(sendId);
            else if (focus) action(focus);
            return true;
        } else return false;
        repaint(); return true;
    }
    LRESULT handle(UINT msg,WPARAM wp,LPARAM lp) {
        int x=short(LOWORD(lp)),y=short(HIWORD(lp));
        switch (msg) {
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
            repaint(); return 0;
        }
        case WM_APP+5: loaded(); return 0;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT t{sizeof t,TME_LEAVE,hwnd,0}; TrackMouseEvent(&t);
            int id=hit(x,y);
            if (hover!=id) { hover=id; repaint(); }
            SetCursor(LoadCursorW(nullptr,id?IDC_HAND:IDC_ARROW)); return 0;
        }
        case WM_MOUSELEAVE: hover=0; repaint(); return 0;
        case WM_LBUTTONDOWN:
            pressed=hit(x,y); SetCapture(hwnd); repaint(); return 0;
        case WM_LBUTTONUP: {
            int id=std::exchange(pressed,0); ReleaseCapture();
            if (id==hit(x,y)) action(id);
            return 0;
        }
        case WM_MOUSEWHEEL:
            if ((open || picker()) && !query) {
                offset=std::clamp(offset+(short(HIWORD(wp))>0?-1:1),0,std::max(0,int(rows.size())-(picker()?4:5)));
                if (picker()) index=std::clamp(index,offset,offset+3);
                else focus=first+offset;
                repaint();
            }
            return 0;
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
            if (key(int(wp))) return 0;
            break;
        case WM_APP+2: recorded(DWORD(wp)); return 0;
        case WM_KILLFOCUS: open=false; repaint(); return 0;
        case WM_DESTROY: edit(false); return 0;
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
string dialog(const Payload* item) {
    Window state;
    state.item=item;
    WNDCLASSW cls{};
    cls.lpfnWndProc=proc; cls.hInstance=GetModuleHandleW(nullptr);
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.hIcon=LoadIconW(cls.hInstance,MAKEINTRESOURCEW(101));
    cls.lpszClassName=L"TailBridge.UI";
    RegisterClassW(&cls);
    POINT pt{}; GetCursorPos(&pt);
    MONITORINFO mon{sizeof mon};
    GetMonitorInfoW(MonitorFromPoint(pt,MONITOR_DEFAULTTOPRIMARY),&mon);
    auto r=mon.rcWork;
    DWORD style=WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
    auto hwnd=CreateWindowExW(0,cls.lpszClassName,item?tr(L"TailBridge · 发送",L"TailBridge · Send"):
        tr(L"TailBridge · 设置",L"TailBridge · Settings"),style,r.left,r.top,1,1,nullptr,nullptr,cls.hInstance,&state);
    require(hwnd);
    state.dpi=GetDpiForWindow(hwnd);
    RECT box{0,0,MulDiv(width,state.dpi,96),MulDiv(height,state.dpi,96)};
    AdjustWindowRectExForDpi(&box,style,FALSE,0,state.dpi);
    int w=box.right-box.left,h=box.bottom-box.top;
    SetWindowPos(hwnd,HWND_TOP,(r.left+r.right-w)/2,(r.top+r.bottom-h)/2,w,h,SWP_NOACTIVATE);
    state.theme(); state.bindingHint(); state.reload();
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
    return state.selected;
}
// Used only by the offline test executable, with synthetic device names.
void preview(HDC h,RECT r,UINT dpi,bool dark,bool picker) {
    Window w;
    Payload item;
    item.paths={L"a",L"b",L"c"};
    w.item=picker?&item:nullptr;
    w.active=true; w.dpi=dpi; w.dark=dark; w.code=defaultKey;
    w.rows={{"1","100.64.0.15",L"Pixel 9 Pro"},{"2","100.64.0.24",L"Xiaomi 15 Ultra"},
            {"3","100.64.0.32",L"Galaxy S25"}};
    if (!picker) {
        w.rows.insert(w.rows.begin(),{"","",tr(L"每次询问",L"Ask every time")});
        w.index=1;
    }
    w.draw(h,r);
}
}
