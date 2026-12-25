// SPDX-License-Identifier: BSD-3-Clause
#pragma once

namespace tn::ui {
// A single set of semantic color tokens for all native desktop surfaces.
// The palette uses cool slate for structure, blue for actions and semantic
// green/red only for success and problems. No theme-specific bitmap assets.
struct Palette {
    unsigned bg,panel,ink,muted,line,accent,tint,button,hoverButton,onButton,good,bad,sidebar;
};
inline constexpr Palette light{
    0xf5f7fb,0xffffff,0x152238,0x596d87,0xdce4ef,0x2559b5,0xe7efff,
    0x245fcb,0x194dab,0xffffff,0x187546,0xb3292d,0xeaf0f8
};
inline constexpr Palette dark{
    0x101827,0x1b273a,0xedf3fc,0xa8b8ce,0x36465e,0x9cbfff,0x293b57,
    0x84b2ff,0xa4c6ff,0x102038,0x67d79b,0xff8d96,0x162235
};
} // namespace tn::ui
