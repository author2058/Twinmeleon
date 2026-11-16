#pragma once
#include "ngx_abi.hpp"
#include "native_call_thunk.hpp"
#include "native_entry_hook.hpp"
#include "../diagnostic_logging.hpp"
#include <MinHook.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>

namespace ngx_host::fg_capabilities {
// Public Windows x64 ABI identifiers only; no SDK headers, helpers or libraries.
inline constexpr std::uint32_t sl_fg=1000,sl_unsupported=32,ngx_fg=ngx_abi::frame_generation,ngx_unsupported=0xbad00001;
inline constexpr std::uint32_t ffx_no_provider=4;
struct FfxHeader {std::uint64_t type;FfxHeader* next;};
struct FfxVersions {FfxHeader header;std::uint64_t create_type;void* device;std::uint64_t* count;};
static_assert(sizeof(FfxHeader)==16 && offsetof(FfxVersions,count)==32);
struct SlPreferences {
    void* next;GUID type;std::size_t version;
    bool console;std::uint32_t log_level;const wchar_t** paths;std::uint32_t path_count;
    const wchar_t* log_path;void* allocate;void* release;void* log;std::uint64_t flags;
    const std::uint32_t* features;std::uint32_t feature_count,application,engine;
    const char* engine_version;const char* project;std::uint32_t render_api;
};
static_assert(sizeof(SlPreferences)==144 && offsetof(SlPreferences,features)==96);
enum class Kind {sl_init,sl_query,sl_allocate,sl_loaded,sl_load,sl_function,ngx_requirements,ngx_create,ffx_create,ffx_query};
struct Entry {void* original=nullptr;HMODULE provider=nullptr;Kind kind{};std::string api;bool hooked=false;std::atomic<bool> reported=false;twmn_native_call::Thunk thunk;};
// Callbacks may run in third-party DLL detach, after ordinary CRT destruction.
inline auto& entries=*new std::map<std::pair<void*,Kind>,std::unique_ptr<Entry>>;
inline auto& mutex=*new std::recursive_mutex;
inline auto& providers=*new std::set<HMODULE>;
inline bool enabled=false;
inline std::uint32_t UnsupportedSl(){return sl_unsupported;}
inline std::uint32_t UnsupportedNgx(){return ngx_unsupported;}
inline std::uint32_t UnsupportedFfx(){return ffx_no_provider;}
inline std::uint32_t Ok(){return 0;}
inline void Report(Entry& entry) {
    if(entry.reported.exchange(true))return;
    twinmeleon::logging::WithConsole([&]{
        twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)
            <<"{\"event\":\"host_feature_unavailable\",\"feature\":\"frame_generation\",\"api\":"<<std::quoted(entry.api)
            <<",\"provider\":"<<reinterpret_cast<uintptr_t>(entry.provider)<<",\"reason\":\"host_presentation_not_supported\",\"scope\":\"private_host\",\"tick_ms\":"<<GetTickCount64()<<"}"<<std::endl;
    });
}
inline bool FfxFrameGeneration(std::uint64_t type) {
    const auto effect=type&0x00ff0000;
    return effect==0x00020000 || effect==0x00030000; // frame generation and its DX12 swap chain
}
inline void* Select(Entry* entry,uintptr_t* arguments,uintptr_t*) {
    const auto error=GetLastError();
    struct Restore {DWORD error;~Restore(){SetLastError(error);}} restore{error};
    if(!enabled)return entry->original;
    switch(entry->kind) {
    case Kind::sl_init:
        if(const auto* preferences=reinterpret_cast<const SlPreferences*>(arguments[0]);preferences && preferences->features) {
            bool requested=false;
            for(unsigned i=0;i<preferences->feature_count;++i)requested|=preferences->features[i]==sl_fg;
            if(!requested)break;
            Report(*entry);
            // Reject the requested transaction before SL initializes NGX.
            // Partial success would leave the caller with missing FG bindings
            // and a live shared runtime. A non-FG initialization is untouched.
            return reinterpret_cast<void*>(&UnsupportedSl);
        }
        break;
    case Kind::sl_query:
    case Kind::sl_loaded:
    case Kind::sl_load:
    case Kind::sl_function:
        if(arguments[0]!=sl_fg || (entry->kind==Kind::sl_load && !arguments[1]))break;
        Report(*entry);
        if(entry->kind==Kind::sl_loaded) {
            if(arguments[1])*reinterpret_cast<bool*>(arguments[1])=false;
            return reinterpret_cast<void*>(&Ok);
        }
        if(entry->kind==Kind::sl_function && arguments[2])*reinterpret_cast<void**>(arguments[2])=nullptr;
        return reinterpret_cast<void*>(&UnsupportedSl);
    case Kind::sl_allocate:
        if(arguments[1]!=sl_fg)break;
        Report(*entry);return reinterpret_cast<void*>(&UnsupportedSl);
    case Kind::ngx_requirements:
        // FeatureDiscoveryInfo begins with the 32-bit API version and feature.
        if(!arguments[1] || reinterpret_cast<const std::uint32_t*>(arguments[1])[1]!=ngx_fg)break;
        Report(*entry);return reinterpret_cast<void*>(&UnsupportedNgx);
    case Kind::ngx_create:
        if(arguments[1]!=ngx_fg)break;
        if(arguments[3])*reinterpret_cast<void**>(arguments[3])=nullptr;
        Report(*entry);return reinterpret_cast<void*>(&UnsupportedNgx);
    case Kind::ffx_create:
        if(!arguments[1] || !FfxFrameGeneration(reinterpret_cast<const FfxHeader*>(arguments[1])->type))break;
        if(arguments[0])*reinterpret_cast<void**>(arguments[0])=nullptr;
        Report(*entry);return reinterpret_cast<void*>(&UnsupportedFfx);
    case Kind::ffx_query:
        if(arguments[0] || !arguments[1])break;
        if(const auto* query=reinterpret_cast<const FfxVersions*>(arguments[1]);query->header.type==4 && FfxFrameGeneration(query->create_type)) {
            if(query->count)*query->count=0;
            Report(*entry);return reinterpret_cast<void*>(&UnsupportedFfx);
        }
        break;
    }
    return entry->original;
}
inline FARPROC Resolve(HMODULE module,LPCSTR name,FARPROC result,decltype(&GetProcAddress) resolve,Entry** selected=nullptr) {
    if(!enabled || !result || reinterpret_cast<uintptr_t>(name)<=0xffff)return result;
    Kind kind;
    if(std::strcmp(name,"slInit")==0)kind=Kind::sl_init;
    else if(std::strcmp(name,"slIsFeatureSupported")==0 || std::strcmp(name,"slGetFeatureRequirements")==0
        || std::strcmp(name,"slEvaluateFeature")==0)kind=Kind::sl_query;
    else if(std::strcmp(name,"slAllocateResources")==0)kind=Kind::sl_allocate;
    else if(std::strcmp(name,"slIsFeatureLoaded")==0)kind=Kind::sl_loaded;
    else if(std::strcmp(name,"slSetFeatureLoaded")==0)kind=Kind::sl_load;
    else if(std::strcmp(name,"slGetFeatureFunction")==0)kind=Kind::sl_function;
    else if(std::strcmp(name,"ffxCreateContext")==0)kind=Kind::ffx_create;
    else if(std::strcmp(name,"ffxQuery")==0)kind=Kind::ffx_query;
    else if(std::strncmp(name,"NVSDK_NGX_D3D",13)==0) {
        const auto* suffix=std::strchr(name+13,'_');if(!suffix)return result;++suffix;
        if(std::strcmp(suffix,"GetFeatureRequirements")==0)kind=Kind::ngx_requirements;
        else if(std::strcmp(suffix,"CreateFeature")==0) {
            // Model DLLs export a different CreateFeature ABI. Only core APIs
            // with their own parameter factories take a feature identifier.
            const auto prefix=std::string(name,suffix);
            if(!resolve(module,(prefix+"GetCapabilityParameters").c_str())
                || !resolve(module,(prefix+"AllocateParameters").c_str())
                || !resolve(module,(prefix+"DestroyParameters").c_str()))return result;
            kind=Kind::ngx_create;
        } else return result;
    } else return result;
    const std::lock_guard lock(mutex);
    auto& entry=entries[{reinterpret_cast<void*>(result),kind}];
    if(!entry) {
        entry=std::make_unique<Entry>();entry->original=reinterpret_cast<void*>(result);entry->provider=module;entry->kind=kind;entry->api=name;
        entry->thunk.Init(entry.get(),reinterpret_cast<void*>(&Select),nullptr,true);
    }
    if(selected)*selected=entry.get();
    return reinterpret_cast<FARPROC>(entry->thunk.memory);
}
inline void Observe(HMODULE module,decltype(&GetProcAddress) resolve) {
    if(!enabled || !module)return;
    const std::lock_guard lock(mutex);
    if(providers.contains(module))return;
    const bool streamline=resolve(module,"slInit") && resolve(module,"slGetFeatureFunction");
    const bool ffx=resolve(module,"ffxCreateContext") && resolve(module,"ffxQuery");
    const auto core=[&](const char* prefix) {
        return resolve(module,(std::string(prefix)+"GetCapabilityParameters").c_str())
            && resolve(module,(std::string(prefix)+"AllocateParameters").c_str())
            && resolve(module,(std::string(prefix)+"DestroyParameters").c_str());
    };
    const bool ngx=core("NVSDK_NGX_D3D12_") || core("NVSDK_NGX_D3D11_");
    if(!streamline && !ffx && !ngx)return;
    for(const auto* name:{"slInit","slIsFeatureSupported","slGetFeatureRequirements","slAllocateResources","slEvaluateFeature","slIsFeatureLoaded","slSetFeatureLoaded","slGetFeatureFunction","ffxCreateContext","ffxQuery",
        "NVSDK_NGX_D3D12_CreateFeature","NVSDK_NGX_D3D12_GetFeatureRequirements","NVSDK_NGX_D3D11_CreateFeature","NVSDK_NGX_D3D11_GetFeatureRequirements"}) {
        if((name[0]=='s' && !streamline) || (name[0]=='f' && !ffx))continue;
        if(name[0]=='N' && !ngx)continue;
        const auto target=resolve(module,name);if(!target)continue;
        Entry* selected=nullptr;const auto wrapper=Resolve(module,name,target,resolve,&selected);if(!selected)continue;
        auto& entry=*selected;
        if(entry.hooked)continue;
        HMODULE retained=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,reinterpret_cast<LPCWSTR>(target),&retained))throw std::runtime_error("FG capability provider retention failed");
        twmn_native_entry::Install(reinterpret_cast<void*>(target),reinterpret_cast<void*>(wrapper),&entry.original,name);
        entry.hooked=true;
    }
    providers.insert(module);
}
inline FARPROC Publish(HMODULE module,LPCSTR name,FARPROC result,decltype(&GetProcAddress) resolve) {
    Entry* selected=nullptr;
    const auto wrapper=Resolve(module,name,result,resolve,&selected);
    if(enabled && result && reinterpret_cast<uintptr_t>(name)>0xffff
        && (std::strncmp(name,"sl",2)==0 || std::strncmp(name,"ffx",3)==0 || (selected && std::strncmp(name,"NVSDK_NGX_",10)==0)))Observe(module,resolve);
    return selected && selected->hooked?result:wrapper;
}
inline void Enable() {
    enabled=true;
    twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)
        <<"{\"event\":\"host_capability\",\"frame_generation\":false,\"scope\":\"private_host\"}"<<std::endl;
}
}
