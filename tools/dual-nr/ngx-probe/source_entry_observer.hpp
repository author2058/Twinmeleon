#pragma once
#include "source_queue_facade.hpp"
// Included after the source handlers, inside their implementation namespace.
void ObserveSourceInit(ngx_source_entry::Entry* entry,uintptr_t* registers,uintptr_t* stack) {
    if(entry->api!=12)return;
    const unsigned argument=entry->operation>=ngx_source_entry::Operation::init_project?4u:2u;
    auto& value=argument<4?registers[argument]:stack[argument-4];
    auto* incoming=reinterpret_cast<ID3D12Device*>(value);auto* native=ngx_source_context::Native(incoming);
    ngx_source_context::RegisterFactory(incoming,native);
    if(incoming!=native)ObserveApplicationFactory(incoming);
    if(!entry->reported.exchange(true))Write("source_ngx_native_context",",\"operation\":"+JsonString(ngx_source_entry::Name(entry->operation))+",\"incoming\":"+Pointer(incoming)+",\"native\":"+Pointer(native)+",\"converted\":false,\"identity_source\":\"application facade preserved\"");
}
unsigned DispatchSourceEntry(uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d,ngx_source_entry::Entry* entry) {
    ngx_source_entry::Scope scope(entry);
    const bool observe=scope.outer;
    auto& reported=observe?entry->reported:entry->nested_reported;
    if(!reported.load(std::memory_order_relaxed) && !reported.exchange(true))Write(observe?"source_public_entry":"source_public_forward",
        ",\"source_api\":"+std::to_string(entry->api)+",\"operation\":"+JsonString(ngx_source_entry::Name(entry->operation))+
        ",\"module_path\":"+JsonString(ModulePath(entry->module))+",\"outermost\":"+(observe?"true":"false"));
    using namespace ngx_source_entry;
    switch(entry->operation) {
    case Operation::create:
        if(entry->api==11) {auto context=reinterpret_cast<ID3D11DeviceContext*>(a);auto params=reinterpret_cast<ngx_abi::Parameters*>(c);auto output=reinterpret_cast<ngx_abi::Handle**>(d);
            return observe?ObserveCreate11(context,static_cast<ngx_abi::Feature>(b),params,output):Original<ngx_abi::CreateFeature11>()(context,static_cast<ngx_abi::Feature>(b),params,output);}
        else {auto context=reinterpret_cast<ID3D12GraphicsCommandList*>(a);auto params=reinterpret_cast<ngx_abi::Parameters*>(c);auto output=reinterpret_cast<ngx_abi::Handle**>(d);
            return observe?ObserveCreate(context,static_cast<ngx_abi::Feature>(b),params,output):Original<Create>()(context,static_cast<ngx_abi::Feature>(b),params,output);}
    case Operation::evaluate:
        if(entry->api==11) {auto context=reinterpret_cast<ID3D11DeviceContext*>(a);auto handle=reinterpret_cast<const ngx_abi::Handle*>(b);auto params=reinterpret_cast<ngx_abi::Parameters*>(c);auto progress=reinterpret_cast<ngx_abi::Progress>(d);
            return observe?ObserveEvaluate11(context,handle,params,progress):Original<ngx_abi::EvaluateFeature11>()(context,handle,params,progress);}
        else {auto context=reinterpret_cast<ID3D12GraphicsCommandList*>(a);auto handle=reinterpret_cast<const ngx_abi::Handle*>(b);auto params=reinterpret_cast<ngx_abi::Parameters*>(c);auto progress=reinterpret_cast<ngx_abi::Progress>(d);
            return observe?ObserveEvaluate(context,handle,params,progress):Original<Evaluate>()(context,handle,params,progress);}
    case Operation::release: {auto handle=reinterpret_cast<ngx_abi::Handle*>(a);return observe?ObserveRelease(handle):Original<Release>()(handle);}
    case Operation::destroy: {auto params=reinterpret_cast<ngx_abi::Parameters*>(a);return observe || !ngx_pixels::Config().directory.empty()?ObserveDestroyParameters(params):Original<ParameterDestroy>()(params);}
    default: {
        auto output=reinterpret_cast<ngx_abi::Parameters**>(a);
        if(!observe && ngx_pixels::Config().directory.empty())return Original<ParameterFactory>()(output);
        return ObserveFactory(Original<ParameterFactory>(),output,entry->operation!=Operation::allocate,
            entry->operation==Operation::allocate?"allocate":entry->operation==Operation::capability?"capability":"legacy");
    }
    }
}
void DiscoverSourceInit(unsigned api) {
    std::scoped_lock lock(hook_mutex);
    if(!InitializeHooks("initialize source NGX device boundary"))return;
    ngx_source_entry::observe_init=&ObserveSourceInit;
    twmn_source_presentation::before_present=&LogicalPresent;
    twmn_source_fg::Begin([](const char* event,const std::string& fields){
        unsigned presents=0;{std::scoped_lock lock(swapchain_mutex);presents=present_frame;}
        Write(event,fields+",\"source_calls\":"+std::to_string(source_calls.load())+",\"presentation_callbacks\":"+std::to_string(presents));
    },[](std::uint64_t epoch){
        const auto source=evaluations.load();
        std::scoped_lock lock(ngx_source::lifecycle_mutex);
        if(ngx_source::session)ngx_source::session->frame_outputs.seal_display_frame(epoch,source);
    });
    ngx_source_entry::Begin(api,addon_module,&DispatchSourceEntry);
    twmn_audience_fg::report=&Write;
    // A proxy's init export can be imported/cached before its first feature.
    // Patch those real public exports once before the device reaches the game.
    const auto snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,GetCurrentProcessId());
    if(snapshot==INVALID_HANDLE_VALUE)throw std::runtime_error("Source NGX init inventory failed");
    MODULEENTRY32W module{};module.dwSize=sizeof(module);
    if(!Module32FirstW(snapshot,&module)){CloseHandle(snapshot);throw std::runtime_error("Source NGX init inventory is empty");}
    do {
        if(module.hModule==addon_module)continue;
        twmn_source_fg::ObserveModule(module.hModule,ngx_source_entry::original_resolve);
        twmn_audience_fg::ObserveConstantsModule(module.hModule,ngx_source_entry::original_resolve);
        twmn_source_presentation::ObserveModule(module.hModule,ngx_source_entry::original_resolve,&Write);
        for(const auto suffix:{"Init","Init_Ext","Init_ProjectID","Init_with_ProjectID"}) {
            const auto name=std::string(api==11?"NVSDK_NGX_D3D11_":"NVSDK_NGX_D3D12_")+suffix;
            const auto target=ngx_source_entry::original_resolve(module.hModule,name.c_str());if(!target)continue;
            ngx_source_entry::Operation operation{};ngx_source_entry::Parse(name.c_str(),api,operation);
            auto& entry=ngx_source_entry::State().Get(reinterpret_cast<void*>(target),module.hModule,api,operation);ngx_source_entry::State().Hook(entry);
        }
    }while(Module32NextW(snapshot,&module));
    CloseHandle(snapshot);
    if(!HookStatus(MH_ApplyQueued(),"source NGX init device entries"))throw std::runtime_error("Source NGX init entry activation failed");
}
void InitSourceQueue(reshade::api::command_queue* queue) {
    if(queue->get_device()->get_api()!=reshade::api::device_api::d3d12)return;
    twmn_gpu_shutdown::Observe(reinterpret_cast<ID3D12CommandQueue*>(queue->get_native()));
    if(!continuation::enabled)return;
    std::scoped_lock lock(hook_mutex);
    if(continuation::original_execute)return;
    if(!InitializeHooks("initialize source queue boundary"))return;
    auto native=reinterpret_cast<ID3D12CommandQueue*>(queue->get_native());
    auto table=*reinterpret_cast<void***>(native);void* trampoline=nullptr;
    if(!HookStatus(MH_CreateHook(table[10],reinterpret_cast<void*>(&continuation::ExecuteSplit),&trampoline),"queue ExecuteCommandLists hook"))return;
    continuation::original_execute=reinterpret_cast<continuation::Execute>(trampoline);
    if(HookStatus(MH_CreateHook(table[14],reinterpret_cast<void*>(&continuation::SignalPresentation),&trampoline),"queue Signal presentation hook")) {
        continuation::original_signal=reinterpret_cast<continuation::QueueSync>(trampoline);
        HookStatus(MH_QueueEnableHook(table[14]),"queue Signal presentation enable");
    }
    if(HookStatus(MH_CreateHook(table[15],reinterpret_cast<void*>(&continuation::WaitPresentation),&trampoline),"queue Wait presentation hook")) {
        continuation::original_wait=reinterpret_cast<continuation::QueueSync>(trampoline);
        HookStatus(MH_QueueEnableHook(table[15]),"queue Wait presentation enable");
    }
    if(!HookStatus(MH_QueueEnableHook(table[10]),"queue ExecuteCommandLists enable"))return;
    if(HookStatus(MH_ApplyQueued(),"enable source queue boundary"))Write("source_queue_hook_enabled",",\"boundary\":\"queue initialization\"");
}
void DestroySourceQueue(reshade::api::command_queue* queue) {
    if(queue->get_device()->get_api()==reshade::api::device_api::d3d12)twmn_gpu_shutdown::Forget(reinterpret_cast<ID3D12CommandQueue*>(queue->get_native()));
}
void HookLoadedNgx(reshade::api::command_queue* queue) {
    InitSourceQueue(queue);
    std::scoped_lock lock(hook_mutex);
    if(!InitializeHooks("initialize NGX source entries"))return;
    const auto api=queue->get_device()->get_api()==reshade::api::device_api::d3d11?11u:12u;
    ngx_source_entry::observe_init=&ObserveSourceInit;
    ngx_source_entry::Begin(api,addon_module,&DispatchSourceEntry);
    if(hook_attempted)return;
    const auto module=GetModuleHandleW(L"_nvngx.dll");
    if(!module)return;
    ngx_source::source_api_runtime=ModulePath(module);
    hook_attempted=true;
    const char* names[]={"CreateFeature","EvaluateFeature","ReleaseFeature","AllocateParameters","GetCapabilityParameters","DestroyParameters","GetParameters"};
    for(const auto suffix:names) {
        const auto name=std::string(api==11?"NVSDK_NGX_D3D11_":"NVSDK_NGX_D3D12_")+suffix;
        const auto target=ngx_source_entry::original_resolve(module,name.c_str());
        if(!target) {if(std::strcmp(suffix,"GetParameters")==0)continue;throw std::runtime_error("Missing NGX source export: "+name);}
        ngx_source_entry::Operation operation{};ngx_source_entry::Parse(name.c_str(),api,operation);
        auto& entry=ngx_source_entry::State().Get(reinterpret_cast<void*>(target),module,api,operation);ngx_source_entry::State().Hook(entry);
    }
    ngx_parameters::report=&ParameterEvent;
    if(HookStatus(MH_ApplyQueued(),"enable NGX source entries"))Write("hooks_enabled",",\"source_api\":"+JsonString(api==11?"D3D11":"D3D12"));
}
