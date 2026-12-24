// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"
#include <cstdlib>

namespace tn {
namespace traydrop {
// All these coordinates are physical screen pixels on the drag STA.
inline bool contains(const RECT& area,const RECT& item) {
    return !IsRectEmpty(&area) && !IsRectEmpty(&item) && item.left>=area.left &&
        item.top>=area.top && item.right<=area.right && item.bottom<=area.bottom;
}
inline bool nearRect(RECT area,POINT point,LONG margin) {
    if (IsRectEmpty(&area)) return false;
    InflateRect(&area,margin,margin);
    return PtInRect(&area,point)!=FALSE;
}
inline LONG approach(const RECT& item) {
    return std::clamp(std::min(item.right-item.left,item.bottom-item.top),16L,48L);
}
inline bool sameTarget(const RECT& shown,const RECT& current,POINT point) {
    // Explorer may slightly resize/move the same verified icon while dragging.
    // Accept only the intersection, never a neighbouring or stale icon slot.
    return PtInRect(&shown,point) && PtInRect(&current,point);
}
struct Gesture {
    POINT start{};
    bool tracking=false,dragging=false,confirmed=false,cancelled=false;
    void begin(POINT point,bool fromTray) {
        start=point;tracking=true;dragging=confirmed=false;cancelled=fromTray;
    }
    void cancel() { tracking=true;dragging=false;confirmed=false;cancelled=true; }
    bool update(POINT point,LONG xThreshold,LONG yThreshold,bool reported,bool systemGesture) {
        if (!tracking || cancelled) return false;
        confirmed|=reported;
        if (!confirmed && systemGesture) {cancel();return false;}
        if (confirmed || std::abs(point.x-start.x)>xThreshold || std::abs(point.y-start.y)>yThreshold) dragging=true;
        return dragging;
    }
    void clear() {*this={};}
};
inline DWORD effect(bool supported,bool available,const RECT& item,POINT point,DWORD permitted) {
    return supported && available && (permitted&DROPEFFECT_COPY) && PtInRect(&item,point)
        ? DROPEFFECT_COPY : DROPEFFECT_NONE;
}
} // namespace traydrop
void tray(HWND iconWindow);
bool supportsTrayDrop(IDataObject*);
DWORD dispatchDrop(IDataObject*,const RECT&,const RECT&,POINT,DWORD);
} // namespace tn
