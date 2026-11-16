#define NOMINMAX
#include "source_entry_router.hpp"
#include <cassert>
#include <iostream>
using namespace ngx_source_entry;
using Function=unsigned(*)(uintptr_t,uintptr_t,uintptr_t,uintptr_t);
unsigned outer=0,calls=0;
Function nested=nullptr;
__declspec(noinline) unsigned OriginalSum(uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d){++calls;return static_cast<unsigned>(a+2*b+3*c+4*d);}
__declspec(noinline) unsigned Proxy(uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d){return nested(a,b,c,d)+1;}
__declspec(noinline) unsigned Throws(uintptr_t,uintptr_t,uintptr_t,uintptr_t){throw std::runtime_error("original failure");}
extern "C" __declspec(dllexport) unsigned NVSDK_NGX_D3D11_EvaluateFeature(uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d){return OriginalSum(a,b,c,d);}
extern "C" __declspec(dllexport) unsigned NVSDK_NGX_D3D11_GetCapabilityParameters(){return 1;}
extern "C" __declspec(dllexport) unsigned NVSDK_NGX_D3D11_AllocateParameters(){return 1;}
extern "C" __declspec(dllexport) unsigned NVSDK_NGX_D3D11_DestroyParameters(){return 1;}
FARPROC WINAPI FailedLookup(HMODULE,LPCSTR){SetLastError(ERROR_PROC_NOT_FOUND);return nullptr;}
FARPROC WINAPI ModelLookup(HMODULE,LPCSTR name){return std::strcmp(name,"NVSDK_NGX_D3D11_EvaluateFeature")==0?reinterpret_cast<FARPROC>(&OriginalSum):nullptr;}
using InitSeven=unsigned(*)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
__declspec(noinline) unsigned InitSum(uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d,uintptr_t e,uintptr_t f,uintptr_t g){return static_cast<unsigned>(a+2*b+3*c+4*d+5*e+6*f+7*g);}
void TransformInit(Entry* entry,uintptr_t*,uintptr_t* stack){assert(entry->operation==Operation::init_with_project && stack[0]==5);stack[0]=50;}
unsigned DispatchTest(uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d,Entry* entry){Scope scope(entry);if(scope.outer)++outer;return Original<Function>()(a,b,c,d);}
int main() {
    assert(MH_Initialize()==MH_OK);
    Router router;router.dispatch=&DispatchTest;
    Operation operation{};
    assert(Parse("NVSDK_NGX_D3D11_EvaluateFeature",11,operation) && operation==Operation::evaluate);
    assert(!Parse("NVSDK_NGX_D3D12_EvaluateFeature",11,operation));
    assert(!Parse(reinterpret_cast<const char*>(17),11,operation));
    assert(!Parse("NVSDK_NGX_D3D11_EvaluateFeatureExtra",11,operation));
    assert(Parse("NVSDK_NGX_D3D12_Init_with_ProjectID",12,operation) && operation==Operation::init_with_project);
    observe_init=&TransformInit;
    auto& init=router.Get(reinterpret_cast<void*>(&InitSum),nullptr,12,Operation::init_with_project);
    assert(reinterpret_cast<InitSeven>(init.code)(1,2,3,4,5,6,7)==365);
    observe_init=nullptr;
    auto& driver=router.Get(reinterpret_cast<void*>(&OriginalSum),nullptr,11,Operation::evaluate);
    nested=reinterpret_cast<Function>(driver.code);
    assert(nested(1,2,3,4)==30 && outer==1 && calls==1 && !current);
    auto& proxy=router.Get(reinterpret_cast<void*>(&Proxy),nullptr,11,Operation::evaluate);
    auto wrapped=reinterpret_cast<Function>(proxy.code);
    assert(wrapped(1,2,3,4)==31 && outer==2 && calls==2 && !current);
    assert(&router.Get(reinterpret_cast<void*>(&Proxy),nullptr,11,Operation::evaluate)==&proxy);
    router.Hook(driver);assert(MH_ApplyQueued()==MH_OK);
    // A cached wrapper and a directly patched export share one trampoline.
    assert(wrapped(1,2,3,4)==31 && outer==3 && calls==3);
    assert(OriginalSum(1,2,3,4)==30 && outer==4 && calls==4);
    auto& failure=router.Get(reinterpret_cast<void*>(&Throws),nullptr,11,Operation::evaluate);
    bool caught=false;try{reinterpret_cast<Function>(failure.code)(0,0,0,0);}catch(const std::runtime_error& e){caught=std::strcmp(e.what(),"original failure")==0;}
    assert(caught && !current);
    { Scope s(&driver);const auto key=FeatureKey(reinterpret_cast<void*>(42));Entry another;another.module=reinterpret_cast<HMODULE>(1);Scope s2(&another);assert(key!=FeatureKey(reinterpret_cast<void*>(42))); }
    assert(MH_DisableHook(MH_ALL_HOOKS)==MH_OK);
    Begin(11,reinterpret_cast<HMODULE>(1),&DispatchTest);
    auto resolved=GetProcAddress(GetModuleHandleW(nullptr),"NVSDK_NGX_D3D11_EvaluateFeature");
    assert(resolved && resolved!=reinterpret_cast<FARPROC>(&NVSDK_NGX_D3D11_EvaluateFeature));
    assert(GetProcAddress(GetModuleHandleW(nullptr),"NVSDK_NGX_D3D11_EvaluateFeature")==resolved);
    auto before=outer;assert(reinterpret_cast<Function>(resolved)(1,2,3,4)==30 && outer==before+1);
    const auto saved=original_resolve;original_resolve=&FailedLookup;
    assert(!ResolveExport(GetModuleHandleW(nullptr),"NVSDK_NGX_D3D11_EvaluateFeature") && GetLastError()==ERROR_PROC_NOT_FOUND);
    original_resolve=&ModelLookup;
    assert(!OwnsParameterFactories(GetModuleHandleW(nullptr),11));
    assert(ResolveExport(GetModuleHandleW(nullptr),"NVSDK_NGX_D3D11_EvaluateFeature")==reinterpret_cast<FARPROC>(&OriginalSum));
    original_resolve=saved;
    assert(MH_DisableHook(MH_ALL_HOOKS)==MH_OK);assert(MH_Uninitialize()==MH_OK);
    std::cout<<"source entry contracts passed: forwarding, identity, arguments, unwind, provider keys, actual resolver, failure semantics\n";
}
