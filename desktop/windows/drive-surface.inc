// SPDX-License-Identifier: BSD-3-Clause
// Pixel-independent drawing for native, focusable sharing controls. No web runtime.
struct DriveSurface {
    visual::Canvas g;
    using Rect = visual::Rect;
    ComPtr<IDWriteTextFormat> type[7];
    enum Face { Micro, Caption, Body, Strong, Action, Head, Brand };
    void text(const wstring& value, Rect r, unsigned color, Face face=Body, bool wrap=false,
              DWRITE_TEXT_ALIGNMENT align=DWRITE_TEXT_ALIGNMENT_LEADING,UINT32 underline=0) {
        auto &font=type[face];
        if (!font) {
            constexpr float sizes[]={11,12,13,14,16,16,16};
            check(g.write->CreateTextFormat(chinese?L"Microsoft YaHei UI":L"Segoe UI",
                  nullptr,face==Caption||face==Body?DWRITE_FONT_WEIGHT_NORMAL:DWRITE_FONT_WEIGHT_SEMI_BOLD,
                  DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,sizes[face],chinese?L"zh-CN":L"en-US",&font));
            if(face==Caption||face==Strong){
                ComPtr<IDWriteInlineObject> ellipsis;
                check(g.write->CreateEllipsisTrimmingSign(font.Get(),&ellipsis));
                DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,face==Caption?UINT32(L'\\'):0u,1};
                check(font->SetTrimming(&trim,ellipsis.Get()));
            }
        }
        font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        font->SetWordWrapping(wrap?DWRITE_WORD_WRAPPING_WRAP:DWRITE_WORD_WRAPPING_NO_WRAP);
        font->SetTextAlignment(align);
        if(underline){
            ComPtr<IDWriteTextLayout> layout;
            check(g.write->CreateTextLayout(value.c_str(),(UINT32)value.size(),font.Get(),r.right-r.left,r.bottom-r.top,&layout));
            check(layout->SetUnderline(TRUE,DWRITE_TEXT_RANGE{0,underline}));
            g.dc->DrawTextLayout(D2D1::Point2F(r.left,r.top),layout.Get(),g.paint(color),D2D1_DRAW_TEXT_OPTIONS_CLIP);return;
        }
        g.dc->DrawText(value.c_str(),(UINT32)value.size(),font.Get(),r,g.paint(color),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    static bool stackActions(float width){return width<382;}
    static Rect renameBox(float w,float h){
        return h>80?Rect{12,h-34,w/2-4,h-6}:Rect{w-168,h/2-16,w-100,h/2+16};
    }
    static Rect stopBox(float w,float h){
        return h>80?Rect{w/2+4,h-34,w-12,h-6}:Rect{w-96,h/2-16,w-8,h/2+16};
    }
    void fileRow(HWND window,const DRAWITEMSTRUCT& d,const visual::Color& c,const wstring& name,const wstring& path,int hot,bool editing=false){
        auto dpi=GetDpiForWindow(window);g.begin(d.hDC,d.rcItem,float(dpi?dpi:96));
        auto finish=Finally{[&]{if(FAILED(g.dc->EndDraw())){g.brush.Reset();g.dc.Reset();}}};
        auto size=g.dc->GetSize();float w=size.width,h=size.height;
        bool selected=d.itemState&ODS_SELECTED,disabled=!IsWindowEnabled(d.hwndItem),stack=h>80;
        float mid=stack?28:h/2;
        g.dc->Clear(D2D1::ColorF(c.panel));
        if(selected&&!editing)g.box({1,2,w-1,h-2},10,c.tint);
        if(d.itemID)g.line(54,0,w-12,0,c.line);
        g.box({11,mid-16,43,mid+16},8,selected&&!editing?c.panel:c.tint);
        g.icon(ui::Icon::Folder,18,mid-9,c.accent);
        if(editing)return;
        float tail=stack?w-12:renameBox(w,h).left-8;
        text(name,{54,mid-22,tail,mid},c.ink,Strong);
        text(path,{54,mid,tail,mid+20},c.muted,Caption);
        auto rename=renameBox(w,h),stop=stopBox(w,h);
        if(hot)g.box(hot==TD_RENAME?rename:stop,7,selected?c.panel:c.subtle);
        text(ui::share::rename.get(),rename,disabled?c.muted:c.accent,Body,false,DWRITE_TEXT_ALIGNMENT_CENTER);
        text(ui::share::stop.get(),stop,disabled?c.muted:hot==TD_REMOVE?c.bad:c.muted,Body,false,DWRITE_TEXT_ALIGNMENT_CENTER);
        if(desktopFocusCue(d.hwndItem,d.itemState))g.dc->DrawRoundedRectangle(
            D2D1::RoundedRect({2,3,w-2,h-3},12,12),g.paint(c.focus),1.5f);
    }
    void draw(HWND window,const DRAWITEMSTRUCT& p,const visual::Color& c) {
        const UINT dpi=GetDpiForWindow(window);
        g.begin(p.hDC,p.rcItem,float(dpi?dpi:96));
        auto finish=Finally{[&]{if(FAILED(g.dc->EndDraw())){g.brush.Reset();g.dc.Reset();}}};
        const auto dim=g.dc->GetSize(); const float w=dim.width,h=dim.height;
        const int id=p.CtlID; bool down=p.itemState&ODS_SELECTED,disabled=p.itemState&ODS_DISABLED;
        unsigned bg=c.bg,fg=c.ink,mut=c.muted,
            soft=c.subtle, hair=c.line;
        bool inlineHint=id==TD_EDITOR_HINT&&IsWindowVisible(GetDlgItem(window,TD_SHARE));
        g.dc->Clear(D2D1::ColorF((id==TD_EDITOR_HINT&&!inlineHint)||id==TD_EMPTY||id==TD_COPY_WEBDAV||id==TD_NET_HINT||id==TD_LABEL||id==TD_CONFIRM_EDIT||id==TD_CANCEL_EDIT?c.panel:bg));
        if(w<2 || h<2)return;
        wchar_t buf[768]{}; GetWindowTextW(p.hwndItem,buf,768); wstring label=buf;
        float middle=h/2;
        if(id==TD_PRODUCT){
            g.box({1,middle-13,27,middle+13},(h-2)/2,soft);
            const float x=7,y=middle-6;
            for(int i=0;i<3;i++)for(int j=0;j<3;j++){
                if(i+j==0||i+j==4)continue;
                g.dc->FillEllipse(D2D1::Ellipse({x+i*5.0f+2,y+j*5.0f+1},1.65f,1.65f),g.paint(fg));}
            text(label,{35,0,w,h},fg,Brand);
        }else if(id==TD_RAIL_CAP||id==TD_KICKER)text(label,{2,0,w,h},mut,Micro);
        else if(id==TD_TITLE)text(label,{0,0,w,h},fg,Head);
        else if(id==TD_LABEL)text(label,{0,0,w,h},fg,Strong);
        else if(id==TD_EMPTY){
            g.box({0,middle-16,32,middle+16},8,c.tint);
            g.icon(ui::Icon::Folder,7,middle-9,c.accent);
            text(label,{42,4,w,h/2+1},fg,Strong,true);
            if(label==ui::share::noFolders.get())text(ui::share::emptyHint.get(),{42,h/2-1,w,h-4},mut,Caption,true);
        }else if(id==TD_NET_HINT){
            float at=chinese?110:120;
            if(w<at+(chinese?78:104)){label=L"WebDAV";at=76;}
            text(label,{0,0,at-8,h},fg,Strong);
            g.dc->FillEllipse(D2D1::Ellipse({at,middle},3,3),g.paint(c.good));
            text(ui::share::accessEnabled.get(),{at+9,0,w,h},c.good,Caption);
        }else if(id==TD_EDITOR_HINT){
            text(label,{0,0,w,h},c.bad,Caption,true);
        }
        else if(id==TD_INTRO||id==TD_OWN)text(label,{0,0,w,h},fg,Strong);
        else if(id==TD_RULE)g.line(0,.5f,w,.5f,hair);
        else if(id==TD_MESSAGE)text(label,{0,0,w,h},mut,Caption,true);
        else if(id==TD_SHARE||id==TD_COPY_WEBDAV){
            bool primary=id==TD_SHARE;
            g.box({1,1,w-1,h-1},8,disabled?c.bg:primary?(down?c.pressed:c.button):down?c.tint:c.bg,c.line);
            auto ink=disabled?mut:primary?c.onButton:fg;
            g.icon(primary?ui::Icon::Add:ui::Icon::Copy,10,middle-9,ink);
            text(label,{34,0,w-5,h},ink,Body);
        }else if(id==TD_SETUP_NOTE){text(label,{0,0,w,h},fg,Body,true);
        }else if(id==TD_CONSOLE){text(label,{0,0,w,h},fg,Body,true,DWRITE_TEXT_ALIGNMENT_LEADING,(UINT32)label.size());
        }else if(id==TD_CONFIRM_EDIT||id==TD_CANCEL_EDIT){
            bool danger=id==TD_CONFIRM_EDIT&&label==ui::share::confirmStop.get();
            bool primary=id==TD_CONFIRM_EDIT&&!danger;
            g.box({1,1,w-1,h-1},8,disabled?c.bg:primary?(down?c.pressed:c.button):down?c.tint:c.bg,c.line);
            text(label,{6,0,w-6,h},disabled?mut:danger?c.bad:primary?c.onButton:c.ink,Strong,false,DWRITE_TEXT_ALIGNMENT_CENTER);
        }else {
            g.box({1,1,w-1,h-1},(h-2)/2,down?c.tint:c.panel);
            text(label,{7,0,w-7,h},disabled?mut:fg,Body,false,DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        if(desktopFocusCue(p.hwndItem,p.itemState)){
            g.dc->DrawRoundedRectangle(D2D1::RoundedRect({2.5f,2.5f,w-2.5f,h-2.5f},7,7),g.paint(c.focus),1.5f);
        }
    }
};
