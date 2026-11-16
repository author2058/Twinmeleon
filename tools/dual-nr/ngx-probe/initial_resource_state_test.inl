void InitialResourceStateTest() {
    using U=reshade::api::resource_usage;
    using ngx_initial_resource_state::Native;
    if(Native(U::undefined) || Native(U::general)!=D3D12_RESOURCE_STATE_COMMON ||
        Native(U::present)!=D3D12_RESOURCE_STATE_PRESENT || Native(U::cpu_access)!=D3D12_RESOURCE_STATE_GENERIC_READ ||
        Native(U::constant_buffer)!=D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER ||
        Native(U::shader_resource)!= (D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE))
        throw std::runtime_error("Public initial state semantics differ");
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"initial state debug layer");debug->EnableDebugLayer();
    Gpu gpu;ComPtr<ID3D12Device8> device;Check(gpu.device.As(&device),"initial state device8");
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC1 desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=256;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource1> extended;Check(device->CreateCommittedResource2(&heap,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,nullptr,IID_PPV_ARGS(&extended)),"initial state newer creation");
    ComPtr<ID3D12Resource> resource;Check(extended.As(&resource),"initial state base resource");
    D3D12_RESOURCE_STATES state{};
    if(continuation::ResolveSubmittedState(resource.Get(),0,&state))throw std::runtime_error("Creation was unexpectedly registered");
    if(!ngx_initial_resource_state::Created(resource.Get(),U::cpu_access) ||
        !continuation::ResolveSubmittedState(resource.Get(),0,&state) || state!=D3D12_RESOURCE_STATE_GENERIC_READ)
        throw std::runtime_error("Public creation event did not preserve real state");
    continuation::ForgetResource(resource.Get());

    ComPtr<ID3D12Device10> enhanced;Check(gpu.device.As(&enhanced),"initial state device10");
    ComPtr<ID3D12InfoQueue> messages;Check(gpu.device.As(&messages),"buffer initial state info queue");messages->ClearStoredMessages();
    heap.Type=D3D12_HEAP_TYPE_DEFAULT;desc.Width=1028;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ComPtr<ID3D12Resource> buffer;
    const auto created=enhanced->CreateCommittedResource3(&heap,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_BARRIER_LAYOUT_UNDEFINED,nullptr,nullptr,0,nullptr,IID_PPV_ARGS(&buffer));
    if(FAILED(created))for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T bytes=0;Check(messages->GetMessage(i,nullptr,&bytes),"initial create message size");std::vector<BYTE> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes),"initial create message");
        std::cerr<<message->pDescription<<'\n';
    }
    Check(created,"layout-based buffer creation");
    const auto initial=ngx_initial_resource_state::Created(buffer.Get(),U::undefined);
    if(!initial || *initial!=D3D12_RESOURCE_STATE_COMMON ||
        !continuation::ResolveSubmittedState(buffer.Get(),0,&state) || state!=D3D12_RESOURCE_STATE_COMMON)
        throw std::runtime_error("Layout-based buffer initial state was not recorded as COMMON");
    auto heap_desc=gpu.descriptors->GetDesc();heap_desc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    ComPtr<ID3D12DescriptorHeap> readable;Check(gpu.device->CreateDescriptorHeap(&heap_desc,IID_PPV_ARGS(&readable)),"buffer initial CPU descriptors");
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};uav.Format=DXGI_FORMAT_R32_TYPELESS;uav.ViewDimension=D3D12_UAV_DIMENSION_BUFFER;
    uav.Buffer.NumElements=257;uav.Buffer.Flags=D3D12_BUFFER_UAV_FLAG_RAW;
    gpu.device->CreateUnorderedAccessView(buffer.Get(),nullptr,&uav,gpu.descriptors->GetCPUDescriptorHandleForHeapStart());
    gpu.device->CreateUnorderedAccessView(buffer.Get(),nullptr,&uav,readable->GetCPUDescriptorHandleForHeapStart());
    twinmeleon::d3d12_replay_resource_parts::transition(gpu.list.Get(),buffer.Get(),0,*initial,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    auto* descriptors=gpu.descriptors.Get();gpu.list->SetDescriptorHeaps(1,&descriptors);const UINT values[]={19,19,19,19};
    gpu.list->ClearUnorderedAccessViewUint(descriptors->GetGPUDescriptorHandleForHeapStart(),readable->GetCPUDescriptorHandleForHeapStart(),buffer.Get(),values,0,nullptr);
    gpu.Submit();gpu.Verify(buffer.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,19);

    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;shape.Width=shape.Height=8;
    shape.DepthOrArraySize=shape.MipLevels=shape.SampleDesc.Count=1;shape.Format=DXGI_FORMAT_R32_UINT;
    ComPtr<ID3D12Resource> texture;Check(gpu.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&shape,
        D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&texture)),"undefined texture test resource");
    if(ngx_initial_resource_state::Created(texture.Get(),U::undefined) || continuation::ResolveSubmittedState(texture.Get(),0,&state))
        throw std::runtime_error("Undefined texture initial usage was guessed");
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T bytes=0;Check(messages->GetMessage(i,nullptr,&bytes),"initial state message size");std::vector<BYTE> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes),"initial state message");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);
    }
    continuation::ForgetResource(buffer.Get());
    std::cout<<"{\"publicInitialState\":true,\"newerCreation\":true,\"resource1\":true,\"uploadState\":true,\"enhancedBufferCommon\":true,\"nativeGpuValue\":19,\"undefinedTextureNotGuessed\":true,\"apiErrors\":0}"<<std::endl;
}
