#pragma once
#include <Windows.h>

namespace ngx_managed {
struct ProcessStopResult {
    DWORD initial_wait=WAIT_FAILED,final_wait=WAIT_FAILED,exit_code=STILL_ACTIVE;
    DWORD error=ERROR_SUCCESS,termination_error=ERROR_SUCCESS;
    bool termination_attempted=false,forced=false;
    const char* failure=nullptr;
};
struct ProcessStopApi {
    void Pause() const {Sleep(500);}
    DWORD Wait(HANDLE process,DWORD milliseconds) const {return WaitForSingleObject(process,milliseconds);}
    bool Terminate(HANDLE process) const {return TerminateProcess(process,2)!=FALSE;}
    bool ExitCode(HANDLE process,DWORD& code) const {return GetExitCodeProcess(process,&code)!=FALSE;}
    DWORD Error() const {return GetLastError();}
};
// The caller retains the exact owned process handle and all transport resources
// until a signaled process proves exit. A timeout is not proof of termination.
template<class Api=ProcessStopApi>
ProcessStopResult StopProcess(HANDLE process,Api api={}) {
    ProcessStopResult result;
    api.Pause();result.initial_wait=result.final_wait=api.Wait(process,5000);
    if(result.final_wait==WAIT_FAILED) {
        result.error=api.Error();result.failure="managed host shutdown wait";return result;
    }
    if(result.final_wait==WAIT_TIMEOUT) {
        // The host may finish during the required spacing between process calls.
        api.Pause();result.final_wait=api.Wait(process,0);
        if(result.final_wait==WAIT_FAILED) {
            result.error=api.Error();result.failure="managed host exit recheck";return result;
        }
        if(result.final_wait==WAIT_TIMEOUT) {
            api.Pause();result.termination_attempted=true;result.forced=api.Terminate(process);
            if(!result.forced)result.termination_error=api.Error();
            // TerminateProcess only requests termination. Pending I/O may keep
            // the process alive beyond the spacing pause; retain its transport
            // until the exact process handle is signaled. This runs on the
            // retirement worker in asynchronous mode.
            api.Pause();result.final_wait=api.Wait(process,result.forced?INFINITE:0);
            if(result.final_wait==WAIT_FAILED) {
                result.error=api.Error();result.failure="managed host termination wait";return result;
            }
            // Windows also returns access denied when the process exited before
            // TerminateProcess. Accept that race only with a signaled handle.
            if(!result.forced && !(result.termination_error==ERROR_ACCESS_DENIED && result.final_wait==WAIT_OBJECT_0)) {
                result.error=result.termination_error;result.failure="managed host termination";return result;
            }
        }
    }
    if(result.final_wait!=WAIT_OBJECT_0) {
        result.failure="managed host remains active; transport retirement refused";return result;
    }
    api.Pause();
    if(!api.ExitCode(process,result.exit_code)) {
        result.error=api.Error();result.failure="managed host exit query";
    }
    return result;
}
}
