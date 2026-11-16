#include "host_contract.hpp"
#include "../input-probe/native_ui_host_input.hpp"
#include "driver_object_boundary.hpp"
#include "driver_shutdown_adapter.hpp"
#include "host_ngx_api.hpp"
#include "replay_failure.hpp"
#include <cassert>
#include <cstdlib>
#include <type_traits>
using namespace ngx_driver::objects;
namespace shutdown_result=ngx_driver::shutdown_result;
ID3D12Device* const proxy_device=reinterpret_cast<ID3D12Device*>(0x1000);
ID3D12Device* const native_device=reinterpret_cast<ID3D12Device*>(0x2000);
ID3D12GraphicsCommandList* const proxy_list=reinterpret_cast<ID3D12GraphicsCommandList*>(0x3000);
ID3D12GraphicsCommandList* const native_list=reinterpret_cast<ID3D12GraphicsCommandList*>(0x4000);
const wchar_t* const test_path=L"boundary-test";
ngx_abi::Common common;
ngx_abi::Parameters* const parameters=reinterpret_cast<ngx_abi::Parameters*>(0x5000);
ngx_abi::Handle* const handle=reinterpret_cast<ngx_abi::Handle*>(0x6000);
uintptr_t caller=0;
__declspec(noinline) ngx_abi::Result CreateOne(ID3D12GraphicsCommandList* list,ngx_abi::Feature feature,ngx_abi::Parameters* params,ngx_abi::Handle** output) {
    caller=reinterpret_cast<uintptr_t>(_ReturnAddress());assert(list==native_list && feature==7 && params==parameters);*output=handle;return 456;
}
__declspec(noinline) ngx_abi::Result CreateOther(ID3D12GraphicsCommandList*,ngx_abi::Feature,ngx_abi::Parameters*,ngx_abi::Handle**) {return 789;}
__declspec(noinline) ngx_abi::Result Call(ngx_abi::CreateFeature function,ID3D12GraphicsCommandList* list) {ngx_abi::Handle* output=nullptr;const auto result=function(list,7,parameters,&output);assert(output==handle);return result;}
ngx_abi::Result Initialize(unsigned long long id,const wchar_t* directory,ID3D12Device* device,ngx_abi::Version version,const ngx_abi::Common* info) {
    assert(id==0x123456789abcdef0 && directory==test_path && device==native_device && version==17 && info==&common);return 123;
}
ngx_abi::Result InitializeProject(const char* project,unsigned type,const char* engine,const wchar_t* directory,ID3D12Device* device,const ngx_abi::Common* info,ngx_abi::Version version) {
    assert(std::string(project)=="project" && type==3 && std::string(engine)=="engine" && directory==test_path && device==native_device && info==&common && version==17);return 321;
}
ngx_abi::Result ShutdownDriver(ID3D12Device* device,unsigned* output) {assert(device==native_device && output);*output=987;return 654;}
ngx_abi::Result ShutdownProxyDevice(ID3D12Device* device,unsigned* output) {assert(device==proxy_device && output);*output=765;return 432;}
void* shutdown_next=nullptr;
using EntryProbe=int(*)(int);
EntryProbe entry_one=nullptr,entry_two=nullptr,entry_raw=nullptr;
__declspec(noinline) int EntryOne(int value){return value+11;}
__declspec(noinline) int EntryTwo(int value){return value+22;}
__declspec(noinline) int EntryRejected(int value){return value+33;}
__declspec(noinline) int EntryRaw(int value){return value+44;}
__declspec(noinline) int WrapOne(int value){return entry_one(value)+100;}
__declspec(noinline) int WrapTwo(int value){return entry_two(value)+200;}
__declspec(noinline) int WrapRaw(int value){return entry_raw(value)+300;}
void CheckActivationBatch() {
    bool original_error=false;void* unused=nullptr;
    try {twmn_native_entry::Batch("fixture rejected",[&]{
        twmn_native_entry::Install(reinterpret_cast<void*>(&EntryRejected),reinterpret_cast<void*>(&WrapOne),&unused,"fixture rejected");
        throw std::logic_error("original-batch-error");
    });}catch(const std::logic_error& error){original_error=std::string(error.what())=="original-batch-error";}
    assert(original_error && !twmn_native_entry::deferred && EntryRejected(1)==34);
    twmn_native_entry::Batch("fixture outer",[&]{
        twmn_native_entry::Install(reinterpret_cast<void*>(&EntryOne),reinterpret_cast<void*>(&WrapOne),reinterpret_cast<void**>(&entry_one),"fixture one");
        twmn_native_entry::Batch("fixture nested",[&]{
            twmn_native_entry::Install(reinterpret_cast<void*>(&EntryTwo),reinterpret_cast<void*>(&WrapTwo),reinterpret_cast<void**>(&entry_two),"fixture two");
        });
        assert(MH_CreateHook(reinterpret_cast<void*>(&EntryRaw),reinterpret_cast<void*>(&WrapRaw),reinterpret_cast<void**>(&entry_raw))==MH_OK);
        twmn_native_entry::Activate(reinterpret_cast<void*>(&EntryRaw),"fixture externally owned");
        assert(EntryOne(1)==12 && EntryTwo(1)==23 && EntryRaw(1)==45);
    });
    assert(!twmn_native_entry::deferred && EntryOne(1)==112 && EntryTwo(1)==223 && EntryRaw(1)==345 && EntryRejected(1)==34);
    assert(entry_one(1)==12 && entry_two(1)==23);
}
__declspec(noinline) ngx_abi::Result PublicShutdownForward(ID3D12Device* device) {
    // A device-only public interceptor does not preserve the driver's result
    // argument. Model that loss deterministically instead of relying on RDX.
    return reinterpret_cast<ngx_abi::DriverShutdown>(shutdown_next)(device,nullptr);
}
// Own mock core exports. Discovery may inspect the metadata, but must never
// initialize a graphics device, algorithm or parameter factory in this test.
extern "C" {
__declspec(dllexport) ngx_abi::Result NVSDK_NGX_D3D12_Init_Ext(){std::abort();}
__declspec(dllexport) ngx_abi::Result NVSDK_NGX_D3D12_GetCapabilityParameters(){std::abort();}
__declspec(dllexport) ngx_abi::Result NVSDK_NGX_D3D12_AllocateParameters(){std::abort();}
__declspec(dllexport) ngx_abi::Result NVSDK_NGX_D3D12_DestroyParameters(){std::abort();}
__declspec(dllexport) ngx_abi::Result NVSDK_NGX_D3D12_CreateFeature(){std::abort();}
__declspec(dllexport) ngx_abi::Result NVSDK_NGX_D3D12_EvaluateFeature(){std::abort();}
__declspec(dllexport) ngx_abi::Result NVSDK_NGX_D3D12_Shutdown1(ID3D12Device* device,unsigned* output){return ShutdownProxyDevice(device,output);}
}
void ThrowBefore(Boundary*,uintptr_t*,uintptr_t*) {throw std::logic_error("original-boundary-error");}
class RequestParameters final : public ngx_abi::Parameters {
    template<class T> static ngx_abi::Result Read(const char* name,T* value) {
        if constexpr(std::is_same_v<T,ID3D12Resource*>) {
            if(std::strcmp(name,"Color")==0){*value=reinterpret_cast<ID3D12Resource*>(0x7000);return 1;}
            if(std::strcmp(name,"Output")==0){*value=reinterpret_cast<ID3D12Resource*>(0x8000);return 1;}
        }
        return ngx_abi::invalid_parameter;
    }
public:
#define REQUEST_VALUE(T) void Set(const char*,T) override{} ngx_abi::Result Get(const char* name,T* value) const override{return Read(name,value);}
    REQUEST_VALUE(unsigned long long) REQUEST_VALUE(float) REQUEST_VALUE(double) REQUEST_VALUE(unsigned int)
    REQUEST_VALUE(int) REQUEST_VALUE(ID3D11Resource*) REQUEST_VALUE(ID3D12Resource*) REQUEST_VALUE(void*)
#undef REQUEST_VALUE
    void Reset() override{}
};
unsigned request_evaluations=0;
ngx_abi::Result RequestCreate(ID3D12GraphicsCommandList* list,ngx_abi::Feature,ngx_abi::Parameters*,ngx_abi::Handle** output) {assert(list==native_list);*output=handle;return 1;}
ngx_abi::Result RequestEvaluate(ID3D12GraphicsCommandList* list,const ngx_abi::Handle* input,ngx_abi::Parameters*,ngx_abi::Progress) {assert(list==native_list && input==handle);++request_evaluations;return 1;}
void CheckRequestOrigins() {
    RequestParameters request;
    Boundary create;create.module=reinterpret_cast<HMODULE>(0x9000);create.operation="CreateFeature.list";create.original=reinterpret_cast<void*>(&RequestCreate);
    create.thunk.Init(&create,reinterpret_cast<void*>(&Convert),&create.original);
    Boundary evaluate;evaluate.module=create.module;evaluate.operation="EvaluateFeature.list";evaluate.original=reinterpret_cast<void*>(&RequestEvaluate);
    evaluate.thunk.Init(&evaluate,reinterpret_cast<void*>(&Convert),&evaluate.original);
    const auto make=reinterpret_cast<ngx_abi::CreateFeature>(create.thunk.memory);
    const auto run=reinterpret_cast<ngx_abi::EvaluateFeature>(evaluate.thunk.memory);
    ngx_observation::observe_driver_call=&ngx_observation::DriverRequest;
    ngx_abi::Handle* output=nullptr;
    ngx_observation::Context("ngx_evaluate",1);
    {
        ngx_observation::SourceRequestScope source;
        {ngx_observation::SourceRequestScope nested;assert(ngx_observation::source_request_depth==2);}
        assert(make(proxy_list,1,&request,&output)==1 && make(proxy_list,18,&request,&output)==1);
        assert(run(proxy_list,output,&request,nullptr)==1 && run(proxy_list,output,&request,nullptr)==1);
    }
    assert(request_evaluations==2 && !ngx_observation::independent_input && ngx_observation::independent_requests.empty());
    ngx_observation::Context("scene_fx",2);
    assert(make(proxy_list,1,&request,&output)==1);
    assert(run(proxy_list,output,&request,nullptr)==1 && run(proxy_list,output,&request,nullptr)==1);
    ngx_observation::ConfirmSceneRequest(2,0);ngx_observation::ConfirmSceneRequest(3,1);
    assert(!ngx_observation::independent_input && request_evaluations==4);
    ngx_observation::ConfirmSceneRequest(2,1);assert(ngx_observation::independent_input);
    ngx_observation::RetireRequest(output,false);assert(!ngx_observation::independent_input);
    assert(make(proxy_list,1,&request,&output)==1 && make(proxy_list,18,&request,&output)==1);
    assert(run(proxy_list,output,&request,nullptr)==1);ngx_observation::ConfirmSceneRequest(2,1);
    assert(!ngx_observation::independent_input);ngx_observation::RetireRequest(&request,true);
    ngx_observation::observe_driver_call=nullptr;
}
int wmain(int argc,wchar_t** argv) {
    {
        constexpr ngx_abi::Result rejected=0xbad0000b;
        ngx_replay::RejectedCreation replay;
        assert(!replay.Decline(ngx_replay::Policy::always,true,41,rejected,S_OK,nullptr));
        assert(!replay.Decline(ngx_replay::Policy::never,true,41,rejected,S_OK,nullptr));
        assert(!replay.Decline(ngx_replay::Policy::automatic,false,41,rejected,S_OK,nullptr));
        assert(!replay.Decline(ngx_replay::Policy::automatic,true,41,ngx_abi::success,S_OK,nullptr));
        assert(!replay.Decline(ngx_replay::Policy::automatic,true,41,rejected,DXGI_ERROR_DEVICE_REMOVED,nullptr));
        assert(!replay.Decline(ngx_replay::Policy::automatic,true,41,rejected,S_OK,handle));
        assert(replay.Decline(ngx_replay::Policy::automatic,true,41,rejected,S_OK,nullptr));
        assert(replay.Suppresses(41) && !replay.Suppresses(42));
        std::cout<<"{\"optionalNgxCreationFailure\":true,\"autoOnly\":true,\"sceneRequired\":true,\"deviceFailureAndPartialHandleRemainFatal\":true,\"sameFeatureSuppressed\":true,\"newFeatureNotSuppressed\":true}"<<std::endl;
    }
    assert(argc==2);
    ngx_observation::BindObjects(proxy_device,native_device,proxy_list,native_list);
    Boundary create;create.argument=0;create.operation="CreateFeature.list";create.original=reinterpret_cast<void*>(&CreateOne);
    create.thunk.Init(&create,reinterpret_cast<void*>(&Convert),&create.original);
    assert(Call(&CreateOne,native_list)==456);const auto direct_caller=caller;
    assert(Call(reinterpret_cast<ngx_abi::CreateFeature>(create.thunk.memory),proxy_list)==456 && caller==direct_caller);
    assert(Call(reinterpret_cast<ngx_abi::CreateFeature>(create.thunk.memory),native_list)==456);
    Boundary other;other.argument=0;other.operation="CreateFeature.list";other.original=reinterpret_cast<void*>(&CreateOther);
    other.thunk.Init(&other,reinterpret_cast<void*>(&Convert),&other.original);ngx_abi::Handle* output=nullptr;
    assert(reinterpret_cast<ngx_abi::CreateFeature>(other.thunk.memory)(proxy_list,7,parameters,&output)==789);
    Boundary init;init.argument=2;init.device=true;init.operation="Init_Ext.device";init.original=reinterpret_cast<void*>(&Initialize);
    init.thunk.Init(&init,reinterpret_cast<void*>(&Convert),&init.original);
    assert(reinterpret_cast<ngx_abi::DriverInit>(init.thunk.memory)(0x123456789abcdef0,test_path,proxy_device,17,&common)==123);
    Boundary project;project.argument=4;project.device=true;project.operation="Init_ProjectID.device";project.original=reinterpret_cast<void*>(&InitializeProject);
    project.thunk.Init(&project,reinterpret_cast<void*>(&Convert),&project.original);
    assert(reinterpret_cast<ngx_abi::InitProject>(project.thunk.memory)("project",3,"engine",test_path,proxy_device,&common,17)==321);
    Thunk failed;failed.Init(&create,reinterpret_cast<void*>(&ThrowBefore),&create.original);
    bool original_error=false;try{reinterpret_cast<ngx_abi::CreateFeature>(failed.memory)(proxy_list,7,parameters,&output);}catch(const std::logic_error& error){original_error=std::string(error.what())=="original-boundary-error";}
    assert(original_error);
    // D3D11 uses the same caller-preserving thunk and its own object mapping.
    ngx_observation::proxy_device11=reinterpret_cast<ID3D11Device*>(proxy_device);
    ngx_observation::native_device11=reinterpret_cast<ID3D11Device*>(native_device);
    ngx_observation::proxy_context11=reinterpret_cast<ID3D11DeviceContext*>(proxy_list);
    ngx_observation::native_context11=reinterpret_cast<ID3D11DeviceContext*>(native_list);
    create.api11=true;init.api11=true;project.api11=true;
    assert(Call(reinterpret_cast<ngx_abi::CreateFeature>(create.thunk.memory),proxy_list)==456 && caller==direct_caller);
    assert(Call(reinterpret_cast<ngx_abi::CreateFeature>(create.thunk.memory),native_list)==456);
    assert(reinterpret_cast<ngx_abi::DriverInit>(init.thunk.memory)(0x123456789abcdef0,test_path,proxy_device,17,&common)==123);
    assert(reinterpret_cast<ngx_abi::InitProject>(project.thunk.memory)("project",3,"engine",test_path,proxy_device,&common,17)==321);
    CheckRequestOrigins();
    Boundary shutdown;shutdown.device=true;shutdown.shutdown=true;shutdown.argument=0;shutdown.operation="Shutdown1.device";shutdown.original=reinterpret_cast<void*>(&ShutdownDriver);
    shutdown.thunk.Init(&shutdown,reinterpret_cast<void*>(&Convert),&shutdown.original);
    assert(reinterpret_cast<ngx_abi::Shutdown>(shutdown.thunk.memory)(proxy_device)==654 && shutdown_result::ignored==987);
    // A source replay is still a public device-only call, not a driver ABI call.
    {ngx_observation::SourceRequestScope source;shutdown_result::ignored=0;assert(reinterpret_cast<ngx_abi::Shutdown>(shutdown.thunk.memory)(proxy_device)==654 && shutdown_result::ignored==987);}
    unsigned driver_output=0;{shutdown_result::Scope driver(&driver_output);assert(reinterpret_cast<ngx_abi::DriverShutdown>(shutdown.thunk.memory)(proxy_device,&driver_output)==654);}
    assert(driver_output==987);
    shutdown_next=shutdown.thunk.memory;driver_output=0;
    {shutdown_result::Scope driver(&driver_output);assert(PublicShutdownForward(proxy_device)==654 && driver_output==987);}
    shutdown.api11=true;driver_output=0;
    {shutdown_result::Scope driver(&driver_output);assert(PublicShutdownForward(proxy_device)==654 && driver_output==987);}
    shutdown.api11=false;
    assert(!shutdown_result::requested);
    unsigned nested_output=0;
    {shutdown_result::Scope outer(&driver_output);{shutdown_result::Scope inner(&nested_output);assert(shutdown_result::Destination()==&nested_output);}assert(shutdown_result::Destination()==&driver_output);}
    assert(!shutdown_result::requested);
    Boundary proxy_shutdown;proxy_shutdown.shutdown=true;proxy_shutdown.normalize_objects=false;proxy_shutdown.operation="Shutdown1.device";proxy_shutdown.original=reinterpret_cast<void*>(&ShutdownProxyDevice);
    proxy_shutdown.thunk.Init(&proxy_shutdown,reinterpret_cast<void*>(&Convert),&proxy_shutdown.original);
    {ngx_observation::SourceRequestScope source;assert(reinterpret_cast<ngx_abi::Shutdown>(proxy_shutdown.thunk.memory)(proxy_device)==432 && shutdown_result::ignored==765);}
    ngx_driver::shutdown_adapter::original=reinterpret_cast<ngx_abi::DriverShutdown>(proxy_shutdown.thunk.memory);
    assert(ngx_driver::shutdown_adapter::Shutdown(proxy_device)==432);
    driver_output=0;{shutdown_result::Scope outer(&driver_output);assert(ngx_driver::shutdown_adapter::Shutdown(proxy_device)==432 && driver_output==765);}
    // Cache an export without our lookup observer, as an earlier loader can do.
    const auto fixture=GetModuleHandleW(nullptr);
    const auto cached=GetProcAddress(fixture,"NVSDK_NGX_D3D12_Shutdown1");assert(cached);
    assert(MH_Initialize()==MH_OK);
    CheckActivationBatch();
    ngx_observation::resolve_export=&GetProcAddress;
    ConfigureProxyObjects(argv[1]);
    ngx_observation::ngx_module=fixture;
    PrepareProxyObjects(fixture);
    assert(entries.empty() && ngx_observation::ngx_module==fixture);
    ngx_observation::ngx_module=fixture;
    PrepareLoadedProxyShutdown();assert(entries.empty()); // selected public proxy stays public
    unsigned cached_output=0;assert(reinterpret_cast<ngx_abi::DriverShutdown>(cached)(proxy_device,&cached_output)==432 && cached_output==765);
    ngx_observation::ngx_module=nullptr;
    PrepareLoadedProxyShutdown();assert(entries.size()==1);
    {ngx_observation::SourceRequestScope source;assert(reinterpret_cast<ngx_abi::Shutdown>(cached)(proxy_device)==432 && shutdown_result::ignored==765);}
    cached_output=0;{shutdown_result::Scope driver(&cached_output);assert(reinterpret_cast<ngx_abi::DriverShutdown>(cached)(proxy_device,&cached_output)==432 && cached_output==765);}
    PrepareLoadedProxyShutdown();assert(entries.size()==1); // no duplicate hook
    twmn_native_entry::Install(reinterpret_cast<void*>(cached),reinterpret_cast<void*>(&PublicShutdownForward),&shutdown_next,"test device-only shutdown forwarder");
    ngx_host::HostNgxApi api;api.module=fixture;api.device=proxy_device;cached_output=0;
    assert(api.Shutdown(true,&cached_output)==432 && cached_output==765);
    assert(!shutdown_result::requested); // the common API owns the scope
    std::cout<<"{\"passed\":true,\"preserves_caller\":true,\"multiple_providers\":true,\"stack_arguments\":true,\"exception_unwind\":true,\"nested_requests_preserved\":true,\"scene_request_evidence\":true,\"ambiguous_parameters_not_classified\":true,\"cached_shutdown_export\":true,\"proxy_objects_unchanged\":true,\"public_shutdown_forwarding\":true,\"shutdown_api_owns_result\":true,\"gpu_used\":false}"<<std::endl;
}
