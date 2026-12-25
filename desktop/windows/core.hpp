// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "native.hpp"

namespace tn {
int receive();
void chooseFilesAndSend(HWND owner);
void openReceiveFolder(HWND owner);
void requestClipboardSend();
void requestSendProgress();
int sendFiles(wchar_t** first,wchar_t** last);
} // namespace tn
