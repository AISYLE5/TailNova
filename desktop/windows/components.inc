// SPDX-License-Identifier: BSD-3-Clause
    void button(int id,Rect r,const wstring& s,bool primary=false,bool enabled=true,bool flat=false,
                Style style=Medium,bool danger=false) {
        if (enabled) hits.push_back({id,r,s});
        if(r.bottom+4<scroll||r.top-4>scroll+viewport)return;
        bool hot=enabled && (hover==id || pressed==id);
        unsigned fill=primary?(enabled?(hot?c.hoverButton:c.button):c.tint):hot?c.tint:c.panel;
        unsigned ink=!enabled?c.muted:primary?c.onButton:danger?c.bad:flat?c.accent:c.ink;
        if (primary && enabled && focused(id)) box({r.left-3,r.top-3,r.right+3,r.bottom+3},11,c.bg,c.focus);
        if(!primary&&!flat)fill=hot?c.tint:c.bg;
        if(danger&&hot)fill=blend(c.panel,c.bad,0.1f);
        if(enabled&&pressed==id)fill=primary?c.pressed:blend(fill,ink,0.12f);
        box(r,8,fill,enabled&&focused(id)?c.focus:highContrast?c.line:0);
        if(id==clipboardId||id==filesId){
            auto symbol=id==clipboardId?ui::Icon::Clipboard:ui::Icon::File;
            auto format=textFormat(style,0);
            ComPtr<IDWriteTextLayout> layout;
            check(write->CreateTextLayout(s.c_str(),UINT32(s.size()),format,r.right-r.left-24,r.bottom-r.top,&layout));
            DWRITE_TEXT_METRICS metrics{};
            check(layout->GetMetrics(&metrics));
            float x=(r.left+r.right-metrics.width-24)/2;
            icon(symbol,x,(r.top+r.bottom)/2-9,ink);
            dc->DrawTextLayout({x+24,r.top},layout.Get(),paint(ink),D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }else text(s,r,ink,style,true);
    }
    void toggle(int id,Rect r,bool on,bool enabled=true) {
        float travel=amount(id,on);
        auto track=blend(c.line,c.button,travel);
        box(r,11,enabled?track:blend(track,c.panel,.55f));
        float cx=r.left+11+(r.right-r.left-22)*travel;
        box({cx-8,r.top+3,cx+8,r.bottom-3},8,on?c.onButton:c.panel,on?0:c.muted);
    }
    void group(const ui::Label& title,int y){
        text(title.get(),{pad+2,float(y),right,float(y+ui::groupTitleHeight-4)},c.muted,Medium);
    }
    void card(int y,int height){cardTop=y;box({pad,float(y),right,float(y+height)},10,c.panel,c.line);}
    void iconTile(ui::Icon symbol,float x,float cy,bool enabled){
        box({x,cy-16,x+32,cy+16},8,enabled?c.tint:c.subtle);
        icon(symbol,x+7,cy-9,enabled?c.accent:c.muted);
    }
    bool showRowIcons=true;
    void rowIcon(ui::Control control,float y,int height,bool enabled=true){
        if(!showRowIcons)return;
        iconTile(ui::controlIcon(control),pad+(compact?8:12),y+height/2.f,enabled);
    }
