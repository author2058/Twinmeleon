void ReplayDescriptorArenaTest(){
    using namespace twinmeleon::d3d12_replay_descriptors;
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"descriptor arena debug");debug->EnableDebugLayer();
    Gpu gpu;ComPtr<ID3D12InfoQueue> messages;Check(gpu.device.As(&messages),"descriptor arena messages");messages->ClearStoredMessages();
    Arena arena;Slice a,b,unretired,reused,shader_a,shader_b,large;
    Check(arena.Allocate(gpu.device.Get(),D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1,false,1,0,a),"arena first RTV");
    Check(arena.Allocate(gpu.device.Get(),D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1,false,1,0,b),"arena second RTV");
    if(a.heap!=b.heap || a.offset==b.offset)throw std::runtime_error("Same-frame descriptor slices overlap or allocate independent heaps");
    Check(arena.Allocate(gpu.device.Get(),D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1,false,2,0,unretired),"arena in-flight RTV");
    if(unretired.heap==a.heap)throw std::runtime_error("Uncompleted descriptor page was reused");
    Check(arena.Allocate(gpu.device.Get(),D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,64,true,1,0,shader_a),"arena shader A");
    Check(arena.Allocate(gpu.device.Get(),D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,32,true,1,0,shader_b),"arena shader B");
    if(shader_a.heap!=shader_b.heap || shader_b.offset<shader_a.offset+64)throw std::runtime_error("Shader-visible snapshots overlap");
    Check(arena.Allocate(gpu.device.Get(),D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,5000,true,1,0,large),"arena larger request");
    if(large.heap->GetDesc().NumDescriptors<5000)throw std::runtime_error("Descriptor arena imposed a fixed workload cap");
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;shape.Width=shape.Height=4;
    shape.DepthOrArraySize=shape.MipLevels=shape.SampleDesc.Count=1;shape.Format=DXGI_FORMAT_R8G8B8A8_UNORM;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    auto left=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_RENDER_TARGET),right=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
    const auto stride=gpu.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    auto first=a.heap->GetCPUDescriptorHandleForHeapStart(),second=b.heap->GetCPUDescriptorHandleForHeapStart();first.ptr+=a.offset*stride;second.ptr+=b.offset*stride;
    gpu.device->CreateRenderTargetView(left.Get(),nullptr,first);gpu.device->CreateRenderTargetView(right.Get(),nullptr,second);
    const FLOAT red[]={1,0,0,1},green[]={0,1,0,1};gpu.list->ClearRenderTargetView(first,red,0,nullptr);gpu.list->ClearRenderTargetView(second,green,0,nullptr);gpu.Submit();
    Check(arena.Allocate(gpu.device.Get(),D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1,false,3,1,reused),"arena completed reuse");
    if(reused.heap!=a.heap || reused.offset!=0)throw std::runtime_error("Completed descriptor page was not reset for reuse");
    gpu.Verify(left.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,0xff0000ff);gpu.Verify(right.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,0xff00ff00);
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i){SIZE_T bytes=0;Check(messages->GetMessage(i,nullptr,&bytes),"arena message size");std::vector<BYTE> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes),"arena message");if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"{\"descriptorArena\":true,\"immutableSlices\":true,\"inFlightNotReused\":true,\"completedPageReused\":true,\"gpuBytesVerified\":true,\"largerRequestsSupported\":true,\"apiErrors\":0}"<<std::endl;
}
