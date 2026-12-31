// SPDX-License-Identifier: BSD-3-Clause
// A real SCROLLBAR child retains UIA range/value and high-contrast behavior.
HWND rail{};bool railDrag=false;int grab=0;
struct Thumb {int top,size,travel;};
Thumb thumb(int height)const{
    int inset=MulDiv(3,dpi,96);
    int span=std::max(1,height-2*inset);
    int n=std::min(span,std::max(MulDiv(24,dpi,96),MulDiv(span,viewport,std::max(1,total))));
    int travel=span-n;
    return {inset+MulDiv(travel,scroll,std::max(1,total-viewport)),n,travel};
}
static LRESULT CALLBACK railProc(HWND w,UINT m,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref){
    auto& s=*(Window*)ref;RECT r{};GetClientRect(w,&r);auto t=s.thumb(r.bottom);
    int y=(short)HIWORD(lp);
    if(m==WM_NCDESTROY)RemoveWindowSubclass(w,railProc,id);
    if(s.highContrast)return DefSubclassProc(w,m,wp,lp);
    switch(m){
    case WM_PAINT:case WM_PRINTCLIENT:{
        PAINTSTRUCT ps{};auto dc=m==WM_PAINT?BeginPaint(w,&ps):(HDC)wp;
        int saved=SaveDC(dc);auto rgb=[](unsigned c){return RGB(c>>16,c>>8,c);};
        SetDCBrushColor(dc,rgb(s.c.bg));FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
        bool hot=s.railDrag||GetPropW(w,L"TailNova.RailHover");
        int side=MulDiv(hot?2:4,s.dpi,96);
        SelectObject(dc,GetStockObject(NULL_PEN));SelectObject(dc,GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc,rgb(hot?s.c.muted:blend(s.c.bg,s.c.muted,.55f)));
        int width=std::max(2,(int)r.right-2*side);
        RoundRect(dc,side,t.top,side+width,t.top+t.size,width,width);RestoreDC(dc,saved);
        if(m==WM_PAINT)EndPaint(w,&ps);
        return 0;
    }
    case WM_ERASEBKGND:return 1;
    case WM_LBUTTONDOWN:
        if(y>=t.top&&y<t.top+t.size){s.grab=y-t.top;s.railDrag=true;SetCapture(w);}
        else s.scrollTo(s.scroll+(y<t.top?-s.viewport:s.viewport));
        InvalidateRect(w,nullptr,FALSE);return 0;
    case WM_MOUSEMOVE:{
        if(!GetPropW(w,L"TailNova.RailHover")){SetPropW(w,L"TailNova.RailHover",(HANDLE)1);InvalidateRect(w,nullptr,FALSE);}
        TRACKMOUSEEVENT ev{sizeof ev,TME_LEAVE,w,0};TrackMouseEvent(&ev);
        if(s.railDrag&&t.travel>0)s.scrollTo(MulDiv(std::clamp(y-s.grab-MulDiv(3,s.dpi,96),0,t.travel),s.total-s.viewport,t.travel));
        return 0;
    }
    case WM_MOUSELEAVE:RemovePropW(w,L"TailNova.RailHover");InvalidateRect(w,nullptr,FALSE);return 0;
    case WM_LBUTTONUP:if(s.railDrag)ReleaseCapture();[[fallthrough]];
    case WM_CAPTURECHANGED:s.railDrag=false;InvalidateRect(w,nullptr,FALSE);return 0;
    case WM_MOUSEWHEEL:return SendMessageW(s.hwnd,m,wp,lp);
    }
    return DefSubclassProc(w,m,wp,lp);
}
void syncRail(){
    if(!rail)return;
    SCROLLINFO info{sizeof info,SIF_RANGE|SIF_PAGE|SIF_POS,0,std::max(0,total-1),UINT(viewport),scroll};
    SetScrollInfo(rail,SB_CTL,&info,FALSE);
    if(bool(GetWindowLongW(rail,GWL_STYLE)&WS_VISIBLE)!=(total>viewport))
        ShowWindow(rail,total>viewport?SW_SHOWNOACTIVATE:SW_HIDE);
    if(total>viewport)InvalidateRect(rail,nullptr,FALSE);
}
