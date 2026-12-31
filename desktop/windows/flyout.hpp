// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "../common/ui.hpp"
#include "visual.hpp"
#include <functional>

namespace tn::flyout {
enum class Kind { Heading, Divider, Desktop, Mobile, Open, Send, Quit, Edit, Stop, Reset, Copy, SelectAll, Checked, Progress, Files, Folder };
struct Row { UINT id; Kind kind; wstring label, detail; };
using Rows=vector<Row>;
Rows devices(const ui::Devices& model,std::optional<bool> isText={});
Rows tray(DWORD shortcut);
inline constexpr UINT refreshMessage=WM_APP+85;
int show(HWND owner,POINT anchor,const Rows& rows,const std::function<void(HWND)>& track={});

// Logical dimensions and painting are shared by the menu and its rendering fixture.
int height(const Row& row);
int width(const Rows& rows);
void draw(visual::Canvas& canvas,HDC dc,RECT rect,UINT dpi,const Row& row,bool dark,bool selected);
} // namespace tn::flyout
