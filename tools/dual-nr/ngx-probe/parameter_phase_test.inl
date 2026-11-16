#include <chrono>
// The separate verifier compares this metadata with the pinned public contract.
void ParameterPhaseTest() {
    using namespace ngx_parameters;
    const auto address=0x123456780ULL;
    size_t resources=0,scalars=0,aliases=0;
    for(const auto kind:{Kind::d3d11,Kind::d3d12,Kind::pointer}) {
        Snapshot reused;reused.id=123;reused.resets=2;reused.sets=99;reused.from_factory=true;reused.prepopulated=true;
        reused.values={{"Width",Kind::uint,1280,1},{"Height",Kind::uint,720,2},
            {"OutWidth",Kind::uint,1920,3},{"OutHeight",Kind::uint,1080,4},
            {"ResourceAllocCallback",Kind::pointer,0x12345678,5},{"Scratch",Kind::d3d12,0,6},
            {"Unknown.Creation.Option",Kind::integer,17,7}};
        for(const auto& field:dlss_evaluation_fields) {
            const auto type=field.type==EvaluationType::resource?kind:field.type==EvaluationType::floating?Kind::floating:
                field.type==EvaluationType::uint?Kind::uint:Kind::integer;
            reused.values.push_back({std::string(field.name),type,field.type==EvaluationType::resource?address:1,8});
            if(!field.alias.empty())reused.values.push_back({std::string(field.alias),type,field.type==EvaluationType::resource?address:1,9});
        }
        const auto native=reused;
        const auto creation=CreationInputs(ngx_abi::super_sampling,reused);
        assert(creation.values.size()==7 && creation.id==123 && creation.resets==2 && creation.sets==99);
        assert(creation.from_factory && creation.prepopulated && reused.values.size()==native.values.size());
        const auto prepared=Prepare(creation,{},"creation");
        assert(prepared.values.size()==7 && IsCallbackBinding(prepared.values[4].binding));
        for(size_t i=0;i<reused.values.size();++i) {
            assert(reused.values[i].name==native.values[i].name && reused.values[i].bits==native.values[i].bits);
            assert(reused.values[i].kind==native.values[i].kind && reused.values[i].order==native.values[i].order);
        }
        assert(CreationInputs(18,reused).values.size()==native.values.size());
        assert(CreationInputs(13,reused).values.size()==native.values.size());
        assert(CreationInputs(ngx_abi::frame_generation,reused).values.empty());
        for(const auto& field:dlss_evaluation_fields)if(field.type==EvaluationType::resource) {
            // A stale creation address is not retained; each frame binds its own resource.
            for(const auto bits:{0x1200ULL,0x2200ULL,0ULL}) {
                Snapshot evaluation;evaluation.from_factory=true;evaluation.id=123;
                evaluation.values.push_back({std::string(field.name),kind,bits,1});
                if(!field.alias.empty())evaluation.values.push_back({std::string(field.alias),kind,bits,2});
                const std::array primary={reinterpret_cast<ID3D12Resource*>(0x1000)};
                const std::array observed={reinterpret_cast<ID3D12Resource*>(bits)};
                const auto bindings=CollectResources({},evaluation,primary,observed);
                const auto block=Prepare(evaluation,bindings,"evaluation");
                for(const auto& wire:block.values)assert(wire.binding==(bits?2:0) && wire.value.bits==0 && wire.value.kind==kind);
                const std::array local={reinterpret_cast<ID3D12Resource*>(0x3000),reinterpret_cast<ID3D12Resource*>(0x4000)};
                Parameter target;
                if(kind==Kind::d3d11) {
                    const std::array local11={reinterpret_cast<ID3D11Resource*>(0x3000),reinterpret_cast<ID3D11Resource*>(0x4000)};
                    Apply(block,&target,local11);
                } else Apply(block,&target,local);
                for(const auto& [name,value]:target.values)assert(value.bits==(bits?0x4000:0));
            }
        }
        // Private scalar names survive; unbound private pointers keep the real error.
        Snapshot unknown;unknown.from_factory=true;unknown.id=77;
        unknown.values={{"Private.Input",Kind::pointer,address,1}};
        assert(CreationInputs(ngx_abi::super_sampling,unknown).values.size()==1);
        bool rejected=false;
        try { Prepare(unknown,{},"evaluation"); }
        catch(const std::runtime_error& error) {
            const std::string message=error.what();rejected=true;
            assert(message.find("name_bytes=507269766174652e496e707574")!=std::string::npos);
            assert(message.find("phase=evaluation parameter_id=77")!=std::string::npos);
        }
        assert(rejected);
    }
    // Reset, temporal values, subrects and exposure remain current-frame values.
    Parameter source;auto* api=static_cast<ngx_abi::Parameters*>(&source);assert(Attach(api,true,false));
    DispatchSet(api,"Width",1280u);DispatchSet(api,"AnimatedTextureMask",reinterpret_cast<void*>(address));
    DispatchSet(api,"Reset",1);DispatchSet(api,"DLSS.Pre.Exposure",0.5f);
    const auto creation=CreationInputs(ngx_abi::super_sampling,Capture(api));
    assert(creation.values.size()==1);
    DispatchSet(api,"AnimatedTextureMask",static_cast<void*>(nullptr));
    DispatchSet(api,"Reset",0);DispatchSet(api,"DLSS.Pre.Exposure",2.0f);
    const auto current=Capture(api);const auto bindings=CollectResources(creation,current,{});
    Parameter target;Apply(Prepare(current,bindings,"evaluation"),&target,std::span<ID3D12Resource* const>{});
    assert(target.values.at("AnimatedTextureMask").bits==0 && target.values.at("Reset").bits==0);
    assert(target.values.at("DLSS.Pre.Exposure").bits==Bits(2.0f));
    assert(creation.values.size()==1 && creation.values.front().bits==1280);
    Reset(api);DispatchSet(api,"Width",2560u);
    const auto recreated=CreationInputs(ngx_abi::super_sampling,Capture(api));
    assert(recreated.resets==1 && recreated.values.size()==1 && recreated.values.front().bits==2560);
    Detach(api);
    for(const auto& field:dlss_evaluation_fields){
        field.type==EvaluationType::resource?++resources:++scalars;
        if(!field.alias.empty())++aliases;
    }
    assert(resources==30 && scalars==26 && aliases==8);
}

