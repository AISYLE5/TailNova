// SPDX-License-Identifier: BSD-3-Clause
#include "native.hpp"
#ifdef __MINGW32__
int _dowildcard = 0;
#endif
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int) {
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if (!argv) return 1;
    int result=tn::runApplication(argc,argv);
    LocalFree(argv);
    return result;
}
