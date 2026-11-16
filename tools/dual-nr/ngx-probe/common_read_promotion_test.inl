// A private SRV read and its native consumer share the original COMMON input.
// No per-subresource preparation is necessary; later explicit writes still
// transition from the shader state actually used by the native consumer.
void CommonReadPromotionTest(Gpu& gpu) {
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    shape.Width=shape.Height=4;shape.DepthOrArraySize=shape.MipLevels=1;
    shape.SampleDesc.Count=1;shape.Format=DXGI_FORMAT_R32_UINT;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto input=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    auto replacement=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    std::array<ComPtr<ID3D12Resource>,3> outputs;
    for(auto& output:outputs)output=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;heap.NumDescriptors=2;
    ComPtr<ID3D12DescriptorHeap> cpu,shader;
    Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&cpu)),"common read clear CPU descriptors");
    heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&shader)),"common read clear GPU descriptors");
    const auto stride=gpu.device->GetDescriptorHandleIncrementSize(heap.Type);
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};uav.Format=shape.Format;uav.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
    gpu.Begin();auto* visible=shader.Get();gpu.list->SetDescriptorHeaps(1,&visible);
    for(unsigned i=0;i<2;++i) {
        auto* resource=i?replacement.Get():input.Get();
        const D3D12_CPU_DESCRIPTOR_HANDLE from{cpu->GetCPUDescriptorHandleForHeapStart().ptr+SIZE_T(i)*stride};
        const D3D12_CPU_DESCRIPTOR_HANDLE to{shader->GetCPUDescriptorHandleForHeapStart().ptr+SIZE_T(i)*stride};
        const D3D12_GPU_DESCRIPTOR_HANDLE target{shader->GetGPUDescriptorHandleForHeapStart().ptr+UINT64(i)*stride};
        gpu.device->CreateUnorderedAccessView(resource,nullptr,&uav,from);
        gpu.device->CopyDescriptorsSimple(1,to,from,heap.Type);
        const UINT values[]={i?33U:11U,0,0,0};
        gpu.list->ClearUnorderedAccessViewUint(target,from,resource,values,0,nullptr);
    }
    auto common=Transition(input.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON);
    auto copy=Transition(replacement.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
    gpu.list->ResourceBarrier(1,&common);gpu.list->ResourceBarrier(1,&copy);gpu.Submit();
    const char code[]="Texture2D<uint> source:register(t0);RWTexture2D<uint> target:register(u0);[numthreads(8,8,1)]void main(uint3 p:SV_DispatchThreadID){if(p.x<4&&p.y<4)target[p.xy]=source.Load(int3(p.xy,0));}";
    std::array<ngx_host::Kernel,3> kernels;
    for(auto& kernel:kernels)kernel.Init(gpu.device.Get(),code);
    gpu.Begin();
    kernels[0].Draw(gpu.device.Get(),gpu.list.Get(),input.Get(),shape.Format,outputs[0].Get(),4,4,4,4);
    kernels[1].Draw(gpu.device.Get(),gpu.list.Get(),input.Get(),shape.Format,outputs[1].Get(),4,4,4,4);
    auto write=Transition(input.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
    gpu.list->ResourceBarrier(1,&write);gpu.list->CopyResource(input.Get(),replacement.Get());
    std::swap(write.Transition.StateBefore,write.Transition.StateAfter);gpu.list->ResourceBarrier(1,&write);
    kernels[2].Draw(gpu.device.Get(),gpu.list.Get(),input.Get(),shape.Format,outputs[2].Get(),4,4,4,4);
    gpu.Submit();
    gpu.Verify(outputs[0].Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,11);
    gpu.Verify(outputs[1].Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,11);
    gpu.Verify(outputs[2].Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,33);
    gpu.Verify(input.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,33);
    std::cout<<"{\"commonReadPromotionGpu\":true,\"privateAndNativeReads\":11,\"laterNativeWrite\":33,\"perSubresourcePreparation\":0}"<<std::endl;
}
