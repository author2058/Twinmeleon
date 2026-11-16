#include "ngx_abi.hpp"
#include "runtime_observation_fixture.hpp"
#include <reshade_events.hpp>
#include <cwchar>
static ObservationFixtureState state;
static HMODULE own_module=nullptr;
#define EXPORT extern "C" __declspec(dllexport)
EXPORT ObservationFixtureState* FixtureState() {return &state;}
EXPORT void FixturePresent(reshade::api::command_queue* queue,reshade::api::swapchain* swapchain,const reshade::api::rect*,const reshade::api::rect*,uint32_t dirty,const reshade::api::rect*) {
    ++state.present_calls;state.present_queue=queue;state.present_swapchain=swapchain;state.present_dirty=dirty;
}
EXPORT void FixtureRuntime(reshade::api::effect_runtime* runtime){++state.runtime_calls;state.runtime_object=runtime;}
EXPORT void FixtureDeviceNotification(reshade::api::device* device){++state.device_calls;state.runtime_object=device;}
EXPORT void FixtureEffects(reshade::api::effect_runtime* runtime,reshade::api::command_list*,reshade::api::resource_view,reshade::api::resource_view){++state.effects_calls;state.runtime_object=runtime;}
EXPORT DWORD FixtureMissingError() {SetLastError(0);const auto address=GetProcAddress(own_module,"NVSDK_NGX_Missing");return address?0:GetLastError();}
EXPORT DWORD FixtureMissingNativeError() {SetLastError(0);const auto address=GetProcAddress(own_module,"PluginOptionalUnimplementedApi");return address?0:GetLastError();}
EXPORT DWORD FixtureKernelBaseMissingError() {
    const auto query=reinterpret_cast<decltype(&GetProcAddress)>(GetProcAddress(GetModuleHandleW(L"KernelBase.dll"),"GetProcAddress"));
    SetLastError(0);return query(own_module,"PluginKernelBaseOptionalApi")?0:GetLastError();
}
EXPORT DWORD FixtureMissingOrdinalError() {SetLastError(0);const auto address=GetProcAddress(own_module,MAKEINTRESOURCEA(65000));return address?0:GetLastError();}
#ifndef INJECT_ONLY
EXPORT ngx_abi::Result NVSDK_NGX_D3D12_CreateFeature(ID3D12GraphicsCommandList* list,ngx_abi::Feature feature,ngx_abi::Parameters*,ngx_abi::Handle** handle) {
    ++state.creations;state.list=list;state.feature=feature;*handle=reinterpret_cast<ngx_abi::Handle*>(0x1234);return ngx_abi::success;
}
EXPORT ngx_abi::Result NVSDK_NGX_D3D12_EvaluateFeature(ID3D12GraphicsCommandList* list,const ngx_abi::Handle*,ngx_abi::Parameters*,ngx_abi::Progress) {
    ++state.evaluations;state.list=list;return ngx_abi::invalid_parameter;
}
#endif
#ifndef MODEL_LIKE
EXPORT HRESULT WINAPI FixtureFactory(REFIID,void**) {return E_NOTIMPL;}
EXPORT HRESULT WINAPI FixtureDevice(IUnknown*,D3D_FEATURE_LEVEL,REFIID,void**) {return E_NOTIMPL;}
EXPORT BOOL WINAPI FixturePlaySound(LPCWSTR,HMODULE,DWORD) {return TRUE;}
#if !defined(NATIVE_BOOTSTRAP) && !defined(INJECT_ONLY)
EXPORT bool ReShadeRegisterAddon(void* module,unsigned api) {++state.registrations;state.module=module;return api==20;}
EXPORT void ReShadeUnregisterAddon(void* module) {++state.unregistrations;state.module=module;}
EXPORT __declspec(noinline) void ReShadeRegisterEventForAddon(void* module,reshade::addon_event event,void* callback) {++state.subscriptions;state.module=module;state.event=static_cast<unsigned>(event);state.callback=callback;}
EXPORT void ReShadeRegisterEvent(reshade::addon_event event,void* callback) {ReShadeRegisterEventForAddon(nullptr,event,callback);}
EXPORT __declspec(noinline) void ReShadeUnregisterEventForAddon(void* module,reshade::addon_event event,void* callback) {++state.unsubscriptions;state.module=module;state.event=static_cast<unsigned>(event);state.callback=callback;}
EXPORT void ReShadeUnregisterEvent(reshade::addon_event event,void* callback) {ReShadeUnregisterEventForAddon(nullptr,event,callback);}
#endif
#ifndef INJECT_ONLY
ngx_abi::ParameterFactory forwarded_capabilities=nullptr;
EXPORT void FixtureForwardParameters(HMODULE provider) {forwarded_capabilities=reinterpret_cast<ngx_abi::ParameterFactory>(GetProcAddress(provider,"NVSDK_NGX_D3D12_GetCapabilityParameters"));}
EXPORT ngx_abi::Result NVSDK_NGX_D3D12_Init_with_ProjectID(const char*,unsigned type,const char*,const wchar_t*,ID3D12Device*,const ngx_abi::Common*,ngx_abi::Version version) {++state.initializations;return type==7 && version==ngx_abi::version?ngx_abi::success:ngx_abi::invalid_parameter;}
EXPORT ngx_abi::Result NVSDK_NGX_D3D12_AllocateParameters(ngx_abi::Parameters** parameters) {++state.allocations;*parameters=reinterpret_cast<ngx_abi::Parameters*>(0x5678);return ngx_abi::success;}
EXPORT ngx_abi::Result NVSDK_NGX_D3D12_GetCapabilityParameters(ngx_abi::Parameters** parameters) {++state.capabilities;if(forwarded_capabilities)return forwarded_capabilities(parameters);*parameters=reinterpret_cast<ngx_abi::Parameters*>(0x5678);return ngx_abi::success;}
EXPORT ngx_abi::Result NVSDK_NGX_D3D12_ReleaseFeature(ngx_abi::Handle* handle) {++state.releases;return reinterpret_cast<uintptr_t>(handle)==0x1234?ngx_abi::success:ngx_abi::invalid_parameter;}
EXPORT ngx_abi::Result NVSDK_NGX_D3D12_DestroyParameters(ngx_abi::Parameters* parameters) {++state.destroys;return reinterpret_cast<uintptr_t>(parameters)==0x5678?ngx_abi::success:ngx_abi::invalid_parameter;}
EXPORT ngx_abi::Result NVSDK_NGX_D3D12_Shutdown1(ID3D12Device*) {++state.shutdowns;return ngx_abi::success;}
#endif
#endif
BOOL WINAPI DllMain(HMODULE module,DWORD reason,LPVOID) {
    if(reason==DLL_PROCESS_ATTACH) {
        ++state.attaches;
        state.source_api_at_load=GetModuleHandleW(L"startup-core.custom")!=nullptr;
        own_module=module;
#ifdef NATIVE_BOOTSTRAP
        // A name-sensitive native entry; its payload copy must never be loaded.
        wchar_t path[32768]{};GetModuleFileNameW(module,path,32768);
        const auto filename=std::wcsrchr(path,L'\\');
        state.entry_mode=filename && _wcsicmp(filename+1,L"dxgi.dll")==0?1:filename && _wcsicmp(filename+1,L"winmm.dll")==0?2:0;
        if(!state.entry_mode)return FALSE;
#endif
        // The observer must already see a plugin's lookup while DllMain runs.
        // This fixture exercises discovery only; it never performs GPU work.
        GetProcAddress(module,"NVSDK_NGX_D3D12_EvaluateFeature");
    }
    return TRUE;
}
