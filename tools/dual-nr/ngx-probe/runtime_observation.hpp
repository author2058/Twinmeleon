#pragma once
#include <d3d11_4.h>
#include "ngx_abi.hpp"
#include "replay_policy.hpp"
#include "../diagnostic_logging.hpp"
#include "present_callback_cost.hpp"
#include "public_runtime_events.hpp"
#include "model_argument_diagnostic.hpp"
#include "host_fg_capabilities.hpp"
#include "native_entry_hook.hpp"
#include <reshade_events.hpp>
#include <MinHook.h>
#include <iostream>
#include <iomanip>
#include <atomic>
#include <string>
#include <stdexcept>
#include <cstring>
#include <intrin.h>
#include <syncstream>
#include <chrono>
#include <map>
#include <mutex>
#include <set>
#include <tuple>
#include <type_traits>
#include <utility>
#include <tlhelp32.h>

// Public boundary observations, not a plugin-name classifier or proof of image
// correctness. Keep all original callbacks, parameters and return values.
namespace ngx_observation {
using RegisterAddon=bool(*)(void*,unsigned);
using RegisterEvent=void(*)(reshade::addon_event,void*);
using RegisterEventForAddon=void(*)(void*,reshade::addon_event,void*);
using UnregisterAddon=void(*)(void*);
using ResolveExport=FARPROC(WINAPI*)(HMODULE,LPCSTR);
inline RegisterAddon register_addon=nullptr;
inline RegisterEvent register_event=nullptr;
inline RegisterEvent unregister_event=nullptr;
inline RegisterEventForAddon register_event_for_addon=nullptr,unregister_event_for_addon=nullptr;
inline UnregisterAddon unregister_addon=nullptr;
inline ResolveExport resolve_export=nullptr;
inline ResolveExport resolve_kernel32=nullptr,resolve_kernelbase=nullptr;
inline thread_local unsigned export_lookup_depth=0;
inline decltype(&CreateToolhelp32Snapshot) create_snapshot=nullptr;
inline decltype(&Module32FirstW) module_first=nullptr,module_next=nullptr;
inline decltype(&GetModuleHandleA) module_handle_a=nullptr;
inline decltype(&GetModuleHandleW) module_handle_w=nullptr;
inline thread_local unsigned module_lookup_depth=0;
struct ModuleLookupScope { bool outer=module_lookup_depth++==0;~ModuleLookupScope(){--module_lookup_depth;} };
inline std::string ModuleName(const wchar_t* name) {
    const auto size=WideCharToMultiByte(CP_UTF8,0,name,-1,nullptr,0,nullptr,nullptr);std::string result(size,'\0');
    if(size){WideCharToMultiByte(CP_UTF8,0,name,-1,result.data(),size,nullptr,nullptr);result.pop_back();}return result;
}
inline HMODULE WINAPI ModuleHandleA(LPCSTR name) {
    ModuleLookupScope scope;
    const auto result=module_handle_a(name);const auto error=GetLastError();
    if(scope.outer && name && ngx_callback_cost::executing){const auto size=MultiByteToWideChar(CP_ACP,0,name,-1,nullptr,0);std::wstring wide(size,L'\0');
        if(size){MultiByteToWideChar(CP_ACP,0,name,-1,wide.data(),size);ngx_callback_cost::Lookup(ModuleName(wide.c_str()),result!=nullptr);}}
    SetLastError(error);return result;
}
inline HMODULE WINAPI ModuleHandleW(LPCWSTR name) {
    ModuleLookupScope scope;
    const auto result=module_handle_w(name);const auto error=GetLastError();
    if(scope.outer && name && ngx_callback_cost::executing)ngx_callback_cost::Lookup(ModuleName(name),result!=nullptr);
    SetLastError(error);return result;
}
inline HANDLE WINAPI Snapshot(DWORD flags,DWORD process) {
    auto* entry=ngx_callback_cost::executing;
    if(!entry)return create_snapshot(flags,process);
    const auto incoming=GetLastError();const auto started=std::chrono::steady_clock::now();SetLastError(incoming);
    const auto result=create_snapshot(flags,process);const auto error=GetLastError();
    entry->snapshot.nanoseconds.fetch_add(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count(),std::memory_order_relaxed);
    entry->snapshot.calls.fetch_add(1,std::memory_order_relaxed);SetLastError(error);return result;
}
inline BOOL ModuleWalk(decltype(&Module32FirstW) original,HANDLE snapshot,LPMODULEENTRY32W module) {
    auto* entry=ngx_callback_cost::executing;if(!entry)return original(snapshot,module);
    const auto incoming=GetLastError();const auto started=std::chrono::steady_clock::now();SetLastError(incoming);
    const auto result=original(snapshot,module);const auto error=GetLastError();
    entry->module_walk.nanoseconds.fetch_add(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count(),std::memory_order_relaxed);
    entry->module_walk.calls.fetch_add(1,std::memory_order_relaxed);SetLastError(error);return result;
}
inline BOOL WINAPI ModuleFirst(HANDLE snapshot,LPMODULEENTRY32W module){return ModuleWalk(module_first,snapshot,module);}
inline BOOL WINAPI ModuleNext(HANDLE snapshot,LPMODULEENTRY32W module){return ModuleWalk(module_next,snapshot,module);}
inline HMODULE ngx_module=nullptr;
inline FARPROC (*resolve_host_graphics_export)(HMODULE,LPCSTR,FARPROC)=nullptr;
inline void (*prepare_driver_boundary)(HMODULE)=nullptr;
inline void (*observe_driver_call)(HMODULE,const char*,const uintptr_t*,const uintptr_t*)=nullptr;
inline thread_local unsigned source_request_depth=0;
struct SourceRequestScope {
    SourceRequestScope(){++source_request_depth;}
    ~SourceRequestScope(){--source_request_depth;}
};
struct IndependentRequest {
    uintptr_t list=0,handle=0,color=0,output=0;
    unsigned creation_sequence=0,evaluation_sequence=0;
    bool confirmed=false,ambiguous=false;
};
// Public hooks remain callable during add-on DLL teardown, after CRT globals.
inline auto& request_mutex=*new std::mutex;
inline auto& independent_requests=*new std::map<std::pair<HMODULE,uintptr_t>,IndependentRequest>;
inline std::atomic<bool> independent_input=false;
inline ngx_replay::Policy replay_policy=ngx_replay::Policy::automatic;
inline void RefreshInputOwnership() {
    bool owned=false;for(const auto& [key,request]:independent_requests)owned|=request.confirmed;
    independent_input=owned;
}
inline void RetireRequest(const void* object,bool parameters) {
    const std::lock_guard lock(request_mutex);
    for(auto it=independent_requests.begin();it!=independent_requests.end();) {
        if((parameters?it->first.second:it->second.handle)==reinterpret_cast<uintptr_t>(object))it=independent_requests.erase(it);
        else ++it;
    }
    const bool was_owned=independent_input.load();RefreshInputOwnership();
    if(was_owned!=independent_input.load())twinmeleon::logging::WithConsole([&]{std::osyncstream(std::cout)<<"{\"event\":\"host_input_ownership_retired\",\"object\":"<<reinterpret_cast<uintptr_t>(object)<<",\"early_supply\":"<<(ngx_replay::Enabled(replay_policy,false)?"true":"false")<<",\"tick_ms\":"<<GetTickCount64()<<"}"<<std::endl;});
}
inline ID3D11Device *proxy_device11=nullptr,*native_device11=nullptr;
inline ID3D11DeviceContext *proxy_context11=nullptr,*native_context11=nullptr;
inline ID3D12Device *proxy_device=nullptr,*native_device=nullptr;
inline ID3D12GraphicsCommandList *proxy_list=nullptr,*native_list=nullptr;
inline std::atomic<unsigned> sequence=0;
inline std::atomic<const char*> phase="bootstrap";
inline auto Time() {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
inline uintptr_t Owner(const void* address) {
    MEMORY_BASIC_INFORMATION memory{};
    return VirtualQuery(address,&memory,sizeof(memory))?reinterpret_cast<uintptr_t>(memory.AllocationBase):0;
}
inline void Context(const char* stage,unsigned frame) {phase=stage;sequence=frame;}
inline void ConfirmSceneRequest(unsigned frame,unsigned writes) {
    if(!writes)return;
    const std::lock_guard lock(request_mutex);
    for(auto& [key,request]:independent_requests) {
        if(request.confirmed || request.ambiguous || !request.handle || request.evaluation_sequence!=frame)continue;
        request.confirmed=true;RefreshInputOwnership();
        twinmeleon::logging::WithConsole([&]{std::osyncstream(std::cout)<<"{\"event\":\"host_input_ownership\",\"sequence\":"<<frame
            <<",\"owner\":\"plugin_scene_request\",\"feature\":"<<ngx_abi::super_sampling
            <<",\"module\":"<<reinterpret_cast<uintptr_t>(key.first)<<",\"parameters\":"<<key.second
            <<",\"handle\":"<<request.handle<<",\"list\":"<<request.list
            <<",\"creation_sequence\":"<<request.creation_sequence<<",\"evaluation_sequence\":"<<request.evaluation_sequence
            <<",\"color\":"<<request.color<<",\"output\":"<<request.output<<",\"scene_writes\":"<<writes
            <<",\"early_supply\":"<<(ngx_replay::Enabled(replay_policy,true)?"true":"false")<<",\"ngx_result_observed\":false}"<<std::endl;});
    }
}
// Observe public arguments before the caller-preserving tail jump. A call
// outside our replay scope is not by itself proof of an independent producer.
inline void DriverRequest(HMODULE module,const char* operation,const uintptr_t* registers,const uintptr_t* stack) {
    const bool api11=std::strstr(operation,".context")!=nullptr;
    const bool create=std::strncmp(operation,"CreateFeature.",14)==0;
    if(!create && std::strncmp(operation,"EvaluateFeature.",16)!=0)return;
    auto* parameters=reinterpret_cast<ngx_abi::Parameters*>(registers[2]);
    ID3D12Resource *color=nullptr,*output=nullptr;
    const auto color_result=parameters?(api11?parameters->Get("Color",reinterpret_cast<ID3D11Resource**>(&color)):parameters->Get("Color",&color)):ngx_abi::invalid_parameter;
    const auto output_result=parameters?(api11?parameters->Get("Output",reinterpret_cast<ID3D11Resource**>(&output)):parameters->Get("Output",&output)):ngx_abi::invalid_parameter;
    if(!source_request_depth && parameters) {
        const std::lock_guard lock(request_mutex);
        const auto key=std::make_pair(module,registers[2]);
        if(create) {
            if(registers[1]==ngx_abi::super_sampling) {
                independent_requests[key]={registers[0],0,0,0,sequence.load()};RefreshInputOwnership();
            } else if(const auto found=independent_requests.find(key);found!=independent_requests.end() && !found->second.handle) {
                // A reused parameter block does not identify the feature of a
                // later Evaluate. Keep the ambiguity rather than guess a route.
                found->second.ambiguous=true;
            }
        } else if(const auto found=independent_requests.find(key);found!=independent_requests.end()) {
            auto& request=found->second;
            const auto current_phase=phase.load();
            const bool scene=std::strcmp(current_phase,"scene_fx")==0 || std::strcmp(current_phase,"scene_present")==0;
            if(!request.ambiguous && scene && registers[0]==request.list && registers[1]
                && (!request.handle || request.handle==registers[1]) && color && output
                && ngx_abi::Succeeded(color_result) && ngx_abi::Succeeded(output_result)) {
                request.handle=registers[1];request.color=reinterpret_cast<uintptr_t>(color);request.output=reinterpret_cast<uintptr_t>(output);
                request.evaluation_sequence=sequence.load();
            }
        }
    }
    twinmeleon::logging::WithConsole([&]{if(twmn_diagnostics::Detailed())twmn_diagnostics::Record(std::cout)<<"{\"event\":\"host_ngx_request_origin\",\"operation\":"<<std::quoted(operation)
        <<",\"module\":"<<reinterpret_cast<uintptr_t>(module)<<",\"caller_owner\":"<<Owner(reinterpret_cast<void*>(stack[-5]))
        <<",\"origin\":"<<std::quoted(source_request_depth?"game_replay":"outside_game_replay")
        <<",\"feature\":"<<(create?registers[1]:0)<<",\"handle\":"<<(create?0:registers[1])
        <<",\"parameters\":"<<registers[2]<<",\"list\":"<<registers[0]
        <<",\"color\":"<<reinterpret_cast<uintptr_t>(color)<<",\"color_result\":"<<color_result
        <<",\"output\":"<<reinterpret_cast<uintptr_t>(output)<<",\"output_result\":"<<output_result
        <<",\"host_sequence_at_call\":"<<sequence.load()<<",\"host_phase_at_call\":"<<std::quoted(phase.load())
        <<",\"result_observed\":false}"<<std::endl;});
}
inline void BindObjects(ID3D12Device* proxy,ID3D12Device* native,ID3D12GraphicsCommandList* list,ID3D12GraphicsCommandList* original) {
    proxy_device=proxy;native_device=native;proxy_list=list;native_list=original;
}
template<class T> inline T* DriverObject(T* object,T* proxy,T* native,const char* kind) {
    const auto actual=object==proxy && native?native:object;
    twinmeleon::logging::WithConsole([&]{if(twmn_diagnostics::Detailed())twmn_diagnostics::Record(std::cout)<<"{\"event\":\"host_ngx_driver_object\",\"kind\":"<<std::quoted(kind)<<",\"incoming\":"<<reinterpret_cast<uintptr_t>(object)<<",\"native\":"<<reinterpret_cast<uintptr_t>(actual)<<",\"converted\":"<<(actual!=object?"true":"false")<<",\"host_sequence_at_call\":"<<sequence.load()<<",\"host_phase_at_call\":"<<std::quoted(phase.load())<<"}"<<std::endl;});
    return actual;
}
inline void Event(const char* name,unsigned frame) {
    twinmeleon::logging::WithConsole([&]{
        static std::mutex mutex;
        static std::set<std::string> reported_events;
        std::scoped_lock lock(mutex);
        const bool first=reported_events.insert(name).second;
        if(!twmn_diagnostics::Detailed() && !first) return;
        twmn_diagnostics::Record(std::cout,!first)<<"{\"event\":\"host_public_event\",\"name\":"<<std::quoted(name)<<",\"sequence\":"<<frame<<",\"tick_ms\":"<<GetTickCount64()<<"}"<<std::endl;
    });
}
inline bool Register(void* module,unsigned api) {
    const auto accepted=register_addon(module,api);
    ngx_public_events::Addon(module,accepted);
    twinmeleon::logging::WithConsole([&]{std::cout<<"{\"event\":\"host_addon_registration\",\"unix_ms\":"<<Time()<<",\"module\":"<<reinterpret_cast<uintptr_t>(module)<<",\"api\":"<<api<<",\"accepted\":"<<(accepted?"true":"false")<<"}"<<std::endl;});
    return accepted;
}
inline void Subscription(const char* operation,void* module,reshade::addon_event event,void* callback,void* forwarded) {
    ngx_public_events::Subscription(std::strcmp(operation,"register")==0,module?module:reinterpret_cast<void*>(Owner(callback)),event,callback,forwarded);
    // The public function returns void; do not label an attempted registration
    // as accepted, or subscription as execution.
    twinmeleon::logging::WithConsole([&]{std::osyncstream(std::cout)<<"{\"event\":\"host_event_subscription\",\"unix_ms\":"<<Time()<<",\"operation\":"<<std::quoted(operation)<<",\"module\":"<<reinterpret_cast<uintptr_t>(module)<<",\"event_id\":"<<static_cast<unsigned>(event)<<",\"callback\":"<<reinterpret_cast<uintptr_t>(callback)<<",\"owner\":"<<Owner(callback)<<",\"acceptance\":\"not_observable\"}"<<std::endl;});
}
inline thread_local unsigned subscription_depth=0;
struct SubscriptionScope {SubscriptionScope(){++subscription_depth;}~SubscriptionScope(){--subscription_depth;}};
inline void* ObservedCallback(reshade::addon_event event,void* callback,bool registering) {
    if(subscription_depth!=1 || !register_event_for_addon || !unregister_event_for_addon)return callback;
    const auto timed=registering?ngx_callback_cost::Wrap(event,callback):ngx_callback_cost::Registered(event,callback);
    return ngx_public_events::Wrap(event,timed,registering);
}
inline void* CallbackOwner(void* module,void* callback,void* observed) {
    // A timing trampoline belongs to this host; retain the original add-on's ownership.
    return module || callback==observed?module:reinterpret_cast<void*>(Owner(callback));
}
inline void Subscribe(reshade::addon_event event,void* callback) {
    SubscriptionScope scope;const auto observed=ObservedCallback(event,callback,true);const auto owner=CallbackOwner(nullptr,callback,observed);
    if(owner)register_event_for_addon(owner,event,observed);else register_event(event,observed);
    if(subscription_depth==1)Subscription("register",owner,event,callback,observed);
}
inline void Unsubscribe(reshade::addon_event event,void* callback) {
    callback=ngx_callback_cost::Original(event,ngx_public_events::Original(event,callback));
    SubscriptionScope scope;const auto observed=ObservedCallback(event,callback,false);const auto owner=CallbackOwner(nullptr,callback,observed);
    if(owner)unregister_event_for_addon(owner,event,observed);else unregister_event(event,observed);
    if(subscription_depth==1)Subscription("unregister",owner,event,callback,observed);
}
inline void SubscribeForAddon(void* module,reshade::addon_event event,void* callback) {
    SubscriptionScope scope;const auto observed=ObservedCallback(event,callback,true);const auto owner=CallbackOwner(module,callback,observed);
    register_event_for_addon(owner,event,observed);if(subscription_depth==1)Subscription("register",owner,event,callback,observed);
}
inline void UnsubscribeForAddon(void* module,reshade::addon_event event,void* callback) {
    callback=ngx_callback_cost::Original(event,ngx_public_events::Original(event,callback));
    SubscriptionScope scope;const auto observed=ObservedCallback(event,callback,false);const auto owner=CallbackOwner(module,callback,observed);
    unregister_event_for_addon(owner,event,observed);if(subscription_depth==1)Subscription("unregister",owner,event,callback,observed);
}
inline void Unregister(void* module) {
    unregister_addon(module);
    ngx_public_events::RemoveAddon(module);
    twinmeleon::logging::WithConsole([&]{std::osyncstream(std::cout)<<"{\"event\":\"host_addon_unregistration\",\"unix_ms\":"<<Time()<<",\"module\":"<<reinterpret_cast<uintptr_t>(module)<<"}"<<std::endl;});
}
inline void NgxResult(const char* operation,ngx_abi::Result result,const void* object=nullptr) {
    twinmeleon::logging::WithConsole([&]{std::osyncstream(std::cout)<<"{\"event\":\"host_ngx_lifecycle_observed\",\"unix_ms\":"<<Time()<<",\"operation\":"<<std::quoted(operation)<<",\"result\":"<<result<<",\"object\":"<<reinterpret_cast<uintptr_t>(object)<<",\"host_sequence_at_call\":"<<sequence.load()<<",\"host_phase_at_call\":"<<std::quoted(phase.load())<<"}"<<std::endl;});
}
inline ngx_abi::Result Init(ngx_abi::InitProject next,const char* project,unsigned type,const char* engine,const wchar_t* path,ID3D12Device* device,const ngx_abi::Common* common,ngx_abi::Version version) {
    const auto result=next(project,type,engine,path,device,common,version);NgxResult("Init_with_ProjectID",result,device);return result;
}
inline ngx_abi::Result Allocate(ngx_abi::ParameterFactory next,ngx_abi::Parameters** parameters) {const auto result=next(parameters);if(ngx_abi::Succeeded(result) && parameters && !ngx_pixels::Config().directory.empty())ngx_parameters::Attach(*parameters,true,false);NgxResult("AllocateParameters",result,ngx_abi::Succeeded(result) && parameters?*parameters:nullptr);return result;}
inline ngx_abi::Result Capabilities(ngx_abi::ParameterFactory next,ngx_abi::Parameters** parameters) {const auto result=next(parameters);if(ngx_abi::Succeeded(result) && parameters && !ngx_pixels::Config().directory.empty())ngx_parameters::Attach(*parameters,true,true);NgxResult("GetCapabilityParameters",result,ngx_abi::Succeeded(result) && parameters?*parameters:nullptr);return result;}
inline ngx_abi::Result Destroy(ngx_abi::DestroyParameters next,ngx_abi::Parameters* parameters) {if(!ngx_pixels::Config().directory.empty())ngx_parameters::Detach(parameters);const auto result=next(parameters);if(ngx_abi::Succeeded(result))RetireRequest(parameters,true);NgxResult("DestroyParameters",result,parameters);return result;}
inline ngx_abi::Result Release(ngx_abi::ReleaseFeature next,ngx_abi::Handle* handle) {const auto result=next(handle);if(ngx_abi::Succeeded(result))RetireRequest(handle,false);NgxResult("ReleaseFeature",result,handle);return result;}
inline ngx_abi::Result Shutdown(ngx_abi::Shutdown next,ID3D12Device* device) {const auto result=next(device);NgxResult("Shutdown1",result,device);return result;}
inline std::mutex missing_exports_mutex;
inline std::set<std::tuple<uintptr_t,uintptr_t,std::string>> missing_exports;
inline void MissingExport(HMODULE module,LPCSTR name,uintptr_t caller,DWORD error) {
    twinmeleon::logging::WithConsole([&]{
        static thread_local bool reporting=false;
        if(reporting || caller==reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)))return;
        struct Guard {bool& value;Guard(bool& v):value(v){value=true;}~Guard(){value=false;}} guard(reporting);
        const bool ordinal=reinterpret_cast<uintptr_t>(name)<=0xffff;
        const std::string query=ordinal?"#"+std::to_string(reinterpret_cast<uintptr_t>(name)):name;
        {std::scoped_lock lock(missing_exports_mutex);if(!missing_exports.emplace(reinterpret_cast<uintptr_t>(module),caller,query).second)return;}
        wchar_t path[32768]{};if(module)GetModuleFileNameW(module,path,32768);
        twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_export_unavailable\",\"export\":"<<std::quoted(query)
            <<",\"ordinal\":"<<(ordinal?"true":"false")<<",\"requested_module\":"<<reinterpret_cast<uintptr_t>(module)<<",\"module_path\":"<<std::quoted(ModuleName(path))
            <<",\"caller_owner\":"<<caller<<",\"win32\":"<<error<<",\"host_phase_at_call\":"<<std::quoted(phase.load())<<",\"host_sequence_at_call\":"<<sequence.load()<<",\"tick_ms\":"<<GetTickCount64()<<"}"<<std::endl;
    });
}
inline FARPROC ResolveAt(ResolveExport original,HMODULE module,LPCSTR name,uintptr_t return_address) {
    struct Scope {bool outer=export_lookup_depth++==0;~Scope(){--export_lookup_depth;}} scope;
    const auto result=original(module,name);
    const auto error=GetLastError();
    if(!scope.outer){SetLastError(error);return result;}
    const auto caller=Owner(reinterpret_cast<void*>(return_address));
    if(prepare_driver_boundary && reinterpret_cast<uintptr_t>(name)>0xffff && std::strncmp(name,"NVSDK_NGX_",10)==0)prepare_driver_boundary(module);
    if(!result)MissingExport(module,name,caller,error);
    const auto capability=ngx_host::fg_capabilities::Publish(module,name,result,resolve_export);
    const auto modeled=ngx_model_arguments::Resolve(module,name,capability,resolve_export);
    const auto wrapped=resolve_host_graphics_export?resolve_host_graphics_export(module,name,modeled):modeled;
    // Ignore ordinal lookups and our own loader's resolutions. Plugin queries
    // remain observable before provider DllMain returns and after later loads.
    if(reinterpret_cast<uintptr_t>(name)>0xffff && caller!=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))
        && (std::strncmp(name,"ReShade",7)==0 || std::strncmp(name,"NVSDK_NGX_",10)==0)) {
        MEMORY_BASIC_INFORMATION memory{};if(wrapped)VirtualQuery(reinterpret_cast<void*>(wrapped),&memory,sizeof(memory));
        twinmeleon::logging::WithConsole([&]{std::osyncstream(std::cout)<<"{\"event\":\"host_public_export_resolution\",\"unix_ms\":"<<Time()<<",\"export\":"<<std::quoted(name)<<",\"requested_module\":"<<reinterpret_cast<uintptr_t>(module)<<",\"resolved_owner\":"<<Owner(reinterpret_cast<void*>(result))<<",\"resolved_address\":"<<reinterpret_cast<uintptr_t>(result)<<",\"published_owner\":"<<Owner(reinterpret_cast<void*>(wrapped))<<",\"published_address\":"<<reinterpret_cast<uintptr_t>(wrapped)<<",\"published_memory_type\":"<<memory.Type<<",\"caller_owner\":"<<caller<<",\"resolved\":"<<(result?"true":"false")<<",\"host_phase_at_call\":"<<std::quoted(phase.load())<<",\"host_sequence_at_call\":"<<sequence.load()<<",\"tick_ms\":"<<GetTickCount64()<<"}"<<std::endl;});
    }
    SetLastError(error);
    return wrapped;
}
inline FARPROC WINAPI Resolve(HMODULE module,LPCSTR name) {return ResolveAt(resolve_kernel32,module,name,reinterpret_cast<uintptr_t>(_ReturnAddress()));}
inline FARPROC WINAPI ResolveKernelBase(HMODULE module,LPCSTR name) {return ResolveAt(resolve_kernelbase,module,name,reinterpret_cast<uintptr_t>(_ReturnAddress()));}
inline void Begin() {
    const auto target=reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"GetProcAddress"));
    const auto base_target=reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"KernelBase.dll"),"GetProcAddress"));
    auto status=MH_CreateHook(target,reinterpret_cast<void*>(&Resolve),reinterpret_cast<void**>(&resolve_kernel32));
    if(status!=MH_OK)throw std::runtime_error("Export observation hook create status="+std::to_string(status));
    resolve_export=resolve_kernel32;
    status=MH_EnableHook(target);
    if(status!=MH_OK)throw std::runtime_error("Export observation hook enable status="+std::to_string(status));
    if(base_target && base_target!=target) {
        status=MH_CreateHook(base_target,reinterpret_cast<void*>(&ResolveKernelBase),reinterpret_cast<void**>(&resolve_kernelbase));
        if(status!=MH_OK)throw std::runtime_error("KernelBase export observation hook create status="+std::to_string(status));
        // Internal resolutions use the bottom implementation, not either hook.
        resolve_export=resolve_kernelbase;
        status=MH_EnableHook(base_target);
        if(status!=MH_OK)throw std::runtime_error("KernelBase export observation hook enable status="+std::to_string(status));
    }
}
inline ngx_abi::Result Create(ngx_abi::CreateFeature next,ID3D12GraphicsCommandList* list,ngx_abi::Feature feature,ngx_abi::Parameters* parameters,ngx_abi::Handle** handle) {
    const auto result=next(list,feature,parameters,handle);
    twinmeleon::logging::WithConsole([&]{std::cout<<"{\"event\":\"host_ngx_creation_observed\",\"feature\":"<<static_cast<unsigned>(feature)<<",\"result\":"<<static_cast<unsigned>(result)<<",\"host_sequence_at_call\":"<<sequence.load()<<",\"host_phase_at_call\":"<<std::quoted(phase.load())<<"}"<<std::endl;});
    return result;
}
inline ngx_abi::Result Evaluate(ngx_abi::EvaluateFeature next,ID3D12GraphicsCommandList* list,const ngx_abi::Handle* handle,ngx_abi::Parameters* parameters,ngx_abi::Progress callback) {
    const auto result=next(list,handle,parameters,callback);
    twinmeleon::logging::WithConsole([&]{if(twmn_diagnostics::Detailed() || ngx_abi::Failed(result))twmn_diagnostics::Record(std::cout,!ngx_abi::Failed(result))<<"{\"event\":\"host_ngx_evaluation_observed\",\"result\":"<<static_cast<unsigned>(result)<<",\"host_sequence_at_call\":"<<sequence.load()<<",\"host_phase_at_call\":"<<std::quoted(phase.load())<<",\"list\":"<<reinterpret_cast<uintptr_t>(list)<<"}"<<std::endl;});
    return result;
}
template<class T> void Hook(HMODULE module,const char* name,void* replacement,T& original) {
    const auto target=reinterpret_cast<void*>(resolve_export?resolve_export(module,name):GetProcAddress(module,name));
    if(!target)return;
    twmn_native_entry::Install(target,replacement,reinterpret_cast<void**>(&original),name);
    twinmeleon::logging::WithConsole([&]{std::cout<<"{\"event\":\""<<(twmn_native_entry::deferred?"host_public_observer_prepared":"host_public_observer_installed")<<"\",\"export\":"<<std::quoted(name)<<",\"owner\":"<<Owner(target)<<",\"provider_dllmain_already_ran\":true}"<<std::endl;});
}
// Each actual export owns its continuation, including proxy -> driver chains.
// Bind once at module discovery; calls use no registry lookup or shared cursor.
template<class Function> struct NgxCall;
template<class Result,class... Args> struct NgxCall<Result(*)(Args...)> {
    using Function=Result(*)(Args...);
    using Observer=Result(*)(Function,Args...);
    Function next=nullptr;Observer observer=nullptr;twmn_native_call::Thunk thunk;
    template<class T> static T Argument(uintptr_t value) {if constexpr(std::is_pointer_v<T>)return reinterpret_cast<T>(value);else return static_cast<T>(value);}
    template<size_t... I> Result Invoke(const uintptr_t* registers,const uintptr_t* stack,std::index_sequence<I...>) {return observer(next,Argument<Args>(I<4?registers[I]:stack[I-4])...);}
    static uintptr_t Call(NgxCall* entry,const uintptr_t* registers,const uintptr_t* stack) {return static_cast<uintptr_t>(entry->Invoke(registers,stack,std::index_sequence_for<Args...>{}));}
};
template<class Function> void ObserveNgx(HMODULE module,const char* name,typename NgxCall<Function>::Observer observer) {
    const auto target=reinterpret_cast<void*>(resolve_export?resolve_export(module,name):GetProcAddress(module,name));if(!target)return;
    static auto& calls=*new std::map<void*,std::unique_ptr<NgxCall<Function>>>;
    if(calls.contains(target))return;
    auto entry=std::make_unique<NgxCall<Function>>();entry->observer=observer;
    entry->thunk.InitResult(entry.get(),reinterpret_cast<void*>(&NgxCall<Function>::Call));
    twmn_native_entry::Install(target,entry->thunk.memory,reinterpret_cast<void**>(&entry->next),name);
    calls.emplace(target,std::move(entry));
    twinmeleon::logging::WithConsole([&]{std::cout<<"{\"event\":\""<<(twmn_native_entry::deferred?"host_public_observer_prepared":"host_public_observer_installed")<<"\",\"export\":"<<std::quoted(name)<<",\"owner\":"<<Owner(target)<<",\"provider_dllmain_already_ran\":true}"<<std::endl;});
}
inline void ReShade(HMODULE module) {
    twmn_native_entry::Batch("ReShade observation",[&] {
    if(ngx_cost::Enabled() && !create_snapshot) {
        Hook(GetModuleHandleW(L"kernel32.dll"),"CreateToolhelp32Snapshot",reinterpret_cast<void*>(&Snapshot),create_snapshot);
        Hook(GetModuleHandleW(L"kernel32.dll"),"Module32FirstW",reinterpret_cast<void*>(&ModuleFirst),module_first);
        Hook(GetModuleHandleW(L"kernel32.dll"),"Module32NextW",reinterpret_cast<void*>(&ModuleNext),module_next);
        Hook(GetModuleHandleW(L"kernel32.dll"),"GetModuleHandleA",reinterpret_cast<void*>(&ModuleHandleA),module_handle_a);
        Hook(GetModuleHandleW(L"kernel32.dll"),"GetModuleHandleW",reinterpret_cast<void*>(&ModuleHandleW),module_handle_w);
    }
    Hook(module,"ReShadeRegisterAddon",reinterpret_cast<void*>(&Register),register_addon);
    Hook(module,"ReShadeUnregisterAddon",reinterpret_cast<void*>(&Unregister),unregister_addon);
    // Both public entry forms may be called directly or one may call the other.
    // A thread-local depth avoids counting their nested forwarding twice.
    Hook(module,"ReShadeRegisterEvent",reinterpret_cast<void*>(&Subscribe),register_event);
    Hook(module,"ReShadeRegisterEventForAddon",reinterpret_cast<void*>(&SubscribeForAddon),register_event_for_addon);
    Hook(module,"ReShadeUnregisterEvent",reinterpret_cast<void*>(&Unsubscribe),unregister_event);
    Hook(module,"ReShadeUnregisterEventForAddon",reinterpret_cast<void*>(&UnsubscribeForAddon),unregister_event_for_addon);
    });
}
inline void Ngx(HMODULE module,bool driver=false) {
    twmn_native_entry::Batch("NGX D3D12 observation",[&] {
    static auto& observed=*new std::set<HMODULE>;
    ngx_module=module;if(!observed.insert(module).second)return;
    if(driver && prepare_driver_boundary)prepare_driver_boundary(module);
    ObserveNgx<ngx_abi::InitProject>(module,"NVSDK_NGX_D3D12_Init_with_ProjectID",&Init);
    ObserveNgx<ngx_abi::ParameterFactory>(module,"NVSDK_NGX_D3D12_AllocateParameters",&Allocate);
    ObserveNgx<ngx_abi::ParameterFactory>(module,"NVSDK_NGX_D3D12_GetCapabilityParameters",&Capabilities);
    ObserveNgx<ngx_abi::DestroyParameters>(module,"NVSDK_NGX_D3D12_DestroyParameters",&Destroy);
    ObserveNgx<ngx_abi::ReleaseFeature>(module,"NVSDK_NGX_D3D12_ReleaseFeature",&Release);
    // The driver's shutdown has a distinct two-argument ABI and is handled by
    // the existing driver adapter, never by this proxy wrapper.
    if(!driver)ObserveNgx<ngx_abi::Shutdown>(module,"NVSDK_NGX_D3D12_Shutdown1",&Shutdown);
    if(!driver || !prepare_driver_boundary) {
        ObserveNgx<ngx_abi::CreateFeature>(module,"NVSDK_NGX_D3D12_CreateFeature",&Create);
        ObserveNgx<ngx_abi::EvaluateFeature>(module,"NVSDK_NGX_D3D12_EvaluateFeature",&Evaluate);
    }
    });
}
inline HMODULE ngx_module11=nullptr;
inline ngx_abi::Result Destroy11(ngx_abi::DestroyParameters next,ngx_abi::Parameters* params) {const auto result=next(params);if(ngx_abi::Succeeded(result))RetireRequest(params,true);return result;}
inline ngx_abi::Result Release11(ngx_abi::ReleaseFeature next,ngx_abi::Handle* feature) {const auto result=next(feature);if(ngx_abi::Succeeded(result))RetireRequest(feature,false);return result;}
inline void Ngx11(HMODULE module) {
    twmn_native_entry::Batch("NGX D3D11 observation",[&] {
    static auto& observed=*new std::set<HMODULE>;
    ngx_module11=module;if(!observed.insert(module).second)return;
    ObserveNgx<ngx_abi::DestroyParameters>(module,"NVSDK_NGX_D3D11_DestroyParameters",&Destroy11);
    ObserveNgx<ngx_abi::ReleaseFeature>(module,"NVSDK_NGX_D3D11_ReleaseFeature",&Release11);
    });
}
// Like the existing input hooks, keep observers alive through plugin teardown.
// This isolated process owns their lifetime; there is no in-process DLL unload.
}
