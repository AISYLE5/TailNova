// SPDX-License-Identifier: BSD-3-Clause
// Pixel-independent drawing for native, focusable sharing controls. No web runtime.
struct DriveSurface {
    visual::Canvas g;
    using Rect = visual::Rect;
    using P = D2D1_POINT_2F;
    ComPtr<IDWriteTextFormat> type[7];
    enum Face { Micro, Caption, Body, Strong, Action, Head, Brand };
    void text(const wstring& value, Rect r, unsigned color, Face face=Body, bool wrap=false,
              DWRITE_TEXT_ALIGNMENT align=DWRITE_TEXT_ALIGNMENT_LEADING) {
        auto &font=type[face];
        if (!font) {
            constexpr float sizes[]={11,13,14,15,19,29,17};
            check(g.write->CreateTextFormat(chinese?L"Microsoft YaHei UI":L"Segoe UI",
                  nullptr,face==Caption||face==Body?DWRITE_FONT_WEIGHT_NORMAL:DWRITE_FONT_WEIGHT_SEMI_BOLD,
                  DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,sizes[face],chinese?L"zh-CN":L"en-US",&font));
        }
        font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        font->SetWordWrapping(wrap?DWRITE_WORD_WRAPPING_WRAP:DWRITE_WORD_WRAPPING_NO_WRAP);
        font->SetTextAlignment(align);
        g.dc->DrawText(value.c_str(),(UINT32)value.size(),font.Get(),r,g.paint(color),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    void shape(std::initializer_list<P> pts,unsigned fill,unsigned stroke,float weight=1.4f){
        if (pts.size()<3) return;
        ComPtr<ID2D1PathGeometry> geo; ComPtr<ID2D1GeometrySink> sink;
        check(g.factory->CreatePathGeometry(&geo));check(geo->Open(&sink));
        auto it=pts.begin();sink->BeginFigure(*it++,D2D1_FIGURE_BEGIN_FILLED);
        for(;it!=pts.end();++it)sink->AddLine(*it);
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);check(sink->Close());
        g.dc->FillGeometry(geo.Get(),g.paint(fill));
        g.dc->DrawGeometry(geo.Get(),g.paint(stroke),weight);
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
    void illustration(bool remote,float x,float y,unsigned panel,unsigned soft,unsigned line,unsigned ink){
        if(!remote){
            // Two offset sheets and an open folder, drawn at their final scale.
            g.box({x+11,y+10,x+57,y+47},5,soft,line);
            g.box({x+18,y+4,x+64,y+44},5,panel,line);
            g.line(x+27,y+13,x+52,y+13,line,1.4f);g.line(x+27,y+19,x+45,y+19,line,1.4f);
            shape({{x+4,y+23},{x+22,y+23},{x+28,y+29},{x+67,y+29},{x+60,y+57},{x+3,y+57}},soft,ink,1.7f);
        }else{
            g.box({x+3,y+6,x+47,y+39},5,panel,line);
            g.line(x+23,y+39,x+23,y+45,line,2);g.line(x+14,y+45,x+32,y+45,line,2);
            g.box({x+23,y+24,x+70,y+52},4,soft,ink,1.6f);
            g.line(x+44,y+53,x+44,y+58,ink,1.5f);g.line(x+35,y+58,x+54,y+58,ink,1.5f);
        }
    }
    void draw(HWND window,const DRAWITEMSTRUCT& p,const visual::Color& c,bool wide,bool remote,bool mounts,
              bool hero,const wstring& detail) {
        const UINT dpi=GetDpiForWindow(window);
        g.begin(p.hDC,p.rcItem,float(dpi?dpi:96));
        auto finish=Finally{[&]{if(FAILED(g.dc->EndDraw())){g.brush.Reset();g.dc.Reset();}}};
        const auto dim=g.dc->GetSize(); const float w=dim.width,h=dim.height;
        const int id=p.CtlID; bool night=c.bg==0,down=p.itemState&ODS_SELECTED,disabled=p.itemState&ODS_DISABLED;
        unsigned bg=c.bg,fg=c.ink,mut=c.muted,rail=night?0x101010:0xf6f6f6,
            soft=night?0x202020:0xf0f0f0, hair=night?0x393939:0xe0e0e0;
        bool nav=id==TD_LOCAL_TAB||id==TD_REMOTE_TAB;
        bool onRail=wide&&(nav||id==TD_PRODUCT||id==TD_REFRESH||id==TD_RAIL_CAP);
        g.dc->Clear(D2D1::ColorF(onRail?rail:bg));
        if(w<2 || h<2)return;
        wchar_t buf[768]{}; GetWindowTextW(p.hwndItem,buf,768); wstring label=buf;
        float middle=h/2;
        if(id==TD_PRODUCT){
            g.box({1,middle-13,27,middle+13},8,soft);
            const float x=7,y=middle-6;
            for(int i=0;i<3;i++)for(int j=0;j<3;j++){
                if(i+j==0||i+j==4)continue;
                g.dc->FillEllipse(D2D1::Ellipse({x+i*5.0f+2,y+j*5.0f+1},1.65f,1.65f),g.paint(fg));}
            text(label,{35,0,w,h},fg,Brand);
        }else if(id==TD_RAIL_CAP||id==TD_KICKER)text(label,{2,0,w,h},mut,Micro);
        else if(nav){
            bool active=remote==(id==TD_REMOTE_TAB);
            if(active||down)g.box({1,1,w-1,h-1},9,night?0x2a2a2a:0xe8e8e8);
            pict(id,12,middle-9,active?fg:mut);text(label,{39,0,w-5,h},active?fg:mut,active?Strong:Body);
        }else if(id==TD_TITLE||id==TD_FORM_TITLE)text(label,{0,0,w,h},fg,Head);
        else if(id==TD_HINT||id==TD_NET_HINT||id==TD_INTRO_BODY||id==TD_STEP_NODE||id==TD_STEP_GRANT)text(label,{0,0,w,h},mut,Caption,true);
        else if(id==TD_INTRO||id==TD_OWN||id==TD_NETWORK)text(label,{0,0,w,h},fg,Strong);
        else if(id==TD_RULE)g.line(0,.5f,w,.5f,hair);
        else if(id==TD_MESSAGE)text(label,{0,0,w,h},mut,Caption,true);
        else if((id==TD_SHARE||id==TD_OPEN)&&hero) {
            g.box({1,1,w-1,h-1},15,down?soft:bg,hair);
            float art=w>330?85:62;
            if(w>330)illustration(id==TD_OPEN,15,middle-30,bg,soft,hair,fg);
            else {g.box({13,middle-18,49,middle+18},11,soft);pict(id,22,middle-9,fg);}
            text(label,{art+8,middle-29,w-40,middle+2},disabled?mut:fg,Action);
            text(detail,{art+8,middle+2,w-39,std::min(h-4,middle+36)},mut,Caption,true);
            pict(TD_OPEN,w-29,middle-9,fg);
        }else if(id==TD_MAP_LABEL){
            pict(id,3,middle-9,mut);text(label,{30,0,w-25,h},fg,Body);
            float cy=middle+(mounts?2:-2);g.line(w-17,cy,w-12,cy+(mounts?-5:5),mut,1.4f);g.line(w-12,cy+(mounts?-5:5),w-7,cy,mut,1.4f);
        }else if(id==TD_CONSOLE||id==TD_REFRESH){
            if(down)g.box({1,1,w-1,h-1},8,soft);
            if(id==TD_REFRESH){pict(id,6,middle-9,mut);text(label,{32,0,w,h},mut,Body);}
            else{text(label,{2,0,w-20,h},fg,Body,false,DWRITE_TEXT_ALIGNMENT_TRAILING);pict(id,w-18,middle-9,fg);}
        }else {
            g.box({1,1,w-1,h-1},8,down?soft:bg,hair);
            text(label,{7,0,w-7,h},disabled?mut:fg,Body,false,DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        if((p.itemState&ODS_FOCUS)&&!(p.itemState&ODS_NOFOCUSRECT)){
            g.dc->DrawRoundedRectangle(D2D1::RoundedRect({2.5f,2.5f,w-2.5f,h-2.5f},7,7),g.paint(fg),1.25f);
        }
    }
};
