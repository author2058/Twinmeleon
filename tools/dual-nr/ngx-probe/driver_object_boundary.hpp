#pragma once
#include "driver_mapping.hpp"
#include "native_call_thunk.hpp"
#include "native_entry_hook.hpp"
#include "driver_shutdown_result.hpp"
#include "runtime_observation.hpp"
#include <memory>
#include <mutex>

namespace ngx_driver::objects {
// The driver uses its caller's return address during initialization. Transform
// the argument, then tail-jump with the original caller and parameter stack.
using Thunk=twmn_native_call::Thunk;
struct Boundary {
    HMODULE module=nullptr;void* original=nullptr;unsigned argument=0;
    bool device=false,shutdown=false,normalize_objects=true,api11=false;const char* operation=nullptr;Thunk thunk;
};
struct Entry {HMODULE module=nullptr;bool api11=false;std::vector<std::unique_ptr<Boundary>> boundaries;};
inline std::filesystem::path mapping_path;
inline std::recursive_mutex mutex;
// Process lifetime: add-ons may still call the driver during DLL teardown.
inline auto& entries=*new std::vector<std::unique_ptr<Entry>>;
inline void Convert(Boundary* boundary,uintptr_t* registers,uintptr_t* stack) {
    // Public NGX callers pass only the device, including game replay through a
    // proxy. Only the separately scoped direct driver call supplies its result.
    if(boundary->shutdown) {
        const auto destination=reinterpret_cast<uintptr_t>(shutdown_result::Destination());
        twmn_gpu_shutdown::Emit("{\"event\":\"host_driver_shutdown_arguments\",\"operation\":"
            +twmn_gpu_shutdown::Quote(boundary->operation)+",\"incoming_result\":"+std::to_string(registers[1])
            +",\"result_destination\":"+std::to_string(destination)+",\"scoped_destination\":"
            +(shutdown_result::requested?"true":"false")+",\"tick_ms\":"+std::to_string(GetTickCount64())+"}");
        registers[1]=destination;
    }
    if(ngx_observation::observe_driver_call)ngx_observation::observe_driver_call(boundary->module,boundary->operation,registers,stack);
    if(!boundary->normalize_objects)return;
    auto& argument=boundary->argument<4?registers[boundary->argument]:stack[boundary->argument-4];
    if(boundary->api11) {
        if(boundary->device)argument=reinterpret_cast<uintptr_t>(ngx_observation::DriverObject(reinterpret_cast<ID3D11Device*>(argument),ngx_observation::proxy_device11,ngx_observation::native_device11,boundary->operation));
        else argument=reinterpret_cast<uintptr_t>(ngx_observation::DriverObject(reinterpret_cast<ID3D11DeviceContext*>(argument),ngx_observation::proxy_context11,ngx_observation::native_context11,boundary->operation));
        return;
    }
    if(boundary->device)argument=reinterpret_cast<uintptr_t>(ngx_observation::DriverObject(reinterpret_cast<ID3D12Device*>(argument),ngx_observation::proxy_device,ngx_observation::native_device,boundary->operation));
    else argument=reinterpret_cast<uintptr_t>(ngx_observation::DriverObject(reinterpret_cast<ID3D12GraphicsCommandList*>(argument),ngx_observation::proxy_list,ngx_observation::native_list,boundary->operation));
}
inline void Install(Entry& entry,void* target,unsigned argument,bool device,const char* operation,bool shutdown=false,bool normalize_objects=true) {
    const auto checkpoint=[&](const char* step) {
        twmn_gpu_shutdown::Emit("{\"event\":\"host_driver_boundary_step\",\"module\":"+std::to_string(reinterpret_cast<uintptr_t>(entry.module))+",\"operation\":"+twmn_gpu_shutdown::Quote(operation)+",\"step\":"+twmn_gpu_shutdown::Quote(step)+",\"tick_ms\":"+std::to_string(GetTickCount64())+"}");
    };
    checkpoint("thunk_prepare");
    entry.boundaries.push_back(std::make_unique<Boundary>());auto& boundary=*entry.boundaries.back();
    boundary.module=entry.module;boundary.argument=argument;boundary.device=device;boundary.operation=operation;boundary.shutdown=shutdown;boundary.normalize_objects=normalize_objects;boundary.api11=entry.api11;
    boundary.thunk.Init(&boundary,reinterpret_cast<void*>(&Convert),&boundary.original);
    checkpoint("hook_create");
    twmn_native_entry::Install(target,boundary.thunk.memory,&boundary.original,operation);
    checkpoint(twmn_native_entry::deferred?"hook_prepared":"hook_installed");
}
inline void PrepareCore(HMODULE module,bool normalize_objects,bool api11=false,bool observe_lifetimes=true) {
    const std::lock_guard lock(mutex);
    if(!normalize_objects && module==ngx_observation::ngx_module)return;
    for(const auto& entry:entries)if(entry->module==module && entry->api11==api11)return;
    const auto resolve=ngx_observation::resolve_export;
    const auto name=[&](const char* suffix){return std::string(api11?"NVSDK_NGX_D3D11_":"NVSDK_NGX_D3D12_")+suffix;};
    const auto init=resolve(module,name("Init_Ext").c_str());
    if(!init)return;
    // Feature/model DLLs share several names but do not own the core's
    // parameter factories. Their distinct initialization ABIs stay untouched.
    if(!resolve(module,name("GetCapabilityParameters").c_str()) || !resolve(module,name("AllocateParameters").c_str()) || !resolve(module,name("DestroyParameters").c_str()))return;
    const auto create=resolve(module,name("CreateFeature").c_str()),evaluate=resolve(module,name("EvaluateFeature").c_str());
    if(!create || !evaluate)throw std::runtime_error("NGX driver core lacks feature exports");
    Print(Select(module,mapping_path));
    twmn_gpu_shutdown::Emit("{\"event\":\"host_driver_boundary_step\",\"module\":"+std::to_string(reinterpret_cast<uintptr_t>(module))+",\"step\":\"retain_module\",\"tick_ms\":"+std::to_string(GetTickCount64())+"}");
    HMODULE retained=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,reinterpret_cast<LPCWSTR>(init),&retained))throw std::runtime_error("Driver object boundary module retention win32="+std::to_string(GetLastError()));
    entries.push_back(std::make_unique<Entry>());auto& entry=*entries.back();entry.module=module;entry.api11=api11;
    if(normalize_objects) {
        Install(entry,reinterpret_cast<void*>(init),2,true,"Init_Ext.device");
        if(const auto standard=resolve(module,name("Init").c_str()))Install(entry,reinterpret_cast<void*>(standard),2,true,"Init.device");
        if(const auto project=resolve(module,name("Init_ProjectID").c_str()))Install(entry,reinterpret_cast<void*>(project),4,true,"Init_ProjectID.device");
        Install(entry,reinterpret_cast<void*>(create),0,false,api11?"CreateFeature.context":"CreateFeature.list");
        Install(entry,reinterpret_cast<void*>(evaluate),0,false,api11?"EvaluateFeature.context":"EvaluateFeature.list");
    }
    if(const auto shutdown=resolve(module,name("Shutdown1").c_str())) {
        Install(entry,reinterpret_cast<void*>(shutdown),0,true,"Shutdown1.device",true,normalize_objects);
        twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_driver_shutdown_contract\",\"module\":"<<reinterpret_cast<uintptr_t>(module)<<",\"caller_abi\":\"public_device_only\",\"native_scoped_caller\":\"driver_device_and_result\",\"source\":\"observed_driver_core_contract\"}"<<std::endl;
    }
    // A source-caller route observes core-owned parameter/feature lifetimes.
    // A proxy route retains those hooks at its selected public API instead.
    if(normalize_objects && observe_lifetimes){if(api11)ngx_observation::Ngx11(module);else ngx_observation::Ngx(module,true);}
    twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\""<<(twmn_native_entry::deferred?"host_ngx_driver_boundary_prepared":"host_ngx_driver_boundary_installed")<<"\",\"module\":"<<reinterpret_cast<uintptr_t>(module)<<",\"preserves_caller\":true,\"normalize_objects\":"<<(normalize_objects?"true":"false")<<",\"host_sequence_at_call\":"<<ngx_observation::sequence.load()<<",\"host_phase_at_call\":"<<std::quoted(ngx_observation::phase.load())<<"}"<<std::endl;
}
inline void Prepare(HMODULE module) {twmn_native_entry::Batch("NGX driver objects",[&]{PrepareCore(module,true);PrepareCore(module,true,true);});}
inline void PrepareProxyShutdown(HMODULE module) {twmn_native_entry::Batch("NGX proxy shutdown",[&]{PrepareCore(module,false);PrepareCore(module,false,true);});}
inline void PrepareProxyObjects(HMODULE module) {
    // Keep the selected public proxy's objects public. Normalize only the
    // downstream driver core, using one device/list pair for its whole lifetime.
    if(module==ngx_observation::ngx_module || module==ngx_observation::ngx_module11)return;
    twmn_native_entry::Batch("NGX proxy objects",[&]{PrepareCore(module,true,false,false);PrepareCore(module,true,true,false);});
}
inline void PrepareLoadedProxyShutdown() {
    // Teardown also reaches exports cached before our lookup observer. Inspect
    // actual loaded modules once here; this is not a per-frame discovery loop.
    const auto snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,GetCurrentProcessId());
    if(snapshot==INVALID_HANDLE_VALUE)throw std::runtime_error("NGX shutdown module snapshot win32="+std::to_string(GetLastError()));
    const std::unique_ptr<void,decltype(&CloseHandle)> close(snapshot,&CloseHandle);
    MODULEENTRY32W module{};module.dwSize=sizeof(module);
    if(!Module32FirstW(snapshot,&module))throw std::runtime_error("NGX shutdown first module win32="+std::to_string(GetLastError()));
    unsigned inspected=0;
    do {PrepareProxyShutdown(module.hModule);++inspected;}while(Module32NextW(snapshot,&module));
    const auto error=GetLastError();
    if(error!=ERROR_NO_MORE_FILES)throw std::runtime_error("NGX shutdown module enumeration win32="+std::to_string(error));
    twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_driver_shutdown_inventory\",\"modules\":"<<inspected<<",\"boundary\":\"before_feature_release\",\"per_frame\":false,\"normalize_objects\":false}"<<std::endl;
}
inline void Configure(const std::filesystem::path& map) {mapping_path=map;ngx_observation::prepare_driver_boundary=&Prepare;}
inline void ConfigureProxyObjects(const std::filesystem::path& map) {mapping_path=map;ngx_observation::prepare_driver_boundary=&PrepareProxyObjects;}
}
