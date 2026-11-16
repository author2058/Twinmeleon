#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "parameter_observer.hpp"
#include "creation_parameters.hpp"
#include "host_feature_dimensions.hpp"
#include "host_contract.hpp"
#include "diagnostic_menu.hpp"
#include <iostream>
#include <cassert>
struct Parameter : ngx_abi::Parameters {
    std::map<std::string,ngx_parameters::Value> values;
    // Templates make the pointer/non-pointer conversion branch dependent.
    template<class T> ngx_abi::Result Read(const char* name,T* value) const {
        const auto found=values.find(name); if(found==values.end() || found->second.kind!=ngx_parameters::Type<T>::value) return ngx_abi::invalid_parameter;
        const auto bits=found->second.bits;
        if constexpr(std::is_pointer_v<T>) *value=reinterpret_cast<T>(bits); else memcpy(value,&bits,sizeof(T));
        return ngx_abi::success;
    }
#define METHOD(type) void Set(const char* name,type value) override { values[name]={name,ngx_parameters::Type<type>::value,ngx_parameters::Bits(value),0}; } ngx_abi::Result Get(const char* name,type* value) const override { return Read(name,value); }
    METHOD(unsigned long long) METHOD(float) METHOD(double) METHOD(unsigned) METHOD(int)
    METHOD(ID3D11Resource*) METHOD(ID3D12Resource*) METHOD(void*)
#undef METHOD
    void Reset() override { values.clear(); }
};
template<class T> void Test(ngx_abi::Parameters* object,const char* name,T value) {
    ngx_parameters::DispatchSet(object,name,value); T read{};
    assert(object->Get(name,&read)==ngx_abi::success && read==value);
    const auto snapshot=ngx_parameters::Capture(object);
    assert(snapshot.values.back().kind==ngx_parameters::Type<T>::value && snapshot.values.back().bits==ngx_parameters::Bits(value));
}
__declspec(noinline) void Reset(ngx_abi::Parameters* object) { object->Reset(); }
template<class F> void Reject(F action) { bool failed=false; try { action(); } catch(const std::runtime_error&) { failed=true; } assert(failed); }
#include "parameter_phase_test.inl"
void TransportTest() {
    using namespace ngx_parameters;
    const std::array<ID3D12Resource*,5> source={reinterpret_cast<ID3D12Resource*>(0x1200),reinterpret_cast<ID3D12Resource*>(0x2200),reinterpret_cast<ID3D12Resource*>(0x3200),reinterpret_cast<ID3D12Resource*>(0x4200),reinterpret_cast<ID3D12Resource*>(0x5200)};
    const std::array<ID3D12Resource*,5> local={reinterpret_cast<ID3D12Resource*>(0x1500),reinterpret_cast<ID3D12Resource*>(0x2500),reinterpret_cast<ID3D12Resource*>(0x3500),reinterpret_cast<ID3D12Resource*>(0x4500),reinterpret_cast<ID3D12Resource*>(0x5500)};
    Parameter object; ngx_abi::Parameters* api=&object; Attach(api,true,false);
    Test(api,"new.ull",0xfedcba9876543210ULL); Test(api,"new.float",-0.75F); Test(api,"new.double",1.0/3.0);
    Test(api,"\xff\x01",99u); Test(api,"negative",-97); Test(api,"null11",static_cast<ID3D11Resource*>(nullptr));
    Test(api,"null12",static_cast<ID3D12Resource*>(nullptr)); Test(api,"null-pointer",static_cast<void*>(nullptr));
    for(unsigned i=0;i<source.size();++i) Test(api,("resource"+std::to_string(i)).c_str(),source[i]);
    Test(api,"void-resource",static_cast<void*>(source[4])); Test(api,"Scratch",reinterpret_cast<ID3D12Resource*>(0x5600));
    auto snapshot=Capture(api); Frame frame; frame.feature=ngx_abi::super_sampling; frame.feature_id=123;
    frame.source_api_runtime="C:/驱动/_nvngx.dll";
    const auto collected=CollectResources(snapshot,snapshot,std::span(source).first(4)); assert(collected.size()==5 && collected.back()==source[4]);
    Snapshot opaque; opaque.from_factory=true; opaque.values.push_back({"recorded-object",Kind::pointer,Bits(source[4]),0});
    const auto identified=CollectResources(opaque,opaque,std::span(source).first(4),std::span(source).last(1)); assert(identified.size()==5 && Prepare(opaque,identified).values[0].binding==5);
    Resource extra; extra.id=17; extra.desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; extra.desc.Width=256; extra.desc.Height=extra.desc.DepthOrArraySize=extra.desc.MipLevels=1; extra.desc.SampleDesc.Count=1; extra.desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; extra.state=D3D12_RESOURCE_STATE_UNORDERED_ACCESS; frame.resources.push_back(extra);
    frame.creation=Prepare(snapshot,source); frame.evaluation=frame.creation;
    for(const auto& wire:frame.creation.values) if(wire.value.kind>Kind::integer) assert(wire.value.bits==0);
    const auto bytes=Encode(frame); const auto decoded=Decode(bytes);
    assert(decoded.feature_id==123 && decoded.creation.values.size()==snapshot.values.size());
    assert(decoded.source_api_runtime==frame.source_api_runtime);
    auto no_source_runtime=frame;no_source_runtime.source_api_runtime.clear();assert(Decode(Encode(no_source_runtime)).source_api_runtime.empty());
    auto embedded_runtime=frame;embedded_runtime.source_api_runtime.push_back('\0');Reject([&]{Decode(Encode(embedded_runtime));});
    auto old_version=bytes;old_version[0]=2;Reject([&]{Decode(old_version);});
    assert(decoded.resources.size()==1 && decoded.resources[0].id==17 && decoded.resources[0].desc.Width==256 && decoded.resources[0].state==extra.state);
    auto with_observation=frame;auto observed=extra;observed.id=18;observed.observation=true;with_observation.resources.push_back(observed);
    const auto decoded_observation=Decode(Encode(with_observation));assert(decoded_observation.resources[1].observation);
    with_observation.evaluation.values.back().binding=6;Reject([&]{Decode(Encode(with_observation));}); // Observation buffers are never NGX argument bindings.
    Parameter target; const auto scratch=reinterpret_cast<ID3D12Resource*>(0x5700); Apply(decoded.creation,&target,local,scratch);
    for(const auto& value:snapshot.values) {
        const auto& actual=target.values.at(value.name); assert(actual.kind==value.kind);
        auto expected=value.bits;
        for(unsigned i=0;i<source.size();++i) if(value.kind>Kind::integer && expected==Bits(source[i])) expected=Bits(local[i]);
        if(value.name=="Scratch") expected=Bits(scratch);
        assert(actual.bits==expected);
    }
    auto frame11=frame;
    for(auto* block:{&frame11.creation,&frame11.evaluation})for(auto& value:block->values)if(value.value.kind==Kind::d3d12 && value.binding)value.value.kind=Kind::d3d11;
    const std::array<ID3D11Resource*,5> local11={reinterpret_cast<ID3D11Resource*>(0x1600),reinterpret_cast<ID3D11Resource*>(0x2600),reinterpret_cast<ID3D11Resource*>(0x3600),reinterpret_cast<ID3D11Resource*>(0x4600),reinterpret_cast<ID3D11Resource*>(0x5600)};
    Parameter target11;auto* scratch11=reinterpret_cast<ID3D11Resource*>(0x6700);Apply(Decode(Encode(frame11)).creation,&target11,local11,scratch11);
    for(unsigned i=0;i<local11.size();++i){const auto& value=target11.values.at("resource"+std::to_string(i));assert(value.kind==Kind::d3d11 && value.bits==Bits(local11[i]));}
    assert(target11.values.at("Scratch").bits==Bits(scratch11));assert(target11.values.at("null12").kind==Kind::d3d12);
    Reject([&]{Apply(decoded.creation,&target11,local11);});
    auto invalid=bytes; invalid.pop_back(); Reject([&]{Decode(invalid);});
    invalid=bytes; invalid.push_back(0); Reject([&]{Decode(invalid);});
    auto invalid_binding=frame; invalid_binding.evaluation.values.back().binding=6; Reject([&]{Decode(Encode(invalid_binding));});
    Test(api,"unsupported",reinterpret_cast<void*>(0xabcdef)); Reject([&]{Prepare(Capture(api),source);});
    Parameter callbackObject;ngx_abi::Parameters* callbackApi=&callbackObject;assert(Attach(callbackApi,true,false));
    for(const char* key:{"ResourceAllocCallback","BufferAllocCallback","Tex2DAllocCallback","ResourceReleaseCallback","#1","#2","#3","#4"})
        Test(callbackApi,key,reinterpret_cast<void*>(0x12345678));
    auto callbacks=Prepare(Capture(callbackApi),source);
    for(const auto& wire:callbacks.values){assert(wire.value.bits==0);assert(IsCallbackBinding(wire.binding));}
    auto callbackFrame=frame;callbackFrame.creation=callbacks;callbackFrame.evaluation=callbacks;
    const auto callbackRoundtrip=Decode(Encode(callbackFrame));
    Reject([&]{Apply(callbackRoundtrip.creation,&target,local);});
    auto resolve=+[](LocalCallback value)->void*{return reinterpret_cast<void*>(static_cast<uintptr_t>(0x8000+static_cast<unsigned>(value)));};
    target.Reset();Apply(callbackRoundtrip.creation,&target,local,scratch,resolve);
    for(const auto& wire:callbacks.values){assert(target.values.at(wire.value.name).bits==Bits(resolve(Callback(wire.value.name))));}
    assert(Capture(callbackApi).values.front().bits==0x12345678); // The source callback is unchanged.
    auto forged=callbackFrame;forged.creation.values.front().value.name="unknown";
    Reject([&]{Decode(Encode(forged));});
    Detach(callbackApi);
    Parameter sharedObject;ngx_abi::Parameters* sharedApi=&sharedObject;assert(Attach(sharedApi,true,false));
    Test(sharedApi,"Width",1280u);Test(sharedApi,"DLSSG.CmdQueue",reinterpret_cast<void*>(0x12345678));
    Test(sharedApi,"DLSSG.SyncWaitCallback",reinterpret_cast<void*>(0x87654321ULL));
    Test(sharedApi,"FrameGeneration.Available",1u);Test(sharedApi,"New.Unknown.SR.Input",17u);
    Test(sharedApi,"DLSSGWithoutDot",19u);Test(sharedApi,"\xff\x01",23u);
    const auto sharedReplay=Capture(sharedApi,CaptureScope::source_replay);
    const auto sharedAll=Capture(sharedApi);
    assert(sharedReplay.values.size()==4 && sharedAll.values.size()==7);
    assert(Prepare(sharedReplay,{}).values.size()==4); // No foreign queue/callback is serialized.
    assert(sharedObject.values.at("DLSSG.CmdQueue").bits==0x12345678);
    assert(sharedReplay.values[1].name=="New.Unknown.SR.Input" && sharedReplay.values[2].name=="DLSSGWithoutDot");
    for(const auto feature:{ngx_abi::super_sampling,13u,18u})assert(CreationInputs(feature,sharedAll).values.size()==4);
    Detach(sharedApi);
    for(const auto type:{Kind::d3d11,Kind::d3d12,Kind::pointer}){
        Snapshot reused;reused.from_factory=true;
        reused.values={{"Width",Kind::uint,1280,1},{"ResourceAllocCallback",Kind::pointer,0x12345678,2},
            {"Scratch",Kind::d3d12,0,3},{"MotionVectors",type,0xabcdef,4},{"Depth",type,0xabcdef,5},
            {"Color",type,0xabcdef,6},{"Output",type,0xabcdef,7},{"ExposureTexture",type,0xabcdef,8}};
        const auto selected=CreationInputs(ngx_abi::super_sampling,reused);
        assert(selected.values.size()==3 && reused.values.size()==8);
        assert(selected.values[0].bits==1280 && selected.values[1].bits==0x12345678);
        assert(CreationInputs(18,reused).values.size()==8);
        // FG may reuse a parameter block with opaque Color/callback addresses.
        // None belongs to the private SR/NR transport, and the game block stays intact.
        const auto fg=CreationInputs(ngx_abi::frame_generation,reused);
        assert(!ReplayedAtSource(ngx_abi::frame_generation) && fg.values.empty() && reused.values.size()==8);
        Reject([&]{Prepare(fg,{});}); // Native-only features have no transport snapshot.
        assert(ReplayedAtSource(ngx_abi::super_sampling) && ReplayedAtSource(13) && ReplayedAtSource(18));
    }
    assert(NameBytes("\xff\x01")=="ff01");
    Reset(api); Test(api,"after-reset",77u); frame.evaluation=Prepare(Capture(api),source);
    assert(frame.evaluation.resets==1 && frame.evaluation.values.size()==1);
    target.Reset(); Apply(Decode(Encode(frame)).evaluation,&target,local); assert(target.values.size()==1 && target.values.at("after-reset").bits==77);
    auto late=Capture(api); late.from_factory=false; Reject([&]{Prepare(late,source);}); Detach(api);
    // Exercise the actual mapped payload: growth, shrink and a receiver joining after shrink.
    ngx_host::Shared shared; shared.producer_pid=GetCurrentProcessId(); ngx_host::ParameterBuffer producer,reader;
    producer.Publish(shared,frame); assert(reader.Read(shared).evaluation.values.size()==1 && reader.Read(shared).source_api_runtime==frame.source_api_runtime);
    auto larger=frame; larger.evaluation.values.push_back({{std::string(2000,'x'),Kind::uint,5,0}});
    producer.Publish(shared,larger); const auto generation=shared.parameter_generation;
    assert(reader.Read(shared).evaluation.values.size()==2);
    producer.Publish(shared,frame); ngx_host::ParameterBuffer late_reader; assert(late_reader.Read(shared).evaluation.values.size()==1);
    producer.Publish(shared,larger); assert(shared.parameter_generation==generation && late_reader.Read(shared).evaluation.values.size()==2);
}
void FeatureDimensionsTest() {
    using namespace ngx_parameters;
    Block creation;creation.values={{{"Width",Kind::uint,1114}},{{"Height",Kind::uint,626}},
        {{"OutWidth",Kind::uint,1920}},{{"OutHeight",Kind::uint,1080}}};
    ngx_host::FeatureDimensions contract;contract.Bind(ngx_abi::super_sampling,creation);
    Parameter source,target;source.Set("Width",1920u);source.Set("Height",1080u);
    source.Set("OutWidth",1114u);source.Set("OutHeight",626u);
    source.Set("DLSS.Render.Subrect.Dimensions.Width",1000u);
    source.Set("DLSS.Render.Subrect.Dimensions.Height",600u);
    source.Set("Reset",1);source.Set("Output",reinterpret_cast<ID3D12Resource*>(0x4567));
    target.values=source.values;
    D3D12_RESOURCE_DESC output{};output.Width=1920;output.Height=1080;
    assert(contract.RestoreQueryResult(&target,output));
    assert(target.values.at("Width").bits==1114 && target.values.at("OutWidth").bits==1920);
    assert(target.values.at("Height").bits==626 && target.values.at("OutHeight").bits==1080);
    assert(target.values.at("DLSS.Render.Subrect.Dimensions.Width").bits==1000);
    assert(target.values.at("DLSS.Render.Subrect.Dimensions.Height").bits==600);
    assert(target.values.at("Reset").bits==1 && target.values.at("Output").bits==0x4567);
    assert(source.values.at("Width").bits==1920 && source.values.at("OutWidth").bits==1114);
    assert(!contract.RestoreQueryResult(&target,output)); // Already in feature order.
    target.values=source.values;target.Set("OutWidth",1000u);
    assert(!contract.RestoreQueryResult(&target,output) && target.values.at("OutWidth").bits==1000);
    target.values=source.values;target.Set("DLSS.Output.Subrect.Base.X",8u);
    assert(!contract.RestoreQueryResult(&target,output) && target.values.at("Width").bits==1920);
    target.values=source.values;output.Width=2048;
    assert(!contract.RestoreQueryResult(&target,output));output.Width=1920;
    contract.Bind(18,creation);assert(!contract.RestoreQueryResult(&target,output));
    auto next=creation;next.values[2].value.bits=2560;next.values[3].value.bits=1440;
    contract.Bind(ngx_abi::super_sampling,next);
    assert(!contract.RestoreQueryResult(&target,output)); // No previous-feature dimensions reused.
    contract.Bind(ngx_abi::super_sampling,{});assert(!contract.RestoreQueryResult(&target,output));
}
#include "feature_lifetime_test.inl"
int main(int argc,char** argv) {
    if(argc==2 && std::string_view(argv[1])=="--benchmark"){ParameterReuseBenchmark();return 0;}
    Parameter object; ngx_abi::Parameters* api=&object; auto original=*reinterpret_cast<void***>(api);
    assert(ngx_parameters::Attach(api,true,false)); assert(!ngx_parameters::Attach(api,true,false));
    assert(!ngx_parameters::Attach(api,false,true)); assert(!ngx_parameters::Capture(api).prepopulated);
    assert(dynamic_cast<Parameter*>(api)==&object); // RTTI and pointer identity preserved.
    Test(api,"ull",0xfedcba9876543210ULL); Test(api,"float",-0.75F); Test(api,"double",1.0/3.0);
    Test(api,"uint",42u); Test(api,"int",-97); Test(api,"d3d11",reinterpret_cast<ID3D11Resource*>(0x1100));
    Test(api,"d3d12",reinterpret_cast<ID3D12Resource*>(0x1200)); Test(api,"void",reinterpret_cast<void*>(0x1300));
    // Unknown names, legacy byte identifiers and type changes have no whitelist.
    Test(api,"Extra.Parameter.OutsideOldTable",23.5); Test(api,"\xff\x01",99u); Test(api,"uint",-3);
    auto captured=ngx_parameters::Capture(api); assert(captured.sets==11 && captured.values.size()==10 && captured.from_factory);
    Reset(api); captured=ngx_parameters::Capture(api); assert(captured.resets==1 && captured.values.empty() && object.values.empty());
    Test(api,"after-reset",-5.0F); ngx_parameters::Detach(api); assert(*reinterpret_cast<void***>(api)==original);
    assert(ngx_parameters::Attach(api,false,true)); captured=ngx_parameters::Capture(api); assert(!captured.from_factory && captured.prepopulated && captured.id==2);
    ngx_parameters::Detach(api);
    TransportTest();
    ParameterPhaseTest();
    FeatureDimensionsTest();
    FeatureLifetimeTest();
    const std::array<unsigned,2> expected_keys={45,36}; assert(ngx_diagnostic::MenuKeys("45,36")==expected_keys);
    Reject([]{ngx_diagnostic::MenuKeys("45");}); Reject([]{ngx_diagnostic::MenuKeys("45,0");});
    Reject([]{ngx_diagnostic::MenuKey("36junk");});
    std::cout<<"{\"passed\":true,\"types\":8,\"unknownNames\":true,\"reset\":true,\"identityAndRtti\":true,\"lateAttachIdentified\":true,\"typedTransport\":true,\"unboundPointerRejected\":true,\"mappingGrowthAndLateJoin\":true,\"phaseResources\":30,\"phaseScalars\":26,\"phaseAliases\":8}\n";
}
