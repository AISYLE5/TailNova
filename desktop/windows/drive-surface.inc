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
            constexpr float sizes[]={11,12,13,14,16,19,16};
            check(g.write->CreateTextFormat(chinese?L"Microsoft YaHei UI":L"Segoe UI",
                  nullptr,face==Caption||face==Body?DWRITE_FONT_WEIGHT_NORMAL:DWRITE_FONT_WEIGHT_SEMI_BOLD,
                  DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,sizes[face],chinese?L"zh-CN":L"en-US",&font));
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
    void pict(int id,float x,float y,unsigned ink) {
        auto line=[&](float a,float b,float c,float d){g.line(x+a,y+b,x+c,y+d,ink,1.55f);};
        auto rect=[&](float a,float b,float c,float d,float rad){
            g.dc->DrawRoundedRectangle(D2D1::RoundedRect({x+a,y+b,x+c,y+d},rad,rad),g.paint(ink),1.55f);};
        if(id==TD_LOCAL_TAB){rect(1,2,17,13,2);line(9,13,9,16);line(5,16,13,16);}
        else if(id==TD_REMOTE_TAB){rect(1,1,12,10,2);rect(8,8,18,17,2);}
        else if(id==TD_REFRESH){g.dc->DrawEllipse(D2D1::Ellipse({x+9,y+9},6,6),g.paint(ink),1.5f);
            line(14,2,14,7);line(14,7,9,7);}
        else if(id==TD_CONSOLE){line(4,14,14,4);line(7,4,14,4);line(14,4,14,11);}
        else if(id==TD_MAP_LABEL){rect(1,4,17,15,3);line(4,11,14,11);}
        else if(id==TD_SHARE){line(3,9,15,9);line(9,3,9,15);}
        else {line(2,9,15,9);line(10,4,15,9);line(10,14,15,9);}
    }
    void fileRow(HWND window,const DRAWITEMSTRUCT& d,const visual::Color& c,const wstring& name,const wstring& path,bool actions){
        auto dpi=GetDpiForWindow(window);g.begin(d.hDC,d.rcItem,float(dpi?dpi:96));
        auto finish=Finally{[&]{if(FAILED(g.dc->EndDraw())){g.brush.Reset();g.dc.Reset();}}};
        auto size=g.dc->GetSize();float w=size.width,h=size.height,mid=h/2;bool selected=d.itemState&ODS_SELECTED;
        g.dc->Clear(D2D1::ColorF(c.bg));
        g.box({1,2,w-1,h-2},13,selected?c.tint:c.panel);
        g.box({11,mid-16,43,mid+16},10,c.bg);
        g.folder(18,mid-9,c.muted);
        float tail=w-(actions?55.f:37.f);
        text(name,{54,path.empty()?0.f:4.f,tail,path.empty()?h:mid+2},c.ink,Strong);
        if(!path.empty())text(path,{54,mid-1,tail,h-4},c.muted,Caption);
        if(actions){
            g.box({w-40,mid-14,w-12,mid+14},10,c.bg);
            for(int i=-1;i<=1;i++)g.dc->FillEllipse(D2D1::Ellipse({w-26+i*4.5f,mid},1.25f,1.25f),g.paint(c.ink));
        }else{g.line(w-24,mid-4,w-20,mid,c.muted,1.5f);g.line(w-20,mid,w-24,mid+4,c.muted,1.5f);}
        if(desktopFocusCue(d.hwndItem,d.itemState))g.dc->DrawRoundedRectangle(
            D2D1::RoundedRect({2,3,w-2,h-3},12,12),g.paint(c.ink),1.5f);
    }
    void draw(HWND window,const DRAWITEMSTRUCT& p,const visual::Color& c,bool remote,bool mounts) {
        const UINT dpi=GetDpiForWindow(window);
        g.begin(p.hDC,p.rcItem,float(dpi?dpi:96));
        auto finish=Finally{[&]{if(FAILED(g.dc->EndDraw())){g.brush.Reset();g.dc.Reset();}}};
        const auto dim=g.dc->GetSize(); const float w=dim.width,h=dim.height;
        const int id=p.CtlID; bool night=c.bg==0,down=p.itemState&ODS_SELECTED,disabled=p.itemState&ODS_DISABLED;
        unsigned bg=c.bg,fg=c.ink,mut=c.muted,
            soft=night?0x202020:0xf0f0f0, hair=night?0x393939:0xe0e0e0;
        bool nav=id==TD_LOCAL_TAB||id==TD_REMOTE_TAB;
        g.dc->Clear(D2D1::ColorF(bg));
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
        else if(nav){
            bool active=remote==(id==TD_REMOTE_TAB);
            if(active||down)g.box({1,1,w-1,h-1},(h-2)/2,night?0x2a2a2a:0xefefef);
            if(w<141)text(label,{4,0,w-4,h},active?fg:mut,active?Strong:Body,false,DWRITE_TEXT_ALIGNMENT_CENTER);
            else{pict(id,12,middle-9,active?fg:mut);text(label,{39,0,w-5,h},active?fg:mut,active?Strong:Body);}
        }else if(id==TD_TITLE||id==TD_FORM_TITLE)text(label,{0,0,w,h},fg,Head);
        else if(id==TD_EMPTY){
            g.box({1,1,w-1,h-1},15,c.panel);text(label,{13,4,w-13,h/2+1},fg,Strong,true);
            if(label==ui::share::noFolders.get())text(ui::share::emptyHint.get(),{13,h/2-1,w-13,h-4},mut,Caption,true);
        }else if(id==TD_HINT||id==TD_NET_HINT)text(label,{0,0,w,h},mut,Caption,true);
        else if(id==TD_INTRO||id==TD_OWN||id==TD_NETWORK)text(label,{0,0,w,h},fg,Strong);
        else if(id==TD_RULE)g.line(0,.5f,w,.5f,hair);
        else if(id==TD_MESSAGE)text(label,{0,0,w,h},mut,Caption,true);
        else if(id==TD_SHARE||id==TD_OPEN){
            g.box({1,1,w-1,h-1},(h-2)/2,down?c.tint:c.panel);
            pict(id,10,middle-9,disabled?mut:fg);
            text(label,{34,0,w-5,h},disabled?mut:fg,Strong);
        }else if(id==TD_SETUP_NOTE){text(label,{0,0,w,h},fg,Body,true);
        }else if(id==TD_CONSOLE){text(label,{0,0,w,h},fg,Body,true,DWRITE_TEXT_ALIGNMENT_LEADING,(UINT32)label.size());
        }else if(id==TD_MAP_LABEL){
            pict(id,3,middle-9,mut);text(label,{30,0,w-25,h},fg,Body);
            float cy=middle+(mounts?2:-2);g.line(w-17,cy,w-12,cy+(mounts?-5:5),mut,1.4f);g.line(w-12,cy+(mounts?-5:5),w-7,cy,mut,1.4f);
        }else if(id==TD_REFRESH){
            if(down)g.box({1,1,w-1,h-1},(h-2)/2,soft);
            if(w<66)pict(id,w/2-9,middle-9,mut);else{pict(id,6,middle-9,mut);text(label,{32,0,w,h},mut,Body);}
        }else {
            g.box({1,1,w-1,h-1},(h-2)/2,down?c.tint:c.panel);
            text(label,{7,0,w-7,h},disabled?mut:fg,Body,false,DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        if(desktopFocusCue(p.hwndItem,p.itemState)){
            g.dc->DrawRoundedRectangle(D2D1::RoundedRect({2.5f,2.5f,w-2.5f,h-2.5f},7,7),g.paint(fg),1.25f);
        }
    }
};