__declspec(noinline) unsigned long long ConsumeCreation(const ngx_parameters::Snapshot& snapshot) {
    return snapshot.values.front().bits+snapshot.values.back().bits+snapshot.values.size();
}
void ParameterReuseBenchmark() {
    using namespace ngx_parameters;
    Snapshot creation;creation.from_factory=true;
    creation.values={{"Width",Kind::uint,1280,1},{"Height",Kind::uint,720,2},
        {"OutWidth",Kind::uint,1920,3},{"OutHeight",Kind::uint,1080,4},
        {"PerfQualityValue",Kind::integer,2,5},{"DLSS.Feature.Create.Flags",Kind::integer,1,6},
        {"DLSS.Enable.Output.Subrects",Kind::integer,1,7},{"Private.Creation.Option",Kind::uint,17,8}};
    const auto cached=CreationInputs(ngx_abi::super_sampling,creation);
    constexpr unsigned iterations=200000;
    volatile unsigned long long checksum=0;
    auto measure=[&](bool reuse) {
        const auto start=std::chrono::steady_clock::now();
        for(unsigned i=0;i<iterations;++i) {
            if(reuse)checksum=checksum+ConsumeCreation(cached);
            else {
                auto copy=creation;
                // The old PrepareFrame repeated this five-resource filter.
                std::erase_if(copy.values,[](const Value& value){
                    return NativePresentationParameter(value.name) ||
                        (value.kind>=Kind::d3d11 && (value.name=="Color" || value.name=="Output" ||
                        value.name=="Depth" || value.name=="MotionVectors" || value.name=="ExposureTexture"));
                });
                checksum=checksum+ConsumeCreation(copy);
            }
        }
        return std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count()/iterations;
    };
    for(unsigned round=0;round<3;++round) {
        const auto legacy=measure(false),reuse=measure(true);
        std::cout<<"{\"benchmark\":\"creation_snapshot_only\",\"round\":"<<round
            <<",\"iterations\":"<<iterations<<",\"legacy_us\":"<<legacy<<",\"reuse_us\":"<<reuse<<"}\n";
    }
    assert(checksum==6ULL*iterations*ConsumeCreation(cached));
}
