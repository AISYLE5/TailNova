// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include "../common/theme.hpp"
#include "../common/icons.hpp"
#include <d2d1.h>
#include <dwrite.h>

namespace tn::visual {
using Rect=D2D1_RECT_F;
using Color=ui::Palette;
inline constexpr Color day=ui::light,night=ui::dark;
inline bool isDark() {
    DWORD light=1,n=sizeof light;
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&n);
    return !light;
}
inline bool contrastMode(){
    HIGHCONTRASTW hc{sizeof hc};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof hc,&hc,0)&&(hc.dwFlags&HCF_HIGHCONTRASTON);
}
inline bool animationsEnabled(){
    BOOL enabled=FALSE;
    return !contrastMode()&&SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0)&&enabled;
}
inline unsigned systemRole(int index){
    COLORREF c=GetSysColor(index);
    return (unsigned(GetRValue(c))<<16)|(unsigned(GetGValue(c))<<8)|unsigned(GetBValue(c));
}
inline Color palette(bool dark){
    if(!contrastMode())return dark?night:day;
    auto bg=systemRole(COLOR_WINDOW),fg=systemRole(COLOR_WINDOWTEXT),sel=systemRole(COLOR_HIGHLIGHT);
    return {bg,bg,fg,fg,fg,fg,systemRole(COLOR_BTNFACE),sel,sel,systemRole(COLOR_HIGHLIGHTTEXT),fg,fg,bg,fg,sel,bg,fg,bg};
}
inline wstring keyLabel(DWORD code) {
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
    ComPtr<IDWriteTextFormat> fonts[6][3];
    ComPtr<ID2D1StrokeStyle> iconStroke;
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
        dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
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
    void icon(ui::Icon symbol,float x,float y,unsigned color){
        if(!iconStroke){
            auto style=D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND,D2D1_CAP_STYLE_ROUND);
            check(factory->CreateStrokeStyle(style,nullptr,0,&iconStroke));
        }
        auto ink=paint(color);
        ui::drawIcon(symbol,[&](float a,float b,float c,float d){
            dc->DrawLine({x+a,y+b},{x+c,y+d},ink,1.5f,iconStroke.Get());
        },[&](float a,float b,float c,float d,float radius){
            dc->DrawRoundedRectangle(D2D1::RoundedRect({x+a,y+b,x+c,y+d},radius,radius),ink,1.5f);
        });
    }
    enum Style { Label,Small,Body,Medium,Heading,Title };
    IDWriteTextFormat* textFormat(Style style,int align) {
        auto& font=fonts[style][align];
        if (!font) {
            constexpr float sizes[]={12,13,14,14,16,23};
            check(write->CreateTextFormat(chinese?L"Microsoft YaHei UI":L"Segoe UI",
                nullptr,(style==Label || (style>=Medium && style<=Title))?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,sizes[style],chinese?L"zh-CN":L"en-US",&font));
            font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            font->SetTextAlignment(align==1?DWRITE_TEXT_ALIGNMENT_CENTER:align==2?DWRITE_TEXT_ALIGNMENT_TRAILING:DWRITE_TEXT_ALIGNMENT_LEADING);
            ComPtr<IDWriteInlineObject> mark;
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
            if (SUCCEEDED(write->CreateEllipsisTrimmingSign(font.Get(),&mark))) font->SetTrimming(&trim,mark.Get());
        }
        return font.Get();
    }
    void text(const wstring& s,Rect r,unsigned color,Style style=Body,bool center=false,bool right=false) {
        dc->DrawText(s.c_str(),s.size(),textFormat(style,right?2:center?1:0),r,paint(color),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
};
} // namespace tn::visual
