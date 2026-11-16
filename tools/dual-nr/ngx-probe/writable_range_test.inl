// Native D3D12 validation of the all-remaining array count observed in FH6.
void WritableRangeTest() {
    using namespace twinmeleon::d3d12_replay_resource_parts;
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"array range debug layer");debug->EnableDebugLayer();
    Gpu gpu;ComPtr<ID3D12InfoQueue> messages;Check(gpu.device.As(&messages),"array range info queue");messages->ClearStoredMessages();
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    shape.Width=shape.Height=8;shape.DepthOrArraySize=12;shape.MipLevels=3;
    shape.Format=DXGI_FORMAT_R32_UINT;shape.SampleDesc.Count=1;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_DEFAULT;ComPtr<ID3D12Resource> texture;
    Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
        nullptr,IID_PPV_ARGS(&texture)),"array range texture");
    auto heap_shape=gpu.descriptors->GetDesc();heap_shape.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    ComPtr<ID3D12DescriptorHeap> readable;Check(gpu.device->CreateDescriptorHeap(&heap_shape,IID_PPV_ARGS(&readable)),"array range CPU heap");
    D3D12_UNORDERED_ACCESS_VIEW_DESC view{};view.Format=shape.Format;view.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
    view.Texture2DArray.ArraySize=UINT_MAX;
    gpu.device->CreateUnorderedAccessView(texture.Get(),nullptr,&view,gpu.descriptors->GetCPUDescriptorHandleForHeapStart());
    gpu.device->CreateUnorderedAccessView(texture.Get(),nullptr,&view,readable->GetCPUDescriptorHandleForHeapStart());
    const UINT value[]={71,71,71,71};auto* heap=gpu.descriptors.Get();gpu.list->SetDescriptorHeaps(1,&heap);
    gpu.list->ClearUnorderedAccessViewUint(heap->GetGPUDescriptorHandleForHeapStart(),readable->GetCPUDescriptorHandleForHeapStart(),
        texture.Get(),value,0,nullptr);gpu.Submit();
    const auto selected=writable_range(shape,0,0,UINT_MAX,0,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    if(selected.size()!=12 || !selected.contains(0) || !selected.contains(33))
        throw std::runtime_error("All-remaining writable range differs from native array shape");
    for(const UINT slice:{0u,5u,11u})gpu.Verify(texture.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,71,slice*shape.MipLevels);
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T bytes=0;Check(messages->GetMessage(i,nullptr,&bytes),"array range message size");std::vector<BYTE> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes),"array range message");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);
    }
    std::cout<<"{\"nativeAllRemainingArrayUav\":true,\"arraySlices\":12,\"firstMiddleLastGpuValues\":71,\"apiErrors\":0}"<<std::endl;
}
