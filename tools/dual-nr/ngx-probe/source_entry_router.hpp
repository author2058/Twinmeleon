#pragma once
#include <windows.h>
#include <intrin.h>
#include <MinHook.h>
#include <atomic>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>
#include "native_call_thunk.hpp"
#include "model_argument_diagnostic.hpp"
#include "source_fg_observation.hpp"
#include "audience_fg_inputs.hpp"

// Source-side public NGX entry identity. No plugin names or private layouts.
// Resolution wrappers are created without suspending threads in a loader call.
namespace ngx_source_entry {
enum class Operation { create,evaluate,release,allocate,capability,parameters,destroy,init,init_ext,init_project,init_with_project };
inline const char* Name(Operation operation) {
    constexpr const char* names[]={"CreateFeature","EvaluateFeature","ReleaseFeature","AllocateParameters","GetCapabilityParameters","GetParameters","DestroyParameters","Init","Init_Ext","Init_ProjectID","Init_with_ProjectID"};
    return names[static_cast<unsigned>(operation)];
}
struct Entry;
using Dispatch=unsigned(*)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,Entry*);
using InitObservation=void(*)(Entry*,uintptr_t*,uintptr_t*);
inline InitObservation observe_init=nullptr;
inline void BeforeInit(Entry* entry,uintptr_t* registers,uintptr_t* stack){if(observe_init)observe_init(entry,registers,stack);}
struct Entry {
    HMODULE module=nullptr;
    Operation operation{};
    unsigned api=0;
    void* target=nullptr;
    std::atomic<void*> original{};
    void* code=nullptr;
    void* init_original=nullptr;
    twmn_native_call::Thunk init_thunk;
    RUNTIME_FUNCTION unwind{};
    bool hooked=false;
    std::atomic<bool> reported=false;
    std::atomic<bool> nested_reported=false;
    ~Entry(){if(code && code!=init_thunk.memory){RtlDeleteFunctionTable(&unwind);VirtualFree(code,0,MEM_RELEASE);}}
    void Build(Dispatch dispatch) {
        if(operation>=Operation::init){init_original=target;init_thunk.Init(this,reinterpret_cast<void*>(&BeforeInit),&init_original);code=init_thunk.memory;return;}
        // Four original register arguments, fifth argument is this entry.
        // Stack allocation is described to the Windows x64 unwinder.
        std::vector<unsigned char> bytes={0x48,0x83,0xec,0x38,0x48,0xb8};
        auto pointer=[&](const void* p){auto b=reinterpret_cast<const unsigned char*>(&p);bytes.insert(bytes.end(),b,b+8);};
        pointer(this);bytes.insert(bytes.end(),{0x48,0x89,0x44,0x24,0x20,0x48,0xb8});pointer(reinterpret_cast<void*>(dispatch));
        bytes.insert(bytes.end(),{0xff,0xd0,0x48,0x83,0xc4,0x38,0xc3});
        code=VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
        if(!code)throw std::runtime_error("NGX source entry allocation win32="+std::to_string(GetLastError()));
        std::memcpy(code,bytes.data(),bytes.size());
        const unsigned char info[]={1,4,1,0,4,0x62,0,0}; // UWOP_ALLOC_SMALL: 56 bytes
        std::memcpy(static_cast<unsigned char*>(code)+128,info,sizeof(info));
        unwind={0,static_cast<DWORD>(bytes.size()),128};
        if(!RtlAddFunctionTable(&unwind,1,reinterpret_cast<DWORD64>(code)))throw std::runtime_error("NGX source entry unwind registration failed");
        DWORD previous=0;
        if(!VirtualProtect(code,4096,PAGE_EXECUTE_READ,&previous))throw std::runtime_error("NGX source entry protection win32="+std::to_string(GetLastError()));
        if(!FlushInstructionCache(GetCurrentProcess(),code,bytes.size()))throw std::runtime_error("NGX source entry instruction cache win32="+std::to_string(GetLastError()));
    }
};
inline thread_local Entry* current=nullptr;
struct Scope {
    Entry* previous=current;
    bool outer=previous==nullptr;
    explicit Scope(Entry* entry){current=entry;}
    ~Scope(){current=previous;}
};
template<class Function> Function Original(){return reinterpret_cast<Function>(current->original.load());}
inline auto FeatureKey(const void* handle){return std::make_pair(current->module,handle);}
inline bool Parse(const char* name,unsigned api,Operation& operation) {
    if(reinterpret_cast<uintptr_t>(name)<=0xffff)return false;
    const char* prefix=api==11?"NVSDK_NGX_D3D11_":"NVSDK_NGX_D3D12_";
    if(std::strncmp(name,prefix,16)!=0)return false;
    const auto suffix=name+16;
    const std::pair<const char*,Operation> names[]={
        {"CreateFeature",Operation::create},{"EvaluateFeature",Operation::evaluate},{"ReleaseFeature",Operation::release},
        {"AllocateParameters",Operation::allocate},{"GetCapabilityParameters",Operation::capability},
        {"GetParameters",Operation::parameters},{"DestroyParameters",Operation::destroy},
        {"Init",Operation::init},{"Init_Ext",Operation::init_ext},{"Init_ProjectID",Operation::init_project},{"Init_with_ProjectID",Operation::init_with_project}};
    for(auto [text,value]:names)if(std::strcmp(text,suffix)==0){operation=value;return true;}
    return false;
}
class Router {
    std::mutex mutex;
    std::map<std::pair<void*,Operation>,std::unique_ptr<Entry>> entries;
public:
    Dispatch dispatch=nullptr;
    Entry& Get(void* target,HMODULE module,unsigned api,Operation operation) {
        std::scoped_lock lock(mutex);
        const auto key=std::make_pair(target,operation);
        if(const auto found=entries.find(key);found!=entries.end())return *found->second;
        auto value=std::make_unique<Entry>();value->target=target;value->original=target;value->module=module;value->api=api;value->operation=operation;
        // Forwarded exports share the owner of the resolved function.
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(target),&value->module);
        value->Build(dispatch);auto* result=value.get();entries.emplace(key,std::move(value));return *result;
    }
    void Hook(Entry& entry) {
        std::scoped_lock lock(mutex);
        if(entry.hooked)return;
        void* trampoline=nullptr;
        const auto status=MH_CreateHook(entry.target,entry.code,&trampoline);
        if(status!=MH_OK)throw std::runtime_error("NGX source entry hook create status="+std::to_string(status));
        entry.original=trampoline;
        if(entry.operation>=Operation::init)entry.init_original=trampoline;
        const auto enabled=MH_QueueEnableHook(entry.target);
        if(enabled!=MH_OK)throw std::runtime_error("NGX source entry hook queue status="+std::to_string(enabled));
        entry.hooked=true;
    }
};
// The source add-on is pinned. Cached function pointers remain valid until exit.
inline Router& State(){static auto* state=new Router;return *state;}
using Resolve=FARPROC(WINAPI*)(HMODULE,LPCSTR);
inline Resolve original_resolve=nullptr;
template<class Function> Function Direct(HMODULE module,unsigned api,Operation operation) {
    const auto name=std::string(api==11?"NVSDK_NGX_D3D11_":"NVSDK_NGX_D3D12_")+Name(operation);
    const auto target=original_resolve(module,name.c_str());
    if(!target)throw std::runtime_error("Missing original source NGX entry: "+name);
    return reinterpret_cast<Function>(State().Get(reinterpret_cast<void*>(target),module,api,operation).original.load());
}
inline unsigned source_api=0;
inline HMODULE observer_module=nullptr;
inline bool OwnsParameterFactories(HMODULE module,unsigned api) {
    const std::string prefix=api==11?"NVSDK_NGX_D3D11_":"NVSDK_NGX_D3D12_";
    return original_resolve(module,(prefix+"GetCapabilityParameters").c_str()) &&
        original_resolve(module,(prefix+"AllocateParameters").c_str()) &&
        original_resolve(module,(prefix+"DestroyParameters").c_str());
}
inline FARPROC WINAPI ResolveExport(HMODULE module,LPCSTR name) {
    const auto result=original_resolve(module,name);const auto error=GetLastError();
    Operation operation{};
    FARPROC wrapped=ngx_model_arguments::Resolve(module,name,result,original_resolve);
    wrapped=twmn_source_fg::Resolve(module,name,wrapped);
    wrapped=twmn_audience_fg::ResolveConstants(name,wrapped);
    // Our fallback discovery must obtain real exports, not its own wrappers.
    HMODULE caller=nullptr;
    if(result && Parse(name,source_api,operation)) {
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(_ReturnAddress()),&caller);
        // Model DLLs share feature export names but do not own the public
        // parameter factories. Their caller-sensitive calls must stay direct.
        // Init uses a tail jump, preserving the original caller and full ABI.
        if(caller!=observer_module && (operation>=Operation::init || OwnsParameterFactories(module,source_api)))
            wrapped=reinterpret_cast<FARPROC>(State().Get(reinterpret_cast<void*>(result),module,source_api,operation).code);
    }
    SetLastError(error);return wrapped;
}
inline void Begin(unsigned api,HMODULE module,Dispatch dispatch) {
    if(original_resolve)return;
    source_api=api;observer_module=module;State().dispatch=dispatch;
    const auto target=reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"GetProcAddress"));
    const auto status=MH_CreateHook(target,reinterpret_cast<void*>(&ResolveExport),reinterpret_cast<void**>(&original_resolve));
    if(status!=MH_OK)throw std::runtime_error("NGX source resolver hook create status="+std::to_string(status));
    const auto enabled=MH_EnableHook(target);
    if(enabled!=MH_OK)throw std::runtime_error("NGX source resolver hook enable status="+std::to_string(enabled));
}
}
