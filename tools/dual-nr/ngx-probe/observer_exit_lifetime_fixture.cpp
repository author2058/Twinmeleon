#include <windows.h>

BOOL WINAPI DllMain(HINSTANCE,DWORD reason,LPVOID) {
    if(reason==DLL_PROCESS_DETACH) {
        const auto callback=reinterpret_cast<DWORD(WINAPI*)()>(
            GetProcAddress(GetModuleHandleW(nullptr),"LateObservation"));
        const auto error=callback?callback():12;
        if(error)TerminateProcess(GetCurrentProcess(),error);
        constexpr char result[]="{\"observerExitLifetime\":true,\"originalUnregisterForwarded\":true,\"passed\":true}\n";
        DWORD written=0;
        if(!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),result,sizeof(result)-1,&written,nullptr)
            || written!=sizeof(result)-1)TerminateProcess(GetCurrentProcess(),13);
    }
    return TRUE;
}
