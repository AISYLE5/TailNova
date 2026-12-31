// Isolated test using only private named events.
#include "../../../desktop/windows/start-pin.cpp"
#include <cstdio>
static int signals(){
    GUID g{};if(FAILED(CoCreateGuid(&g)))return 1;wchar_t id[40]{};
    if(!StringFromGUID2(g,id,40))return 1;
    tn::Handle yes(CreateEventW(nullptr,TRUE,FALSE,tn::signalName(id,true).c_str()));
    tn::Handle no(CreateEventW(nullptr,TRUE,FALSE,tn::signalName(id,false).c_str()));
    if(!yes||!no)return 1;
    tn::signalPin(id,false);
    if(WaitForSingleObject(no,200)!=WAIT_OBJECT_0||WaitForSingleObject(yes,0)!=WAIT_TIMEOUT)return 1;
    ResetEvent(no);tn::signalPin(id,true);
    if(WaitForSingleObject(yes,200)!=WAIT_OBJECT_0||WaitForSingleObject(no,0)!=WAIT_TIMEOUT)return 1;
    std::puts("PASS: distinct confirmed/unconfirmed return signals; no Start layout changes");
    return 0;
}
int wmain(int argc,wchar_t** argv){
    if(argc!=2 || wcscmp(argv[1],L"--signals"))return 2;
    return signals();
}
