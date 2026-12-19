#pragma once
#include "native.hpp"
namespace tb {
wstring sessionProfile();
bool sessionEnabled();
void releaseIdleSession();
string sendSession(const Peer&,const string&);
void receiveSession(const string&,HWND,ClipboardSink);
}
