// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "send-request.hpp"

namespace tn {
int receive();
void chooseFilesAndSend(HWND owner,const SendScope& expected={});
void openReceiveFolder(HWND owner);
void requestClipboardSend(bool waitAck=true,const SendScope& expected={});
void requestSendProgress();
int sendFiles(wchar_t** first,wchar_t** last);
} // namespace tn
