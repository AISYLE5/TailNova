// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"

namespace tn {
void tray(HWND iconWindow);
DWORD dispatchDrop(IDataObject*,const RECT&,const RECT&,POINT,DWORD);
} // namespace tn
