// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"

namespace tn {
// Application-owned prompt windows; system pickers and UAC are not replaced.
int modernPrompt(HWND owner,const wchar_t* text,const wchar_t* title,UINT style) noexcept;
void conflictPrompt(HWND owner,const wchar_t* title) noexcept;
std::optional<wstring> editRoutePrompt(HWND owner,const wstring& previous,bool bypass);
// Internal updater bridge: bounded UTF-8 from an inherited pipe, no shell.
int runUpdaterPrompt(bool ask,bool zh);
#ifdef TN_RESIZE_TEST
void testModernPrompts(const wstring& captures);
#endif
}
