#pragma once
#include "native.hpp"
namespace tb {
wstring sessionProfile();
bool sessionEnabled();
string sendSession(const Peer&,const string&);
void receiveSession(const string&,HWND,ClipboardSink);
}
