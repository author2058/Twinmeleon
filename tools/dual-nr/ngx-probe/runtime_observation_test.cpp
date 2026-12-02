#define NOMINMAX
#include "environment.hpp"
#include "runtime_observation.hpp"
#include "runtime_observation_fixture.hpp"
#include "entry_loading.hpp"
#include <cassert>
#include <sstream>
#include "../../../tests/installation_fixture.hpp"
void Callback() {}
HANDLE WINAPI SnapshotFixture(DWORD flags,DWORD process) {
    assert(flags==0x18 && process==0x2468 && GetLastError()==123);
    SetLastError(456);return reinterpret_cast<HANDLE>(0x1357);
}
BOOL WINAPI ModuleWalkFixture(HANDLE snapshot,LPMODULEENTRY32W module) {
    assert(snapshot==reinterpret_cast<HANDLE>(0x1357) && GetLastError()==123);
    module->modBaseSize=789;SetLastError(456);return FALSE;
}
HMODULE WINAPI ModuleHandleWFixture(LPCWSTR name) {
    assert(std::wstring(name)==L"Fixture.custom" && GetLastError()==123);
    SetLastError(456);return reinterpret_cast<HMODULE>(0x1357);
}
HMODULE WINAPI ModuleHandleAFixture(LPCSTR name) {
    assert(std::string(name)=="Fixture.custom");return ngx_observation::ModuleHandleW(L"Fixture.custom");
}
// An output sink may itself call Windows APIs. Its diagnostic side effects
// must not change the error a plugin receives from a failed public lookup.
struct ErrorChangingBuffer : std::stringbuf {
    std::streamsize xsputn(const char* value,std::streamsize count) override {const auto result=std::stringbuf::xsputn(value,count);SetLastError(42);return result;}
};
ObservationFixtureState* public_fixture=nullptr;
unsigned public_gui_calls=0,public_effect_calls=0;
int wmain(int argc,wchar_t** argv) {
    try {
        if(argc!=2)throw std::runtime_error("Expected fixture workspace");
        const std::filesystem::path root=argv[1],package=root/L"package";
        twinmeleon::test::installation_fixture context(root/L"common",root,root);
        std::filesystem::create_directories(root/L"ngx-probe");
        std::filesystem::copy_file(argv[0],root/L"ngx-probe"/L"Twinmeleon.NgxHost.exe",std::filesystem::copy_options::overwrite_existing);
        const auto selected=ngx_entry::Device(root,package,"ngx-proxy",false);
        assert(selected.error.empty() && selected.path.filename()==L"自有入口.custom");
        const auto owned=ngx_entry::Device(root,package,"reshade-effects",false);
        assert(owned.error.empty() && owned.path.parent_path()==root/L"runtimes");
        {
            const auto source_api=root/L"startup-core.custom",early_consumer=root/L"startup-early-consumer.custom",ready_consumer=root/L"startup-ready-consumer.custom";
            for(const auto& path:{source_api,early_consumer,ready_consumer})std::filesystem::copy_file(selected.path,path,std::filesystem::copy_options::overwrite_existing);
            ngx_entry::Modules startup_modules;
            ngx_entry::PrepareObservedSourceApi(startup_modules,false,ngx_replay::Policy::always,"not-an-absolute-path");
            ngx_entry::PrepareObservedSourceApi(startup_modules,true,ngx_replay::Policy::never,"not-an-absolute-path");
            assert(startup_modules.loaded.empty() && !GetModuleHandleW(source_api.filename().c_str()));
            const auto early=startup_modules.Load(early_consumer,"consumer-before-api");
            const auto early_state=reinterpret_cast<ObservationFixtureState*(*)()>(GetProcAddress(early,"FixtureState"))();
            assert(!early_state->source_api_at_load);
            bool invalid=false;
            try{ngx_entry::PrepareObservedSourceApi(startup_modules,true,ngx_replay::Policy::automatic,"not-an-absolute-path");}catch(const std::runtime_error& error){invalid=std::string(error.what()).find("observed absolute API runtime")!=std::string::npos;}
            assert(invalid && startup_modules.loaded.size()==1);
            ngx_entry::PrepareObservedSourceApi(startup_modules,true,ngx_replay::Policy::automatic,input_probe::Utf8(source_api.native()));
            const auto count=startup_modules.loaded.size();
            ngx_entry::PrepareObservedSourceApi(startup_modules,true,ngx_replay::Policy::always,input_probe::Utf8(source_api.native()));
            assert(startup_modules.loaded.size()==count && GetModuleHandleW(source_api.filename().c_str()) && !early_state->source_api_at_load);
            const auto ready=startup_modules.Load(ready_consumer,"consumer-after-api");
            assert(reinterpret_cast<ObservationFixtureState*(*)()>(GetProcAddress(ready,"FixtureState"))()->source_api_at_load);
            std::cout<<"observed-source-api-before-consumer passed"<<std::endl;
        }
        auto modules=ngx_package::Inspect(package);
        const auto model=std::find_if(modules.begin(),modules.end(),[](const auto& m){return m.path.filename()==L"model-like.custom";});
        assert(model!=modules.end() && model->NgxCallerInterface() && !ngx_entry::ProxyApi(*model));
        {
            const auto seeded=root/L"environments"/L"prepared-sr";
            std::filesystem::create_directories(seeded);
            const auto dependency=seeded/ngx_environment::dependencies::library_name;
            std::filesystem::copy_file(model->path,dependency,std::filesystem::copy_options::overwrite_existing);
            std::filesystem::copy_file(argv[0],seeded/L"Twinmeleon.NgxHost.exe",std::filesystem::copy_options::overwrite_existing);
            ngx_environment::WriteEnvironmentFields(seeded/L"environment.ini",{
                {"format","2"},{"id","prepared-sr"},{"packageDirectory","environments/prepared-sr"},
                {"dlssSource",input_probe::Utf8(model->path.native())}});
            const auto empty=ngx_environment::Read(root,"prepared-sr");
            assert(empty.uninitialized && !empty.UnavailableReason().empty() && empty.startup_candidates.empty());
            const auto addon=seeded/L"installed.addon64";
            std::filesystem::copy_file(root/L"injection-only.custom",addon,std::filesystem::copy_options::overwrite_existing);
            const auto installed=ngx_environment::Read(root,"prepared-sr");
            assert(!installed.uninitialized && installed.UnavailableReason().empty() && installed.startup_candidates.size()==1 &&
                installed.startup_candidates.front()==addon.filename() && installed.bootstrap_entry.empty());
            std::filesystem::remove(addon);
            std::filesystem::copy_file(root/L"injection-only.custom",dependency,std::filesystem::copy_options::overwrite_existing);
            const auto replaced=ngx_environment::Read(root,"prepared-sr");
            assert(!replaced.uninitialized && replaced.UnavailableReason().empty() && replaced.bootstrap_entry==dependency);
            std::cout<<"prepared game dependency and same-name plugin replacement passed"<<std::endl;
        }
        assert(!ngx_entry::Unique(std::vector<ngx_package::Module>{*model},ngx_entry::ProxyApi,"proxy").error.empty());
        assert(!ngx_entry::Device(root,root/L"missing-package","ngx-proxy",false).error.empty());
        auto optional_factory=*std::find_if(modules.begin(),modules.end(),[](const auto& m){return m.GraphicsProvider();});
        std::erase(optional_factory.exports,std::string("NVSDK_NGX_D3D12_GetCapabilityParameters"));assert(ngx_entry::ProxyApi(optional_factory));
        const auto duplicate=package/L"duplicate.custom";
        std::filesystem::copy_file(selected.path,duplicate,std::filesystem::copy_options::overwrite_existing);
        const auto ambiguous=ngx_entry::Device(root,package,"ngx-proxy",false);
        assert(ambiguous.path.empty() && ambiguous.error.find("duplicate.custom")!=std::string::npos && ambiguous.error.find(input_probe::Utf8(selected.path.native()))!=std::string::npos);
        std::filesystem::remove(duplicate);
        const auto directory=root/L"environments"/L"discovered";std::filesystem::create_directories(directory);
        {std::ofstream out(directory/L"environment.ini",std::ios::binary);out<<"[Environment]\nformat=2\nid=discovered\ndisplayLabel=Unknown label\nplugin=Unrelated\nfork=Unrelated\nversion=unknown\nprovider=Metadata\npackageDirectory=package\nstateDirectory=package\n";}
        const auto entry=ngx_environment::Read(root,"discovered");
        assert(entry.device_proxy_discovered && entry.automatic_startup && entry.JointInput() && entry.EffectsApi() && entry.device_proxy==selected.path && entry.UnavailableReason().empty());
        if(MH_Initialize()!=MH_OK)throw std::runtime_error("Fixture MinHook initialization failed");
        ErrorChangingBuffer observations;auto previous=std::cout.rdbuf(&observations);
        ngx_observation::Begin();ngx_observation::Context("device_provider_load",0);
        Sleep(500);const auto runtime=LoadLibraryW(selected.path.c_str());assert(runtime);
        ngx_observation::ReShade(runtime);ngx_observation::Ngx(runtime);
        const auto get_state=reinterpret_cast<ObservationFixtureState*(*)()>(GetProcAddress(runtime,"FixtureState"));assert(get_state);
        const auto state=get_state();
        assert(reinterpret_cast<DWORD(*)()>(GetProcAddress(runtime,"FixtureMissingError"))()==ERROR_PROC_NOT_FOUND);
        const auto missing_native=reinterpret_cast<DWORD(*)()>(GetProcAddress(runtime,"FixtureMissingNativeError"));
        assert(missing_native()==ERROR_PROC_NOT_FOUND && missing_native()==ERROR_PROC_NOT_FOUND);
        const auto missing_base=reinterpret_cast<DWORD(*)()>(GetProcAddress(runtime,"FixtureKernelBaseMissingError"));
        assert(missing_base && missing_base()==ERROR_PROC_NOT_FOUND && missing_base()==ERROR_PROC_NOT_FOUND);
        SetLastError(0);assert(!ngx_observation::resolve_export(runtime,MAKEINTRESOURCEA(65000)));const auto ordinal_error=GetLastError();
        assert(reinterpret_cast<DWORD(*)()>(GetProcAddress(runtime,"FixtureMissingOrdinalError"))()==ordinal_error);
        auto addon=reinterpret_cast<ngx_observation::RegisterAddon>(GetProcAddress(runtime,"ReShadeRegisterAddon"));
        assert(addon(runtime,20) && !addon(runtime,999));
        auto subscribe=reinterpret_cast<ngx_observation::RegisterEvent>(GetProcAddress(runtime,"ReShadeRegisterEvent"));
        subscribe(reshade::addon_event::present,reinterpret_cast<void*>(&Callback));
        assert(state->subscriptions==1 && state->module==nullptr && state->callback==reinterpret_cast<void*>(&Callback));
        auto subscribe_addon=reinterpret_cast<ngx_observation::RegisterEventForAddon>(GetProcAddress(runtime,"ReShadeRegisterEventForAddon"));
        subscribe_addon(runtime,reshade::addon_event::reshade_begin_effects,reinterpret_cast<void*>(&Callback));
        assert(state->subscriptions==2 && state->module==runtime);
        reinterpret_cast<ngx_observation::RegisterEvent>(GetProcAddress(runtime,"ReShadeUnregisterEvent"))(reshade::addon_event::present,reinterpret_cast<void*>(&Callback));
        reinterpret_cast<ngx_observation::UnregisterAddon>(GetProcAddress(runtime,"ReShadeUnregisterAddon"))(runtime);
        auto init=reinterpret_cast<ngx_abi::InitProject>(GetProcAddress(runtime,"NVSDK_NGX_D3D12_Init_with_ProjectID"));
        assert(init("project",7,"engine",L".",nullptr,nullptr,ngx_abi::version)==ngx_abi::success);
        assert(init("project",8,"engine",L".",nullptr,nullptr,ngx_abi::version)==ngx_abi::invalid_parameter);
        ngx_abi::Parameters* parameters=nullptr;
        assert(reinterpret_cast<ngx_abi::ParameterFactory>(GetProcAddress(runtime,"NVSDK_NGX_D3D12_AllocateParameters"))(&parameters)==ngx_abi::success);
        assert(reinterpret_cast<uintptr_t>(parameters)==0x5678);
        assert(reinterpret_cast<ngx_abi::ParameterFactory>(GetProcAddress(runtime,"NVSDK_NGX_D3D12_GetCapabilityParameters"))(&parameters)==ngx_abi::success);
        auto list=reinterpret_cast<ID3D12GraphicsCommandList*>(0x9012);ngx_abi::Handle* handle=nullptr;
        assert(reinterpret_cast<ngx_abi::CreateFeature>(GetProcAddress(runtime,"NVSDK_NGX_D3D12_CreateFeature"))(list,42,parameters,&handle)==ngx_abi::success);
        assert(state->list==list && state->feature==42 && reinterpret_cast<uintptr_t>(handle)==0x1234);
        assert(reinterpret_cast<ngx_abi::EvaluateFeature>(GetProcAddress(runtime,"NVSDK_NGX_D3D12_EvaluateFeature"))(list,handle,parameters,nullptr)==ngx_abi::invalid_parameter);
        assert(reinterpret_cast<ngx_abi::ReleaseFeature>(GetProcAddress(runtime,"NVSDK_NGX_D3D12_ReleaseFeature"))(handle)==ngx_abi::success);
        assert(reinterpret_cast<ngx_abi::DestroyParameters>(GetProcAddress(runtime,"NVSDK_NGX_D3D12_DestroyParameters"))(parameters)==ngx_abi::success);
        assert(reinterpret_cast<ngx_abi::Shutdown>(GetProcAddress(runtime,"NVSDK_NGX_D3D12_Shutdown1"))(nullptr)==ngx_abi::success);
        ngx_observation::Context("later_module_load",1);
        Sleep(500);const auto later=LoadLibraryW(model->path.c_str());assert(later);
        assert(reinterpret_cast<ngx_abi::EvaluateFeature>(GetProcAddress(later,"NVSDK_NGX_D3D12_EvaluateFeature"))(list,handle,parameters,nullptr)==ngx_abi::invalid_parameter);
        const auto later_state=reinterpret_cast<ObservationFixtureState*(*)()>(GetProcAddress(later,"FixtureState"))();assert(later_state->evaluations==1);
        std::cout.rdbuf(previous);
        const auto log=observations.str();
        assert(log.find("device_provider_load")!=std::string::npos && log.find("later_module_load")!=std::string::npos && log.find("host_public_export_resolution")!=std::string::npos);
        const auto missing_position=log.find("\"export\":\"PluginOptionalUnimplementedApi\"");
        assert(missing_position!=std::string::npos && log.find("\"export\":\"PluginOptionalUnimplementedApi\"",missing_position+1)==std::string::npos);
        const auto base_position=log.find("\"export\":\"PluginKernelBaseOptionalApi\"");
        assert(base_position!=std::string::npos && log.find("\"export\":\"PluginKernelBaseOptionalApi\"",base_position+1)==std::string::npos);
        assert(log.find("\"export\":\"#65000\"")!=std::string::npos);
        size_t subscriptions=0,pos=0;while((pos=log.find("\"operation\":\"register\"",pos))!=std::string::npos){++subscriptions;++pos;}assert(subscriptions==2);
        assert(state->registrations==2 && state->unsubscriptions==1 && state->unregistrations==1 && state->initializations==2 && state->allocations==1 && state->capabilities==1 && state->creations==1 && state->evaluations==1 && state->releases==1 && state->destroys==1 && state->shutdowns==1);
        {
            const auto other_path=root/L"another-api.custom";
            std::filesystem::copy_file(selected.path,other_path,std::filesystem::copy_options::overwrite_existing);
            Sleep(500);const auto other=LoadLibraryW(other_path.c_str());assert(other);
            const auto other_state=reinterpret_cast<ObservationFixtureState*(*)()>(GetProcAddress(other,"FixtureState"))();
            ngx_observation::Ngx(other);
            auto first_capabilities=reinterpret_cast<ngx_abi::ParameterFactory>(GetProcAddress(runtime,"NVSDK_NGX_D3D12_GetCapabilityParameters"));
            assert(first_capabilities(&parameters)==ngx_abi::success);
            assert(state->capabilities==2 && other_state->capabilities==0);
            auto second_capabilities=reinterpret_cast<ngx_abi::ParameterFactory>(GetProcAddress(other,"NVSDK_NGX_D3D12_GetCapabilityParameters"));
            assert(second_capabilities(&parameters)==ngx_abi::success);
            assert(state->capabilities==2 && other_state->capabilities==1);
            reinterpret_cast<void(*)(HMODULE)>(GetProcAddress(other,"FixtureForwardParameters"))(runtime);
            assert(second_capabilities(&parameters)==ngx_abi::success);
            assert(state->capabilities==3 && other_state->capabilities==2);
            ngx_observation::Ngx(runtime);assert(first_capabilities(&parameters)==ngx_abi::success);
            assert(state->capabilities==4 && other_state->capabilities==2);
            std::cout<<"{\"ngxObserverOwnershipTest\":true,\"separateProviders\":true,\"nestedProxyForwarding\":true,\"repeatDiscovery\":true}"<<std::endl;
        }
        const auto present_callback=GetProcAddress(runtime,"FixturePresent");assert(present_callback);
        assert(ngx_callback_cost::JsonName("bad\n\t\"\\")=="\"bad\\u000a\\u0009\\\"\\\\\"");
        subscribe_addon(runtime,reshade::addon_event::present,reinterpret_cast<void*>(present_callback));
        const auto registered_callback=state->callback;
        assert((registered_callback!=reinterpret_cast<void*>(present_callback))==ngx_cost::Enabled());
        auto* present_queue=reinterpret_cast<reshade::api::command_queue*>(0x1357);
        auto* present_chain=reinterpret_cast<reshade::api::swapchain*>(0x2468);
        reinterpret_cast<ngx_callback_cost::Function>(registered_callback)(present_queue,present_chain,nullptr,nullptr,17,nullptr);
        assert(state->present_calls==1 && state->present_queue==present_queue && state->present_swapchain==present_chain && state->present_dirty==17);
        reinterpret_cast<ngx_observation::RegisterEventForAddon>(GetProcAddress(runtime,"ReShadeUnregisterEventForAddon"))(runtime,reshade::addon_event::present,reinterpret_cast<void*>(present_callback));
        assert(state->callback==registered_callback && state->module==runtime);
        reinterpret_cast<ngx_observation::RegisterEvent>(GetProcAddress(runtime,"ReShadeUnregisterEvent"))(reshade::addon_event::present,registered_callback);
        assert(state->callback==registered_callback && state->module==(ngx_cost::Enabled()?runtime:nullptr));
        if(ngx_cost::Enabled())assert(ngx_callback_cost::Summary().find("\"calls\":1")!=std::string::npos);
        subscribe(reshade::addon_event::present,reinterpret_cast<void*>(present_callback));
        const auto implicit_callback=state->callback;
        const auto implicit_owner=ngx_cost::Enabled()?runtime:nullptr;
        assert(state->module==implicit_owner);
        reinterpret_cast<ngx_observation::RegisterEvent>(GetProcAddress(runtime,"ReShadeUnregisterEvent"))(reshade::addon_event::present,reinterpret_cast<void*>(present_callback));
        assert(state->module==implicit_owner && state->callback==implicit_callback);
        subscribe_addon(nullptr,reshade::addon_event::present,reinterpret_cast<void*>(present_callback));
        assert(state->module==implicit_owner && state->callback==implicit_callback);
        reinterpret_cast<ngx_observation::RegisterEventForAddon>(GetProcAddress(runtime,"ReShadeUnregisterEventForAddon"))(nullptr,reshade::addon_event::present,reinterpret_cast<void*>(present_callback));
        assert(state->module==implicit_owner && state->callback==implicit_callback);
        if(ngx_cost::Enabled()) {
            const auto snapshot=ngx_observation::create_snapshot;ngx_observation::create_snapshot=&SnapshotFixture;
            ngx_callback_cost::Entry entry;ngx_callback_cost::executing=&entry;SetLastError(123);
            assert(ngx_observation::Snapshot(0x18,0x2468)==reinterpret_cast<HANDLE>(0x1357) && GetLastError()==456);
            assert(entry.snapshot.calls.load()==1);ngx_callback_cost::executing=nullptr;ngx_observation::create_snapshot=snapshot;
            MODULEENTRY32W module{};ngx_callback_cost::executing=&entry;SetLastError(123);
            assert(!ngx_observation::ModuleWalk(&ModuleWalkFixture,reinterpret_cast<HANDLE>(0x1357),&module));
            assert(GetLastError()==456 && module.modBaseSize==789 && entry.module_walk.calls.load()==1);ngx_callback_cost::executing=nullptr;
            const auto module_a=ngx_observation::module_handle_a;const auto module_w=ngx_observation::module_handle_w;
            ngx_observation::module_handle_a=&ModuleHandleAFixture;ngx_observation::module_handle_w=&ModuleHandleWFixture;ngx_callback_cost::executing=&entry;
            SetLastError(123);assert(ngx_observation::ModuleHandleA("Fixture.custom")==reinterpret_cast<HMODULE>(0x1357) && GetLastError()==456);
            SetLastError(123);assert(ngx_observation::ModuleHandleW(L"Fixture.custom")==reinterpret_cast<HMODULE>(0x1357) && GetLastError()==456);
            assert(entry.module_lookups.at("Fixture.custom")==std::make_pair(2ULL,2ULL));ngx_callback_cost::executing=nullptr;
            ngx_observation::module_handle_a=module_a;ngx_observation::module_handle_w=module_w;
        }
        {
            ngx_public_events::enabled=true;assert(addon(runtime,20));public_fixture=state;
            const auto callback=GetProcAddress(runtime,"FixtureRuntime");assert(callback);
            auto* object=reinterpret_cast<reshade::api::effect_runtime*>(0x5432);
            ngx_public_events::before_gui=[](auto* value){assert(public_fixture->runtime_calls==1 && public_fixture->runtime_object==value);++public_gui_calls;};
            subscribe_addon(runtime,reshade::addon_event::reshade_overlay,reinterpret_cast<void*>(callback));
            assert(state->module==runtime && state->callback!=reinterpret_cast<void*>(callback) && ngx_public_events::HasOverlay());
            reinterpret_cast<void(*)(reshade::api::effect_runtime*)>(state->callback)(object);
            assert(public_gui_calls==1);
            reinterpret_cast<ngx_observation::RegisterEvent>(GetProcAddress(runtime,"ReShadeUnregisterEvent"))(reshade::addon_event::reshade_overlay,state->callback);
            assert(state->module==runtime);
            assert(!ngx_public_events::HasOverlay());
            const auto effects=GetProcAddress(runtime,"FixtureEffects");assert(effects);
            ngx_public_events::effects_finished=[](auto* value,auto*,auto,auto){assert(public_fixture->effects_calls==1 && public_fixture->runtime_object==value);++public_effect_calls;};
            subscribe_addon(runtime,reshade::addon_event::reshade_finish_effects,reinterpret_cast<void*>(effects));
            using Effects=void(*)(reshade::api::effect_runtime*,reshade::api::command_list*,reshade::api::resource_view,reshade::api::resource_view);
            reinterpret_cast<Effects>(state->callback)(object,nullptr,{},{ });assert(public_effect_calls==1);
            const auto device_callback=GetProcAddress(runtime,"FixtureDeviceNotification");assert(device_callback);
            subscribe_addon(runtime,reshade::addon_event::init_device,reinterpret_cast<void*>(device_callback));
            auto* device=reinterpret_cast<reshade::api::device*>(0x7890);
            ngx_public_events::Dispatch<void(*)(reshade::api::device*)>(reshade::addon_event::init_device,device);
            assert(state->device_calls==1 && state->runtime_object==device && ngx_public_events::seen_device==device);
            reinterpret_cast<ngx_observation::UnregisterAddon>(GetProcAddress(runtime,"ReShadeUnregisterAddon"))(runtime);
            ngx_public_events::Dispatch<void(*)(reshade::api::device*)>(reshade::addon_event::init_device,device);
            assert(state->device_calls==1);
            ngx_public_events::enabled=false;ngx_public_events::before_gui=nullptr;ngx_public_events::effects_finished=nullptr;
            std::cout<<"{\"publicRuntimeEventsTest\":true,\"ownerPreserved\":true,\"afterOriginalCallbacks\":true,\"retiredCallbacksRemoved\":true}"<<std::endl;
        }
        {
            ngx_public_events::enabled=true;assert(addon(runtime,20));
            const auto callback=GetProcAddress(runtime,"FixtureRuntime");
            subscribe_addon(runtime,reshade::addon_event::reshade_overlay,reinterpret_cast<void*>(callback));
            const auto wrapped=state->callback;assert(wrapped!=reinterpret_cast<void*>(callback));
            ngx_public_events::RestoreOriginals(ngx_observation::register_event_for_addon,ngx_observation::unregister_event_for_addon);
            assert(!ngx_public_events::enabled && !ngx_public_events::HasOverlay());
            assert(state->callback==reinterpret_cast<void*>(callback) && state->module==runtime);
            assert(ngx_public_events::Original(reshade::addon_event::reshade_overlay,wrapped)==reinterpret_cast<void*>(callback));
            reinterpret_cast<ngx_observation::UnregisterAddon>(GetProcAddress(runtime,"ReShadeUnregisterAddon"))(runtime);
            std::cout<<"{\"normalRuntimeCallbacksTest\":true,\"originalCallbacksRestored\":true,\"ownerPreserved\":true,\"noRuntimeWrapper\":true}"<<std::endl;
        }
        std::cout<<"{\"presentCallbackTimingTest\":true,\"diagnosticEnabled\":"<<(ngx_cost::Enabled()?"true":"false")<<",\"argumentsPreserved\":true,\"unregisterIdentityPreserved\":true}"<<std::endl;
        {std::ofstream out(root/L"observations.jsonl",std::ios::binary);out<<log;}
        if(MH_DisableHook(MH_ALL_HOOKS)!=MH_OK || MH_Uninitialize()!=MH_OK)throw std::runtime_error("Fixture hook removal failed");
        Sleep(500);FreeLibrary(later);Sleep(500);FreeLibrary(runtime);
        for(const auto& name:{L"native-dxgi",L"native-winmm"}) {
            const auto native_package=root/name;
            const auto roles=ngx_entry::NativeProxy(root,native_package);
            assert(roles.error.empty() && roles.bootstrap.parent_path()==native_package && roles.api==roles.bootstrap);
            const bool graphics=name==std::wstring(L"native-dxgi");
            assert((roles.device==roles.bootstrap)==graphics);
            if(!graphics)assert(roles.device==owned.path);
            ngx_entry::Modules loaded;
            Sleep(500);const auto startup=loaded.Load(roles.bootstrap,"native-entry");
            Sleep(500);const auto device_module=loaded.Load(roles.device,"graphics-device");
            const auto api_module=loaded.Load(roles.api,"algorithm-api");
            assert(startup==api_module && (startup==device_module)==graphics);
            assert(loaded.loaded.size()==(graphics?size_t{1}:size_t{2}));
            const auto native_state=reinterpret_cast<ObservationFixtureState*(*)()>(GetProcAddress(startup,"FixtureState"))();
            assert(native_state->attaches==1 && native_state->entry_mode==(graphics?1u:2u));
            for(const auto& item:loaded.loaded){Sleep(500);assert(FreeLibrary(item.module));}
            const auto native_directory=root/L"environments"/name;std::filesystem::create_directories(native_directory);
            {std::ofstream out(native_directory/L"environment.ini",std::ios::binary);out<<"[Environment]\nformat=2\nid="<<input_probe::Utf8(name)<<"\ndisplayLabel=Unknown renamed payload\nplugin=Metadata\nfork=Unrelated\nversion=unknown\nprovider=Metadata\npackageDirectory="<<input_probe::Utf8(name)<<"\nstateDirectory="<<input_probe::Utf8(name)<<"\n";}
            const auto native=ngx_environment::Read(root,input_probe::Utf8(name));
            assert(native.device_proxy_discovered && native.bootstrap_entry==roles.bootstrap && native.device_proxy==owned.path && native.api_runtime==roles.api && native.UnavailableReason().empty());
        }
        const auto raw=root/L"payload-only";std::filesystem::create_directories(raw);
        const auto payload=raw/L"发行原件.custom",alias=raw/L"dxgi.dll";
        std::filesystem::copy_file(root/L"payload.custom",payload,std::filesystem::copy_options::overwrite_existing);
        assert(!ngx_entry::NativeProxy(root,raw).error.empty());
        std::filesystem::create_hard_link(payload,alias);
        assert(std::filesystem::equivalent(payload,alias));
        const auto alias_roles=ngx_entry::NativeProxy(root,raw);assert(alias_roles.error.empty() && alias_roles.bootstrap==alias);
        ngx_entry::Modules alias_modules;Sleep(500);const auto alias_module=alias_modules.Load(alias,"native-entry-alias-experiment");
        const auto alias_state=reinterpret_cast<ObservationFixtureState*(*)()>(GetProcAddress(alias_module,"FixtureState"))();
        assert(alias_state->attaches==1 && alias_state->entry_mode==1);
        Sleep(500);assert(FreeLibrary(alias_module));std::filesystem::remove(alias);
        // Route-free descriptions use native startup contracts, not plugin,
        // fork, version or provider labels. Listing is read-only; the isolated
        // host prepares an alias only when it actually starts.
        const auto automatic=ngx_entry::Automatic(root,raw);
        assert(automatic.error.empty() && automatic.entry.filename()==L"winmm.dll" && automatic.alias_source==payload && automatic.api==automatic.entry && automatic.device==owned.path);
        assert(!std::filesystem::exists(automatic.entry));
        ngx_entry::PrepareAlias(automatic.entry,automatic.alias_source);
        assert(std::filesystem::equivalent(automatic.entry,payload));
        ngx_entry::PrepareAlias(automatic.entry,automatic.alias_source);
        ngx_entry::Modules automatic_modules;
        Sleep(500);const auto automatic_module=automatic_modules.Load(automatic.entry,"native-entry");
        const auto automatic_state=reinterpret_cast<ObservationFixtureState*(*)()>(GetProcAddress(automatic_module,"FixtureState"))();
        assert(automatic_state->attaches==1 && automatic_state->entry_mode==2);
        assert(automatic_modules.Load(automatic.entry,"algorithm-api")==automatic_module && automatic_modules.loaded.size()==1);
        Sleep(500);assert(FreeLibrary(automatic_module));
        const auto replacement=raw/L"replacement.custom";
        std::filesystem::copy_file(payload,replacement,std::filesystem::copy_options::overwrite_existing);
        assert(MoveFileExW(replacement.c_str(),payload.c_str(),MOVEFILE_REPLACE_EXISTING));
        assert(!std::filesystem::equivalent(automatic.entry,payload));
        const auto updated_alias=ngx_entry::Automatic(root,raw);
        assert(updated_alias.error.empty() && updated_alias.alias_source==payload);
        ngx_entry::PrepareAlias(updated_alias.entry,updated_alias.alias_source);
        assert(std::filesystem::equivalent(updated_alias.entry,payload));
        const auto automatic_directory=root/L"environments"/L"automatic";std::filesystem::create_directories(automatic_directory);
        {std::ofstream out(automatic_directory/L"environment.ini",std::ios::binary);out<<"[Environment]\nformat=2\nid=automatic\npackageDirectory=payload-only\nstateDirectory=payload-only\n";}
        const auto automatic_entry=ngx_environment::Read(root,"automatic");
        assert(automatic_entry.automatic_startup && automatic_entry.JointInput() && automatic_entry.api_interface=="ngx-proxy" && automatic_entry.bootstrap_entry==automatic.entry && automatic_entry.device_proxy==owned.path && automatic_entry.UnavailableReason().empty());
        assert(!automatic_entry.reshade_ui);
        {std::ofstream file(raw/L"ReShade.ini",std::ios::binary);file<<"[GENERAL]\nEffectSearchPaths=Shaders\\**\n";}
        const auto with_effects=ngx_environment::Read(root,"automatic");
        assert(with_effects.reshade_ui && !automatic_entry.SameHost(with_effects));
        std::filesystem::remove(raw/L"ReShade.ini");
        const auto migration_path=root/L"legacy-replay-session.ini";
        {std::ofstream out(migration_path,std::ios::binary);out<<"[Session]\nformat=1\nlaneA=automatic\nlaneB=\nngxReplayA=never\nngxReplayB=auto\n";}
        const auto migrated=ngx_environment::ReadSession(migration_path);
        assert(migrated.replay[0]==ngx_replay::Policy::never && migrated.lanes[0].compatibility.replay==ngx_replay::Policy::never);
        assert(ngx_environment::Fields(automatic_directory/L"environment.ini","Environment").at("ngxReplay")=="never");
        ngx_environment::SaveCompatibility(automatic_directory/L"environment.ini",{ngx_replay::Policy::always,false});
        const auto configured=ngx_environment::ReadSession(migration_path);
        assert(configured.replay[0]==ngx_replay::Policy::always && !configured.lanes[0].compatibility.native_object_query);
        assert(migrated.Changes(configured)==1);
        ngx_environment::Save(migration_path,configured);
        const auto new_session_fields=ngx_environment::Fields(migration_path,"Session",true);
        assert(!new_session_fields.contains("ngxReplayA") && !new_session_fields.contains("ngxReplayB"));
        assert(ngx_environment::ReadSession(migration_path).SameConfiguration(configured));
        std::filesystem::remove(automatic.entry);
        const auto collision=raw/L"winmm.dll";
        std::filesystem::copy_file(model->path,collision,std::filesystem::copy_options::overwrite_existing);
        bool collision_rejected=false;
        try{ngx_entry::PrepareAlias(collision,payload);}catch(const std::runtime_error& error){collision_rejected=std::string(error.what()).find("conflicts")!=std::string::npos;}
        assert(collision_rejected && !std::filesystem::equivalent(collision,payload));std::filesystem::remove(collision);
        const auto additional=raw/L"second-payload.custom";
        std::filesystem::copy_file(payload,additional,std::filesystem::copy_options::overwrite_existing);
        const auto automatic_ambiguous=ngx_entry::Automatic(root,raw);
        assert(automatic_ambiguous.error.find("second-payload.custom")!=std::string::npos && automatic_ambiguous.error.find(input_probe::Utf8(payload.native()))!=std::string::npos);
        const auto pending=ngx_environment::Read(root,"automatic");assert(pending.needs_entry_selection && !pending.UnavailableReason().empty() && pending.UnavailableReason(true).empty());
        const auto choice=ngx_environment::Read(root,"automatic","second-payload.custom");assert(!choice.needs_entry_selection && choice.entry_alias_source==additional && choice.UnavailableReason().empty());
        const auto saved_choice=ngx_environment::Select(root,"automatic","",{"second-payload.custom",""});
        ngx_environment::Save(root/L"entry-session.ini",saved_choice);const auto loaded_choice=ngx_environment::ReadSession(root/L"entry-session.ini");
        assert(loaded_choice.startup_entry==saved_choice.startup_entry && loaded_choice.Changes(saved_choice)==0);
        std::filesystem::remove(additional);
        const auto addon_package=root/L"addon-package";std::filesystem::create_directories(addon_package);
        std::filesystem::copy_file(model->path,addon_package/L"arbitrary.addon64",std::filesystem::copy_options::overwrite_existing);
        const auto addon_startup=ngx_entry::Automatic(root,addon_package);
        assert(addon_startup.error.empty() && addon_startup.entry.empty() && addon_startup.api.empty() && addon_startup.device==owned.path && addon_startup.contract=="ReShade add-on chain");
        assert(addon_startup.reshade_ui);
        const auto effects_package=root/L"effects-package";std::filesystem::create_directories(effects_package);
        std::filesystem::copy_file(owned.path,effects_package/L"dxgi.dll",std::filesystem::copy_options::overwrite_existing);
        const auto effects_startup=ngx_entry::Automatic(root,effects_package);
        assert(effects_startup.error.empty() && effects_startup.entry.empty() && effects_startup.api.empty() && effects_startup.device==effects_package/L"dxgi.dll" && effects_startup.contract=="ReShade effects chain");
        assert(effects_startup.reshade_ui);
        const auto standalone_effects=ngx_entry::Automatic(root/L"no-owned-runtime",effects_package);
        assert(standalone_effects.error.empty() && standalone_effects.device==effects_startup.device);
        const auto nested_effects=root/L"nested-effects";std::filesystem::create_directories(nested_effects/L"dependencies");
        std::filesystem::copy_file(owned.path,nested_effects/L"dependencies"/L"dxgi.dll",std::filesystem::copy_options::overwrite_existing);
        assert(!ngx_entry::Automatic(root,nested_effects).error.empty());
        assert(ngx_entry::Automatic(root,nested_effects,nested_effects/L"dependencies"/L"dxgi.dll").error.empty());
        std::cout<<"{\"standaloneReShadeEffects\":true,\"noAddonRequired\":true,\"nestedDependencyIsNotStartup\":true}"<<std::endl;
        for(const auto* filename:{L"unlisted-plugin.dll",L"d3d11.dll",L"entry.asi"}) {
            const auto directory=root/filename;std::filesystem::create_directories(directory);
            const auto path=directory/filename;std::filesystem::copy_file(root/L"injection-only.custom",path,std::filesystem::copy_options::overwrite_existing);
            const auto startup=ngx_entry::Automatic(root,directory);
            assert(startup.error.empty() && startup.entry==path && startup.api.empty() && startup.alias_source.empty());
            ngx_entry::Modules loading;Sleep(500);const auto loaded=loading.Load(startup.entry,"generic-native-entry");
            assert(reinterpret_cast<ObservationFixtureState*(*)()>(GetProcAddress(loaded,"FixtureState"))()->attaches==1);
            Sleep(500);assert(FreeLibrary(loaded));
        }
        const auto generic=root/L"generic-nested";std::filesystem::create_directories(generic/L"plugins");
        const auto nested_dll=generic/L"plugins"/L"arbitrary.asi";
        std::filesystem::copy_file(root/L"injection-only.custom",nested_dll,std::filesystem::copy_options::overwrite_existing);
        const auto no_root=ngx_entry::Automatic(root,generic);assert(no_root.needs_selection && no_root.candidates.size()==1);
        const auto explicit_nested=ngx_entry::Automatic(root,generic,nested_dll);assert(explicit_nested.error.empty() && explicit_nested.entry==nested_dll && explicit_nested.api.empty());
        assert(!ngx_entry::Automatic(root,generic,root/L"injection-only.custom").error.empty());
        const auto non_ngx=root/L"non-ngx-proxy";std::filesystem::create_directories(non_ngx);
        const auto renamed=non_ngx/L"renamed.custom";std::filesystem::copy_file(root/L"non-ngx-proxy.custom",renamed,std::filesystem::copy_options::overwrite_existing);
        const auto renamed_plan=ngx_entry::Automatic(root,non_ngx);assert(renamed_plan.error.empty() && renamed_plan.api.empty() && renamed_plan.alias_source==renamed && renamed_plan.entry.filename()==L"winmm.dll");
        ngx_entry::Modules missing_module;bool load_error=false;
        try{missing_module.Load(root/L"missing-native.dll","missing-entry");}catch(const std::runtime_error& error){load_error=std::string(error.what()).find("win32=126")!=std::string::npos;}
        assert(load_error);
        std::cout<<"{\"genericNativeDll\":true,\"ngxNotRequired\":true,\"unlistedBasenameLoads\":true,\"asiLoads\":true,\"explicitNestedEntry\":true,\"outsidePackageRejected\":true,\"missingExportsLoggedOnce\":true,\"ordinalAndLastErrorPreserved\":true}"<<std::endl;
        const auto addon_directory=root/L"environments"/L"automatic-addon";std::filesystem::create_directories(addon_directory);
        {std::ofstream out(addon_directory/L"environment.ini",std::ios::binary);out<<"[Environment]\nformat=2\nid=automatic-addon\npackageDirectory=addon-package\nstateDirectory=addon-package\n";}
        const auto addon_entry=ngx_environment::Read(root,"automatic-addon");
        assert(addon_entry.automatic_startup && addon_entry.EffectsApi() && addon_entry.JointInput() && addon_entry.UnavailableReason().empty());
        const auto original_directory=std::filesystem::current_path(),config_directory=root/L"owned-config";
        std::filesystem::create_directories(config_directory);std::filesystem::current_path(config_directory);
        ngx_entry::PrepareOwnedRuntime(owned.path,addon_package);
        std::ifstream config(config_directory/L"ReShade.ini",std::ios::binary);
        const std::string config_text{std::istreambuf_iterator<char>(config),std::istreambuf_iterator<char>()};
        assert(config_text.find("AddonPath="+input_probe::Utf8(addon_package.native()))!=std::string::npos);
        std::filesystem::current_path(original_directory);
        const auto seed=root/L"config-seed",lane_one=root/L"config-one",lane_two=root/L"config-two";
        for(const auto& path:{seed,lane_one,lane_two})std::filesystem::create_directories(path);
        for(const auto& path:{lane_one,lane_two}) {
            std::filesystem::remove(path/L"ReShade.ini");std::filesystem::remove(path/L"ReShadePreset.ini");
        }
        {std::ofstream file(seed/L"ReShade.ini",std::ios::binary);file<<"[GENERAL]\nEffectSearchPaths=Shaders\\**\nTextureSearchPaths=Textures\nPresetPath=Original.ini\n[ADDON]\nAddonPath=.\n";}
        {std::ofstream file(seed/L"Original.ini",std::ios::binary);file<<"Techniques=InstalledTechnique\n";}
        assert(ngx_entry::PrepareConfiguration(lane_one,seed));assert(ngx_entry::PrepareConfiguration(lane_two,seed));
        std::string seeded;assert(twinmeleon::read_preset_text((lane_one/L"ReShade.ini").c_str(),seeded));
        assert(seeded.find("EffectSearchPaths="+input_probe::Utf8((seed/L"Shaders"/L"**").native()))!=std::string::npos);
        assert(seeded.find("PresetPath="+input_probe::Utf8((lane_one/L"ReShadePreset.ini").native()))!=std::string::npos);
        {std::ofstream file(lane_one/L"ReShadePreset.ini",std::ios::binary|std::ios::trunc);file<<"Techniques=LaneOnly\n";}
        assert(!ngx_entry::PrepareConfiguration(lane_one,seed));
        std::string other;assert(twinmeleon::read_preset_text((lane_two/L"ReShadePreset.ini").c_str(),other) && other=="Techniques=InstalledTechnique\n");
        const auto planned_entry=ngx_environment::Read(root,"automatic");
        assert(planned_entry.entry_alias_source==payload && !std::filesystem::exists(planned_entry.bootstrap_entry));
        ngx_environment::Validate(ngx_environment::Session{root,{{planned_entry,0},{addon_entry,1}}});
        std::cout<<"{\"automaticStartupTest\":true,\"routeFieldsOmitted\":true,\"listingReadOnly\":true,\"aliasPreparedByHost\":true,\"payloadRetained\":true,\"aliasIdempotent\":true,\"replacedPayloadRefreshesOwnedAlias\":true,\"collisionReported\":true,\"ambiguousPathsReported\":true,\"addonInternalNgxNotForced\":true,\"ownedRuntimeAddonPathPrepared\":true,\"mixedStartupContractsAccepted\":true}"<<std::endl;
        std::cout<<"{\"runtimeObservationTest\":true,\"renamedEntryLoaded\":true,\"modelExportsExcluded\":true,\"ambiguityPathsReported\":true,\"ownedRuntimeSelected\":true,\"dllmainAndLaterResolutionsObserved\":true,\"argsAndResultsPreserved\":true,\"subscriptionCount\":2}"<<std::endl;
        std::cout<<"{\"nativeBootstrapTest\":true,\"payloadCopyNotLoaded\":true,\"startupNamesPreserved\":true,\"roleModulesLoadedOnce\":true,\"nonGraphicsProxyUsesOwnedRuntime\":true}"<<std::endl;
        return 0;
    } catch(const std::exception& error){std::cerr<<error.what()<<std::endl;return 1;}
}
