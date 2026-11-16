#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// Start a native worker before the executable's CRT entry, as an injected
// dependency can do. Linking the real logger must not allocate thread state
// until logging is used. This entry deliberately never initializes the CRT.
DWORD WINAPI EarlyWorker(void* event) { SetEvent(static_cast<HANDLE>(event)); return 0; }
extern "C" void LoggingThreadStartup() {
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if(!ready)ExitProcess(10);
    HANDLE worker=CreateThread(nullptr,0,EarlyWorker,ready,0,nullptr);
    if(!worker)ExitProcess(11);
    const auto signaled=WaitForSingleObject(ready,5000);
    const auto exited=WaitForSingleObject(worker,5000);
    CloseHandle(worker);CloseHandle(ready);
    if(signaled!=WAIT_OBJECT_0 || exited!=WAIT_OBJECT_0)ExitProcess(12);
    constexpr char result[]="{\"earlyThreadBeforeCrt\":true,\"passed\":true}\n";
    DWORD written=0;
    if(!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),result,sizeof(result)-1,&written,nullptr) || written!=sizeof(result)-1)ExitProcess(13);
    ExitProcess(0);
}
