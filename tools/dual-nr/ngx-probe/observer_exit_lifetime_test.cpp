#define NOMINMAX
#include <windows.h>
#include "runtime_observation.hpp"

namespace {
unsigned forwarded=0,evaluated=0;
bool valid_arguments=true,expect_console=true;
void Callback() {}
ngx_abi::Result OriginalEvaluate(ID3D12GraphicsCommandList*,const ngx_abi::Handle*,ngx_abi::Parameters*,ngx_abi::Progress){++evaluated;return ngx_abi::success;}
void OriginalUnregister(void* module,reshade::addon_event event,void* callback) {
    ++forwarded;
    valid_arguments&=module==reinterpret_cast<void*>(1)
        && event==reshade::addon_event::destroy_resource
        && callback==reinterpret_cast<void*>(&Callback);
}
}

// The DLL calls this from DLL_PROCESS_DETACH. In the late case the executable's
// /MT CRT has already destroyed its iostream locale, just as in the real crash.
extern "C" __declspec(dllexport) DWORD WINAPI LateObservation() {
    if(twinmeleon::logging::ConsoleAvailable()!=expect_console)return 10;
    const auto before=forwarded;
    ngx_observation::UnsubscribeForAddon(reinterpret_cast<void*>(1),
        reshade::addon_event::destroy_resource,reinterpret_cast<void*>(&Callback));
    ngx_observation::Event("exit_fixture",1);
    ngx_observation::NgxResult("exit_fixture",ngx_abi::success);
    ngx_observation::MissingExport(nullptr,"exit_fixture",1,ERROR_PROC_NOT_FOUND);
    const auto evaluations=evaluated;
    if(ngx_observation::Evaluate(&OriginalEvaluate,nullptr,nullptr,nullptr,nullptr)!=ngx_abi::success || evaluated!=evaluations+1)return 14;
    int object=0,proxy=0,native=0;
    if(ngx_observation::DriverObject(&proxy,&proxy,&native,"exit_fixture")!=&native)return 15;
    const uintptr_t registers[3]{},stack[5]{};
    ngx_observation::DriverRequest(nullptr,"EvaluateFeature.context",registers,stack+5);
    return valid_arguments && forwarded==before+1 && object==0?0:11;
}

int wmain(int argc,wchar_t** argv) {
    SetErrorMode(SEM_NOGPFAULTERRORBOX|SEM_FAILCRITICALERRORS);
    if(argc!=3)return 2;
    ngx_observation::unregister_event_for_addon=&OriginalUnregister;
    // Give Detailed() a real mapping, which is unmapped during CRT teardown.
    // Late diagnostic gates must stay inside the console lifetime boundary too.
    if(twmn_diagnostics::JoinBudget(GetCurrentProcessId())!=ERROR_SUCCESS)return 5;
    twmn_diagnostics::detailed=true;
    if(wcscmp(argv[2],L"cli")==0)return static_cast<int>(LateObservation());
    twinmeleon::logging::CaptureConsole console;
    if(const auto error=LateObservation())return static_cast<int>(error);
    Sleep(500);
    const auto module=LoadLibraryW(argv[1]);
    if(!module)return 3;
    if(wcscmp(argv[2],L"early")==0) {
        Sleep(500);
        return FreeLibrary(module) && forwarded==2?0:4;
    }
    expect_console=false;
    return 0; // Keep the DLL until process detach, after console and CRT teardown.
}
