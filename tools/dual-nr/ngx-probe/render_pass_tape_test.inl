{
    D3D12_RESOURCE_DESC pass_shape{};pass_shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    pass_shape.Width=pass_shape.Height=8;pass_shape.DepthOrArraySize=pass_shape.MipLevels=1;pass_shape.SampleDesc.Count=1;
    pass_shape.Format=DXGI_FORMAT_R8G8B8A8_UNORM;pass_shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    auto reference=Texture(gpu.device.Get(),pass_shape,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
    auto flattened=Texture(gpu.device.Get(),pass_shape,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
    auto private_color=Texture(gpu.device.Get(),pass_shape,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
    D3D12_DESCRIPTOR_HEAP_DESC pass_heap_shape{};pass_heap_shape.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;pass_heap_shape.NumDescriptors=2;
    ComPtr<ID3D12DescriptorHeap> pass_heap;Check(gpu.device->CreateDescriptorHeap(&pass_heap_shape,IID_PPV_ARGS(&pass_heap)),"render pass test RTVs");
    const auto pass_handle=pass_heap->GetCPUDescriptorHandleForHeapStart();
    static D3D12_CPU_DESCRIPTOR_HANDLE private_handle;private_handle={pass_handle.ptr+gpu.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV)};
    gpu.device->CreateRenderTargetView(private_color.Get(),nullptr,private_handle);
    D3D12_RENDER_PASS_RENDER_TARGET_DESC pass{};pass.cpuDescriptor=pass_handle;
    pass.BeginningAccess.Type=D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR;
    pass.BeginningAccess.Clear.ClearValue.Format=pass_shape.Format;
    pass.BeginningAccess.Clear.ClearValue.Color[0]=pass.BeginningAccess.Clear.ClearValue.Color[3]=1;
    pass.EndingAccess.Type=D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE;
    ComPtr<ID3D12GraphicsCommandList4> pass_list;Check(gpu.list.As(&pass_list),"render pass test interface");
    gpu.device->CreateRenderTargetView(reference.Get(),nullptr,pass_handle);
    gpu.Begin();pass_list->BeginRenderPass(1,&pass,nullptr,D3D12_RENDER_PASS_FLAG_NONE);pass_list->EndRenderPass();gpu.Submit();
    gpu.Verify(reference.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,0xff0000ff);
    gpu.device->CreateRenderTargetView(flattened.Get(),nullptr,pass_handle);
    gpu.Begin();continuation::Attach(gpu.list.Get());twinmeleon::downstream_replay::deferred_commands_enabled=true;
    pass_list->BeginRenderPass(1,&pass,nullptr,D3D12_RENDER_PASS_FLAG_NONE);pass_list->EndRenderPass();
    // Rewrite the caller's array and CPU descriptor after recording. Neither
    // the native nor private replay may borrow those mutable inputs.
    pass.BeginningAccess.Clear.ClearValue.Color[0]=0;pass.BeginningAccess.Clear.ClearValue.Color[1]=1;
    gpu.device->CreateRenderTargetView(reference.Get(),nullptr,pass_handle);
    Check(gpu.list->Close(),"render pass test close");
    static UINT target_events=0,clear_events=0;target_events=clear_events=0;
    callbacks.targets=[](ID3D12GraphicsCommandList*,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE*,BOOL,const D3D12_CPU_DESCRIPTOR_HANDLE*)noexcept{target_events+=count?1:2;};
    callbacks.clear_target=[](ID3D12GraphicsCommandList* to,D3D12_CPU_DESCRIPTOR_HANDLE,const FLOAT* color,UINT count,const D3D12_RECT* rects)noexcept{
        ++clear_events;to->ClearRenderTargetView(private_handle,color,count,rects);
    };
    twinmeleon::downstream_replay::route_observer=&callbacks;
    ID3D12CommandList* pass_commands[]={gpu.list.Get()};continuation::SubmitPlainDeferred(gpu.queue.Get(),1,pass_commands);
    Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"render pass test signal");WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    twinmeleon::downstream_replay::route_observer=nullptr;twinmeleon::downstream_replay::deferred_commands_enabled=false;continuation::Detach(gpu.list.Get());
    gpu.Verify(flattened.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,0xff0000ff);
    gpu.Verify(private_color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,0xff0000ff);
    if(target_events!=3 || clear_events!=1)throw std::runtime_error("Render pass target/clear metadata differed from native execution");
    auto unsupported=continuation::render_pass_tape::Capture(gpu.list.Get(),1,&pass,nullptr,D3D12_RENDER_PASS_FLAG_SUSPENDING_PASS);
    bool rejected=false;try{unsupported->Validate();}catch(const std::runtime_error&){rejected=true;}
    if(!rejected)throw std::runtime_error("Suspending render pass was silently flattened");
    unsupported->flags=D3D12_RENDER_PASS_FLAG_NONE;unsupported->colors[0].EndingAccess.Type=D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_RESOLVE;
    rejected=false;try{unsupported->Validate();}catch(const std::runtime_error&){rejected=true;}
    if(!rejected)throw std::runtime_error("Render pass resolve was silently omitted");
    std::cout<<"{\"renderPassNormalization\":true,\"nativeAndPrivateGpuBytesVerified\":true,\"descriptorAndClearSnapshot\":true,\"unsupportedAccessVisible\":true}"<<std::endl;
}
