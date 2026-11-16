#define NOMINMAX
#include "host_fg_capabilities.hpp"
#include "host_native_identity.hpp"
#include "source_fg_observation.hpp"
#include "source_presentation_test.hpp"
#include "../../../src/core/lane_frame_availability.hpp"
#include <cassert>
#include <sstream>
#include <intrin.h>
using namespace ngx_host::fg_capabilities;
unsigned calls=0;
__declspec(noinline) unsigned Query(unsigned feature,uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d,uintptr_t e) {
    assert(feature==1 && a==2 && b==3 && c==4 && d==5 && e==6);
    MEMORY_BASIC_INFORMATION memory{};assert(VirtualQuery(_ReturnAddress(),&memory,sizeof(memory)));
    assert(memory.AllocationBase==GetModuleHandleW(nullptr)); // a tail call, not a wrapper-owned return address
    assert(GetLastError()==123);++calls;return 79;
}
unsigned Loaded(unsigned feature,bool& value){assert(feature==1);++calls;value=true;return 17;}
unsigned Load(unsigned feature,bool value){assert((feature==1000 && !value) || feature==1);++calls;return 18;}
unsigned Function(unsigned feature,const char*,void*& value){assert(feature==1);value=reinterpret_cast<void*>(0x5678);++calls;return 19;}
unsigned Requirements(void*,const unsigned* discovery,void*){assert(discovery[1]==1);++calls;return 20;}
unsigned Create(void*,unsigned feature,void*,void** value){assert(feature==1);*value=reinterpret_cast<void*>(0x1234);++calls;return 21;}
unsigned FfxCreate(void** context,FfxHeader* desc,void*){assert(desc->type==0x10001);*context=reinterpret_cast<void*>(0x1234);++calls;return 22;}
unsigned FfxQuery(void* context,FfxVersions* desc){assert(context || desc->create_type==0x10001);++calls;return 23;}
unsigned Init(const SlPreferences& preferences,std::uint64_t sdk) {
    assert(sdk==0x1234 && preferences.feature_count==2 && preferences.features[0]==3 && preferences.features[1]==4);
    assert(preferences.flags==0x5678 && preferences.project==reinterpret_cast<const char*>(0x2468));++calls;return 24;
}
FARPROC WINAPI Factories(HMODULE,LPCSTR name){return std::strstr(name,"Parameters")?reinterpret_cast<FARPROC>(&Ok):nullptr;}
FARPROC WINAPI NoFactories(HMODULE,LPCSTR){return nullptr;}
void* native_create=nullptr;
unsigned conversions=0;
void ConvertNativeList(void*,uintptr_t* arguments,uintptr_t*) {
    assert(arguments[0]==0x1000);arguments[0]=0x2000;++conversions;
}
struct Identity final:IUnknown {
    ULONG references=1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void** output) override {if(output)*output=nullptr;return E_NOINTERFACE;}
    ULONG STDMETHODCALLTYPE AddRef() override{return ++references;}
    ULONG STDMETHODCALLTYPE Release() override{return --references;}
};
__declspec(noinline) HRESULT QueryIdentity(IUnknown* object,REFIID iid,void** output){return object->QueryInterface(iid,output);}
template<class T> T Wrap(const char* name,T function){return reinterpret_cast<T>(Resolve(nullptr,name,reinterpret_cast<FARPROC>(function),&Factories));}
unsigned source_reports=0,source_present_calls=0;
std::uint64_t source_boundary=0;
void SourceBoundary(std::uint64_t epoch){source_boundary=epoch;}
void SourceReport(const char* event,const std::string&){assert(std::strcmp(event,"source_frame_generation")==0);++source_reports;}
__declspec(noinline) unsigned SourcePresent(const twmn_source_fg::Present* params,void* user) {
    assert(GetLastError()==123 && user==reinterpret_cast<void*>(0x5678));++source_present_calls;
    return params->generated?31u:32u;
}
__declspec(noinline) unsigned SourceConfigure(void* context,const twmn_source_fg::ConfigurePrefix* desc) {
    assert(GetLastError()==123 && context==reinterpret_cast<void*>(0x1234));
    assert(desc->present==reinterpret_cast<void*>(&SourcePresent) && desc->enabled);return 29;
}
__declspec(noinline) unsigned SourceGenerate(const twmn_source_fg::GeneratePrefix* frame,void* user) {
    assert(frame->header.type==0x20003 && user==reinterpret_cast<void*>(0x5678));return 33;
}
__declspec(noinline) unsigned SourceSwapPresent(void*,unsigned sync,unsigned flags) {
    assert(sync==3 && flags==4 && GetLastError()==123);return 37;
}
void TestSourceObservation() {
    auto& state=twmn_source_fg::Get();state.enabled=true;state.report=&SourceReport;state.frame_boundary=&SourceBoundary;
    void* methods[9]{};methods[8]=reinterpret_cast<void*>(&SourceSwapPresent);
    struct Chain {void** methods;};Chain chain{methods},other_chain{methods};
    const auto configure=reinterpret_cast<decltype(&SourceConfigure)>(twmn_source_fg::Resolve(nullptr,"ffxConfigure",reinterpret_cast<FARPROC>(&SourceConfigure)));
    twmn_source_fg::ConfigurePrefix config{{0x20002,nullptr},&chain,reinterpret_cast<void*>(&SourcePresent),nullptr,reinterpret_cast<void*>(&SourceGenerate),nullptr,true,false};
    SetLastError(123);assert(configure(reinterpret_cast<void*>(0x1234),&config)==29 && GetLastError()==123);
    twmn_source_fg::Present frame{};frame.header.type=0x20005;frame.generated=true;frame.frame=78;frame.output.object=reinterpret_cast<void*>(0x4567);
    volatile auto present=&SourcePresent;
    SetLastError(123);assert(present(&frame,reinterpret_cast<void*>(0x5678))==31 && GetLastError()==123);
    auto seen=twmn_source_fg::Read(0x4567);assert(seen.known && seen.generated && seen.frame==78);
    frame.generated=false;frame.frame=79;
    assert(present(&frame,reinterpret_cast<void*>(0x5678))==32);
    seen=twmn_source_fg::Read(0x4567);assert(seen.known && !seen.generated && seen.frame==79);
    assert(!twmn_source_fg::Read(0x9876).known && source_present_calls==2 && source_reports==3);
    twmn_source_fg::GeneratePrefix generation{};generation.header.type=0x20003;
    volatile auto generate=&SourceGenerate;
    assert(generate(&generation,reinterpret_cast<void*>(0x5678))==33 && state.requests==1 && source_reports==4);
    assert(source_boundary==0); // asynchronous interpolation is not the application's frame boundary
    volatile auto source_present=&SourceSwapPresent;
    SetLastError(123);assert(source_present(&chain,3,4)==37 && source_boundary==1);
    assert(source_present(&other_chain,3,4)==37 && source_boundary==1); // shared method, different owner
    state.enabled=false;assert(!twmn_source_fg::Read(0x4567).known);
}
void TestDisplayReceipts() {
    twinmeleon::lane_frame_availability frames;
    frames.received(2,true,true);frames.seal_display_frame(1);
    assert(frames.complete_display(frames.complete(),true)==2);
    assert(frames.complete_display(frames.complete(),true)==2); // second presentation of the same source frame
    frames.received(2,true,true);assert(frames.complete_display(frames.complete(),true)==2);
    frames.seal_display_frame(2); // an older physical Present did not take this receipt
    assert(frames.complete()==0 && frames.complete_display(0,true)==2);
    frames.seal_display_frame(3);assert(frames.complete_display(0,true)==0); // a genuinely missing real-frame output
    frames.received(1,true,false);assert(frames.complete_display(frames.complete(),true)==1);
    frames.received(2,true,true);assert(frames.complete_display(frames.complete(),false)==2);
    assert(frames.complete_display(frames.complete(),false)==0); // ordinary presentation remains destructive
}
int wmain(int argc,wchar_t** argv) {
    assert(argc==2);
    std::ostringstream log;const auto previous=std::cout.rdbuf(log.rdbuf());
    assert(Wrap("slIsFeatureSupported",&Query)==&Query && entries.empty()); // policy absent outside the private host
    Enable();
    std::uint32_t features[]={3,1000,4};SlPreferences preferences{};preferences.version=1;preferences.features=features;
    preferences.feature_count=3;preferences.flags=0x5678;preferences.project=reinterpret_cast<const char*>(0x2468);
    const auto before_init=calls;
    assert(Wrap("slInit",&Init)(preferences,0x1234)==sl_unsupported && calls==before_init);
    assert(preferences.feature_count==3 && preferences.features==features && features[1]==1000);
    preferences.version=2;assert(Wrap("slInit",&Init)(preferences,0x1234)==sl_unsupported);preferences.version=1;
    std::uint32_t supported_features[]={3,4};preferences.features=supported_features;preferences.feature_count=2;
    assert(Wrap("slInit",&Init)(preferences,0x1234)==24);
    const auto query=Wrap("slIsFeatureSupported",&Query);assert(query!=&Query);
    assert(Wrap("slIsFeatureSupported",&Query)==query); // cached lookup keeps one continuation
    SetLastError(123);assert(query(1,2,3,4,5,6)==79 && GetLastError()==123);
    const auto after_query=calls;assert(query(1000,2,3,4,5,6)==32 && calls==after_query);
    bool loaded=true;assert(Wrap("slIsFeatureLoaded",&Loaded)(1000,loaded)==0 && !loaded);
    assert(Wrap("slIsFeatureLoaded",&Loaded)(1,loaded)==17 && loaded);
    assert(Wrap("slSetFeatureLoaded",&Load)(1000,true)==32);
    assert(Wrap("slSetFeatureLoaded",&Load)(1000,false)==18); // cleanup remains callable
    void* function=reinterpret_cast<void*>(0x9999);
    assert(Wrap("slGetFeatureFunction",&Function)(1000,"slDLSSGSetOptions",function)==32 && !function);
    assert(Wrap("slGetFeatureFunction",&Function)(1,"other",function)==19 && function==reinterpret_cast<void*>(0x5678));
    unsigned discovery[]={0x15,11};const auto requirements=Wrap("NVSDK_NGX_D3D12_GetFeatureRequirements",&Requirements);
    assert(requirements(nullptr,discovery,nullptr)==ngx_unsupported);discovery[1]=1;
    assert(requirements(nullptr,discovery,nullptr)==20);
    const auto create=Wrap("NVSDK_NGX_D3D12_CreateFeature",&Create);
    void* handle=reinterpret_cast<void*>(0x9999);assert(create(nullptr,11,nullptr,&handle)==ngx_unsupported && !handle);
    assert(create(nullptr,1,nullptr,&handle)==21 && handle==reinterpret_cast<void*>(0x1234));
    assert(Resolve(nullptr,"NVSDK_NGX_D3D12_CreateFeature",reinterpret_cast<FARPROC>(&Create),&NoFactories)==reinterpret_cast<FARPROC>(&Create));
    assert(Wrap("NVSDK_NGX_D3D11_CreateFeature",&Create)(nullptr,11,nullptr,&handle)==ngx_unsupported && !handle);
    FfxHeader desc{0x20001,nullptr};void* context=reinterpret_cast<void*>(0x9999);
    assert(Wrap("ffxCreateContext",&FfxCreate)(&context,&desc,nullptr)==4 && !context);
    desc.type=0x30003;assert(Wrap("ffxCreateContext",&FfxCreate)(&context,&desc,nullptr)==4);
    desc.type=0x10001;assert(Wrap("ffxCreateContext",&FfxCreate)(&context,&desc,nullptr)==22 && context==reinterpret_cast<void*>(0x1234));
    std::uint64_t count=4;FfxVersions versions{{4,nullptr},0x20001,nullptr,&count};
    assert(Wrap("ffxQuery",&FfxQuery)(nullptr,&versions)==4 && count==0);
    versions.create_type=0x10001;assert(Wrap("ffxQuery",&FfxQuery)(nullptr,&versions)==23);
    versions.create_type=0x20001;assert(Wrap("ffxQuery",&FfxQuery)(context,&versions)==23);
    assert(!Resolve(nullptr,"slIsFeatureSupported",nullptr,&Factories));
    assert(Resolve(nullptr,MAKEINTRESOURCEA(12),reinterpret_cast<FARPROC>(&Query),&Factories)==reinterpret_cast<FARPROC>(&Query));
    assert(Wrap("OtherApi",&Query)==&Query);
    assert(MH_Initialize()==MH_OK);
    Identity facade,native,other;void* identity=nullptr;
    assert(QueryIdentity(&facade,ngx_host::native_identity::query,&identity)==E_NOINTERFACE);
    {
        ngx_host::native_identity::Binding disabled(&facade,&native,false);
        assert(QueryIdentity(&facade,ngx_host::native_identity::query,&identity)==E_NOINTERFACE && !identity);
        assert(native.references==1 && !ngx_host::native_identity::thunk);
    }
    {
        ngx_host::native_identity::Binding binding(&facade,&native);
        assert(QueryIdentity(&facade,ngx_host::native_identity::query,&identity)==S_OK && identity==&native && native.references==2);
        static_cast<IUnknown*>(identity)->Release();assert(native.references==1);
        assert(QueryIdentity(&facade,IID_IUnknown,&identity)==E_NOINTERFACE && !identity);
        assert(QueryIdentity(&other,ngx_host::native_identity::query,&identity)==E_NOINTERFACE && !identity);
        assert(QueryIdentity(&facade,ngx_host::native_identity::query,nullptr)==E_POINTER);
    }
    assert(QueryIdentity(&facade,ngx_host::native_identity::query,&identity)==E_NOINTERFACE && !identity);
    const auto fixture=LoadLibraryW(argv[1]);assert(fixture);
    using Cached=unsigned(*)(unsigned,const void*);
    const auto cached=reinterpret_cast<Cached>(GetProcAddress(fixture,"slIsFeatureSupported"));assert(cached && cached(1000,nullptr)==0);
    const auto native_export=GetProcAddress(fixture,"NVSDK_NGX_D3D12_CreateFeature");assert(native_export);
    twmn_native_call::Thunk conversion;conversion.Init(nullptr,reinterpret_cast<void*>(&ConvertNativeList),&native_create);
    twmn_native_entry::Install(reinterpret_cast<void*>(native_export),conversion.memory,&native_create,"fixture.CreateFeature");
    Observe(fixture,&GetProcAddress);assert(cached(1000,nullptr)==32 && cached(1,nullptr)==79);
    const auto published=Publish(fixture,"NVSDK_NGX_D3D12_CreateFeature",native_export,&GetProcAddress);
    assert(published==native_export); // public lookup retains the actual module-owned entry
    HMODULE pinned=nullptr;
    assert(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(published),&pinned) && pinned==fixture);
    using NativeCreate=unsigned(*)(void*,unsigned,void*,void**);
    const auto module_create=reinterpret_cast<NativeCreate>(published);
    handle=reinterpret_cast<void*>(0x9999);
    assert(module_create(reinterpret_cast<void*>(0x1000),11,nullptr,&handle)==ngx_unsupported && !handle && conversions==0);
    assert(module_create(reinterpret_cast<void*>(0x1000),1,nullptr,&handle)==21 && handle==reinterpret_cast<void*>(0x1234) && conversions==1);
    using ReadPointer=uintptr_t(*)();using ReadCount=unsigned(*)();
    assert(reinterpret_cast<ReadPointer>(GetProcAddress(fixture,"FixtureCreateCaller"))()==reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    assert(reinterpret_cast<ReadPointer>(GetProcAddress(fixture,"FixtureCreateList"))()==0x2000);
    assert(reinterpret_cast<ReadCount>(GetProcAddress(fixture,"FixtureCreateCalls"))()==1);
    const auto requirements_export=GetProcAddress(fixture,"NVSDK_NGX_D3D12_GetFeatureRequirements");
    assert(Publish(fixture,"NVSDK_NGX_D3D12_GetFeatureRequirements",requirements_export,&GetProcAddress)==requirements_export);
    discovery[1]=11;assert(reinterpret_cast<decltype(&Requirements)>(requirements_export)(nullptr,discovery,nullptr)==ngx_unsupported);
    discovery[1]=1;assert(reinterpret_cast<decltype(&Requirements)>(requirements_export)(nullptr,discovery,nullptr)==20);
    assert(Publish(fixture,"slIsFeatureSupported",reinterpret_cast<FARPROC>(cached),&GetProcAddress)==reinterpret_cast<FARPROC>(cached));
    const auto copy=std::wstring(argv[1])+L".dynamic";assert(CopyFileW(argv[1],copy.c_str(),FALSE));
    const auto later=LoadLibraryW(copy.c_str());assert(later);
    Publish(later,"slIsFeatureSupported",GetProcAddress(later,"slIsFeatureSupported"),&GetProcAddress);
    const auto dynamic=reinterpret_cast<Cached>(GetProcAddress(later,"slIsFeatureSupported"));
    assert(dynamic && dynamic(1000,nullptr)==32 && dynamic(1,nullptr)==79);
    enabled=false;SetLastError(123);assert(query(1,2,3,4,5,6)==79); // game-side mode remains unchanged
    assert(cached(1000,nullptr)==0 && dynamic(1000,nullptr)==0);
    TestSourceObservation();
    source_presentation_test::Run();
    TestDisplayReceipts();
    assert(MH_DisableHook(MH_ALL_HOOKS)==MH_OK && MH_Uninitialize()==MH_OK);
    std::cout.rdbuf(previous);
    const auto recorded=log.str();assert(recorded.find("host_feature_unavailable")!=std::string::npos);
    const auto first=recorded.find("\"api\":\"slIsFeatureSupported\",\"provider\":0");
    assert(first!=std::string::npos && recorded.find("\"api\":\"slIsFeatureSupported\",\"provider\":0",first+1)==std::string::npos);
    std::cout<<"{\"fgCapabilityTest\":true,\"nonFgForwarded\":true,\"callerPreserved\":true,\"cleanupAllowed\":true,\"outsideHostUnchanged\":true,\"cachedExports\":true,\"laterModules\":true,\"otherSlFeaturesPreserved\":true,\"moduleOwnedExports\":true,\"composedNativeEntry\":true}"<<std::endl;
}
