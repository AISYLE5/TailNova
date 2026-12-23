// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <d2d1.h>
#include <dwrite.h>

namespace tn::visual {
using Rect=D2D1_RECT_F;
struct Color {
    unsigned bg,panel,ink,muted,line,accent,tint,button,hoverButton,onButton,good,bad;
};
// The only chromatic roles are connection/error indicators. Controls stay neutral.
inline constexpr Color day{0xf5f5f5,0xffffff,0x191919,0x606060,0xd6d6d6,0x343434,0xececec,
                    0x303030,0x494949,0xffffff,0x187546,0xb3292d};
inline constexpr Color night{0x161616,0x212121,0xf5f5f5,0xb8b8b8,0x494949,0xe2e2e2,0x383838,
                      0xe2e2e2,0xffffff,0x191919,0x61d399,0xff8689};
inline bool isDark() {
    DWORD light=1,n=sizeof light;
    RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&n);
    return !light;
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
} // namespace tn::visual
