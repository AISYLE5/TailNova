// SPDX-License-Identifier: BSD-3-Clause
#pragma once

namespace tn::ui {
// A single set of semantic color tokens for all native desktop surfaces.
// The palette uses cool slate for structure, blue for actions and semantic
// green/red only for success and problems. No theme-specific bitmap assets.
struct Palette {
    unsigned bg,panel,ink,muted,line,accent,tint,button,hoverButton,onButton,good,bad,sidebar,focus,pressed,subtle,warning,raised;
};
inline constexpr Palette light{
    0xf5f6f8,0xffffff,0x20242c,0x687385,0xe3e7ed,0x294fad,0xe9eefa,
    0x365fc8,0x2e54b8,0xffffff,0x21845d,0xc0444d,0xf0f2f5,0x5278d5,0x26499f,0xf7f8fa,0xa96b24,0xffffff
};
inline constexpr Palette dark{
    0x171a20,0x20252d,0xeef1f5,0xa5afbd,0x343c48,0xb7c9ff,0x2a3650,
    0x9cb5ff,0xb0c4ff,0x171a20,0x65c99a,0xff858d,0x191d24,0xa8beff,0x86a4f5,0x222831,0xe4b36e,0x282e38
};
} // namespace tn::ui
