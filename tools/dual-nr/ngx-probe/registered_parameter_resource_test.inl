void RegisteredParameterResourceTest() {
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"parameter resource debug layer");debug->EnableDebugLayer();
    Gpu gpu;ngx_resources::Source source;ngx_resources::Host host;
    source.scope=host.scope=L"registered-parameter-";
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width=desc.Height=1;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R32_UINT;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto original=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    continuation::InitialState(original.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    ngx_parameters::Snapshot snapshot;snapshot.from_factory=true;snapshot.id=77;
    snapshot.values={{"ExposureTexture",ngx_parameters::Kind::pointer,reinterpret_cast<uintptr_t>(original.Get()),1},
        {"Private.Texture.Input",ngx_parameters::Kind::pointer,reinterpret_cast<uintptr_t>(original.Get()),2}};
    const std::array<ID3D12Resource*,4> primary{};
    const auto collected=ngx_parameters::CollectResources({},snapshot,primary,{},&continuation::FindResourceByAddress);
    if(collected.size()!=5 || collected.back()!=original.Get())throw std::runtime_error("Registered resource missing or duplicated outside the current segment");
    std::vector<ComPtr<ID3D12Resource>> objects{original};
    ID3D12Resource* previous=nullptr;
    for(unsigned value=41;value<=43;++value) {
        if(value>41)gpu.Begin();
        gpu.Stamp(original.Get(),0,value);gpu.Submit();gpu.Begin();
        ngx_parameters::Frame frame;frame.evaluation=ngx_parameters::Prepare(snapshot,collected,"evaluation");
        source.CopyInputs(gpu.device.Get(),gpu.list.Get(),GetCurrentProcessId(),objects,frame,[](auto resource){
            D3D12_RESOURCE_STATES state{};
            if(!continuation::ResolveSubmittedState(resource,0,&state))throw std::runtime_error("Registered resource state missing");
            return state;
        });
        gpu.Submit();gpu.Begin();
        std::vector<ID3D12Resource*> parameters(4);
        host.CopyInputs(gpu.device.Get(),gpu.adapter.Get(),gpu.list.Get(),gpu.list.Get(),GetCurrentProcessId(),0,frame,parameters);
        OwnedParameters target;ngx_parameters::Apply(frame.evaluation,&target,parameters);
        if(parameters.size()!=5 || target.values.at("ExposureTexture").bits!=reinterpret_cast<uintptr_t>(parameters[4]) ||
            target.values.at("Private.Texture.Input").bits!=target.values.at("ExposureTexture").bits)
            throw std::runtime_error("Opaque parameter did not preserve its relocated resource binding");
        if(previous && previous!=parameters[4])throw std::runtime_error("Registered input was reallocated between unchanged frames");
        host.FinishEvaluation(gpu.device.Get(),gpu.queue.Get(),gpu.list.Get(),gpu.allocator.Get(),frame,GetTickCount64()+30000);
        previous=parameters[4];gpu.Submit();gpu.Verify(parameters[4],D3D12_RESOURCE_STATE_COMMON,value);
    }
    continuation::ForgetResource(original.Get());
    const auto retired=ngx_parameters::CollectResources({},snapshot,primary,{},&continuation::FindResourceByAddress);
    bool rejected=false;
    try {ngx_parameters::Prepare(snapshot,retired,"evaluation");}catch(const std::runtime_error&){rejected=true;}
    if(!rejected)throw std::runtime_error("Forgotten opaque resource no longer reports its missing binding");
    ComPtr<ID3D12InfoQueue> info;Check(gpu.device.As(&info),"parameter resource info queue");
    for(UINT64 i=0;i<info->GetNumStoredMessages();++i) {
        SIZE_T bytes=0;info->GetMessage(i,nullptr,&bytes);std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(info->GetMessage(i,message,&bytes),"parameter resource API message");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);
    }
    std::cout<<"{\"registeredOpaqueResource\":true,\"currentSegmentEmpty\":true,\"privateName\":true,\"gpuValues\":[41,42,43],\"reused\":true,\"retiredRejected\":true,\"apiErrors\":0}"<<std::endl;
}
