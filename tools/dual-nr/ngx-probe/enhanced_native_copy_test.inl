void EnhancedNativeCopyTest() {
    namespace enhanced=twinmeleon::d3d12_enhanced_layouts;
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"enhanced copy debug");debug->EnableDebugLayer();
    Gpu gpu;ComPtr<ID3D12Device10> device;Check(gpu.device.As(&device),"enhanced copy device10");
    ComPtr<ID3D12InfoQueue> messages;Check(gpu.device.As(&messages),"enhanced copy info queue");
    ComPtr<ID3D12GraphicsCommandList7> commands;Check(gpu.list.As(&commands),"enhanced copy command list7");
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC1 shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;shape.Width=shape.Height=8;
    shape.DepthOrArraySize=shape.MipLevels=shape.SampleDesc.Count=1;shape.Format=DXGI_FORMAT_R32_UINT;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ComPtr<ID3D12Resource> source;Check(device->CreateCommittedResource3(&heap,D3D12_HEAP_FLAG_NONE,&shape,
        D3D12_BARRIER_LAYOUT_UNDEFINED,nullptr,nullptr,0,nullptr,IID_PPV_ARGS(&source)),"enhanced copy source");
    auto desc=source->GetDesc();auto target=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_DESCRIPTOR_HEAP_DESC view_shape{};view_shape.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;view_shape.NumDescriptors=1;
    ComPtr<ID3D12DescriptorHeap> cpu_view;Check(gpu.device->CreateDescriptorHeap(&view_shape,IID_PPV_ARGS(&cpu_view)),"enhanced copy CPU view");
    D3D12_UNORDERED_ACCESS_VIEW_DESC view{};view.Format=shape.Format;view.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
    gpu.device->CreateUnorderedAccessView(source.Get(),nullptr,&view,cpu_view->GetCPUDescriptorHandleForHeapStart());
    gpu.device->CreateUnorderedAccessView(source.Get(),nullptr,&view,gpu.descriptors->GetCPUDescriptorHandleForHeapStart());
    enhanced::Tracker tracker;
    const auto barrier=[&](D3D12_BARRIER_LAYOUT before,D3D12_BARRIER_LAYOUT after,D3D12_BARRIER_ACCESS from,D3D12_BARRIER_ACCESS to) {
        D3D12_TEXTURE_BARRIER value{};value.pResource=source.Get();value.LayoutBefore=before;value.LayoutAfter=after;
        value.AccessBefore=from;value.AccessAfter=to;value.SyncBefore=before==D3D12_BARRIER_LAYOUT_UNDEFINED?D3D12_BARRIER_SYNC_NONE:D3D12_BARRIER_SYNC_ALL;
        value.SyncAfter=D3D12_BARRIER_SYNC_ALL;value.Subresources.IndexOrFirstMipLevel=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        if(before==D3D12_BARRIER_LAYOUT_UNDEFINED)value.Flags=D3D12_TEXTURE_BARRIER_FLAG_DISCARD;
        D3D12_BARRIER_GROUP group{};group.Type=D3D12_BARRIER_TYPE_TEXTURE;group.NumBarriers=1;group.pTextureBarriers=&value;
        commands->Barrier(1,&group);tracker.observe(1,&group);
    };
    barrier(D3D12_BARRIER_LAYOUT_UNDEFINED,D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS,D3D12_BARRIER_ACCESS_NO_ACCESS,D3D12_BARRIER_ACCESS_UNORDERED_ACCESS);
    auto* shader_heap=gpu.descriptors.Get();gpu.list->SetDescriptorHeaps(1,&shader_heap);
    const UINT initial[]={19,19,19,19};gpu.list->ClearUnorderedAccessViewUint(shader_heap->GetGPUDescriptorHandleForHeapStart(),cpu_view->GetCPUDescriptorHandleForHeapStart(),source.Get(),initial,0,nullptr);
    barrier(D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS,D3D12_BARRIER_LAYOUT_SHADER_RESOURCE,D3D12_BARRIER_ACCESS_UNORDERED_ACCESS,D3D12_BARRIER_ACCESS_SHADER_RESOURCE);
    auto target_state=D3D12_RESOURCE_STATE_COPY_DEST;std::map<UINT,D3D12_RESOURCE_STATES> target_parts,source_parts{{0,D3D12_RESOURCE_STATE_COMMON}};
    {
        enhanced::LegacyCopy lease(gpu.list.Get(),source.Get(),source_parts,tracker,true);
        if(!lease.active() || source_parts.at(0)!=D3D12_RESOURCE_STATE_COMMON)throw std::runtime_error("Enhanced COMMON bridge was not recorded");
        twinmeleon::d3d12_replay_resource_parts::copy(gpu.list.Get(),source.Get(),target.Get(),target_state,target_parts,source_parts);
    }
    // The next genuine native enhanced barrier validates restoration. Native
    // writes after the private copy must not change the copied prior version.
    barrier(D3D12_BARRIER_LAYOUT_SHADER_RESOURCE,D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS,D3D12_BARRIER_ACCESS_SHADER_RESOURCE,D3D12_BARRIER_ACCESS_UNORDERED_ACCESS);
    const UINT later[]={33,33,33,33};gpu.list->ClearUnorderedAccessViewUint(shader_heap->GetGPUDescriptorHandleForHeapStart(),cpu_view->GetCPUDescriptorHandleForHeapStart(),source.Get(),later,0,nullptr);
    barrier(D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS,D3D12_BARRIER_LAYOUT_COMMON,D3D12_BARRIER_ACCESS_UNORDERED_ACCESS,D3D12_BARRIER_ACCESS_COMMON);
    gpu.Submit();gpu.Verify(target.Get(),target_state,19);gpu.Verify(source.Get(),D3D12_RESOURCE_STATE_COMMON,33);
    gpu.Begin();desc.MipLevels=2;
    auto partitioned=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_COMMON);
    D3D12_TEXTURE_BARRIER common{};common.pResource=partitioned.Get();
    common.LayoutBefore=common.LayoutAfter=D3D12_BARRIER_LAYOUT_COMMON;
    common.SyncBefore=common.SyncAfter=D3D12_BARRIER_SYNC_ALL;
    common.AccessBefore=common.AccessAfter=D3D12_BARRIER_ACCESS_COMMON;
    common.Subresources.IndexOrFirstMipLevel=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    D3D12_BARRIER_GROUP group{};group.Type=D3D12_BARRIER_TYPE_TEXTURE;group.NumBarriers=1;group.pTextureBarriers=&common;
    commands->Barrier(1,&group);tracker.observe(1,&group);
    auto legacy=Transition(partitioned.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    legacy.Transition.Subresource=0;gpu.list->ResourceBarrier(1,&legacy);tracker.legacy(partitioned.Get(),0);
    if(tracker.find(partitioned.Get(),0))throw std::runtime_error("Legacy subresource retained its enhanced layout");
    if(!tracker.find(partitioned.Get(),1))throw std::runtime_error("One legacy subresource erased the other enhanced subresources");
    std::swap(legacy.Transition.StateBefore,legacy.Transition.StateAfter);gpu.list->ResourceBarrier(1,&legacy);
    tracker.legacy(partitioned.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES);gpu.Submit();
    if(tracker.contains(partitioned.Get()))throw std::runtime_error("Legacy whole-resource transition retained enhanced layouts");
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i){SIZE_T bytes=0;Check(messages->GetMessage(i,nullptr,&bytes),"enhanced copy message size");std::vector<BYTE> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes),"enhanced copy message");if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"{\"enhancedNativeCopy\":true,\"observedLayout\":true,\"commonInterop\":true,\"restoredEnhancedLayout\":true,\"privatePriorVersion\":19,\"laterNativeVersion\":33,\"apiErrors\":0}"<<std::endl;
}
