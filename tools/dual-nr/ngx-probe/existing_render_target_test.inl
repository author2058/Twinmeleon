#include "../../../src/discovery/d3d12_replay_retirement.hpp"
void ExistingRenderTargetTest() {
    Gpu gpu;
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    shape.Width=shape.Height=8;shape.DepthOrArraySize=2;shape.MipLevels=2;shape.SampleDesc.Count=1;
    shape.Format=DXGI_FORMAT_R32_FLOAT;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    auto color=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
    D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=5;
    ComPtr<ID3D12DescriptorHeap> heap;Check(gpu.device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)),"recovered RTV heap");
    const auto first=heap->GetCPUDescriptorHandleForHeapStart();const auto stride=gpu.device->GetDescriptorHandleIncrementSize(hd.Type);
    const FLOAT initial[]={0.25F,0.25F,0.25F,0.25F},changed[]={0.75F,0.75F,0.75F,0.75F};
    for(UINT layer=0;layer<2;++layer)for(UINT mip=0;mip<2;++mip) {
        D3D12_RENDER_TARGET_VIEW_DESC view{};view.Format=shape.Format;view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
        view.Texture2DArray={mip,layer,1,0};const D3D12_CPU_DESCRIPTOR_HANDLE cpu{first.ptr+SIZE_T(layer*2+mip)*stride};
        gpu.device->CreateRenderTargetView(color.Get(),&view,cpu);gpu.list->ClearRenderTargetView(cpu,initial,0,nullptr);
    }
    const reshade::api::resource_view_desc api(reshade::api::resource_view_type::texture_2d_array,
        reshade::api::format::r32_float,1,1,1,1);
    D3D12_RENDER_TARGET_VIEW_DESC recovered{};
    if(!ngx_existing_render_targets::Description(api,shape,recovered))throw std::runtime_error("Existing RTV conversion rejected source");
    const D3D12_CPU_DESCRIPTOR_HANDLE selected{first.ptr+SIZE_T(4)*stride};
    gpu.device->CreateRenderTargetView(color.Get(),&recovered,selected);gpu.list->ClearRenderTargetView(selected,changed,0,nullptr);gpu.Submit();
    for(UINT part=0;part<4;++part){const float expected=part==3?0.75F:0.25F;unsigned bits=0;memcpy(&bits,&expected,4);gpu.Verify(color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,bits,part);}
    namespace depth=ngx_existing_depth_views;
    twinmeleon::downstream_replay::retain_cpu_metadata=true;
    struct ResetDepth{~ResetDepth(){depth::devices.clear();twinmeleon::downstream_replay::retain_cpu_metadata=false;}}reset_depth;
    shape.Format=DXGI_FORMAT_R32_TYPELESS;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    auto depth_image=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_DEPTH_WRITE);
    hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;hd.NumDescriptors=8;
    ComPtr<ID3D12DescriptorHeap> depth_heap;Check(gpu.device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&depth_heap)),"recovered DSV heap");
    const auto depth_first=depth_heap->GetCPUDescriptorHandleForHeapStart();const auto depth_stride=gpu.device->GetDescriptorHandleIncrementSize(hd.Type);
    const auto handle=[&](UINT slot){return D3D12_CPU_DESCRIPTOR_HANDLE{depth_first.ptr+SIZE_T(slot)*depth_stride};};
    gpu.Begin();
    for(UINT layer=0;layer<2;++layer)for(UINT mip=0;mip<2;++mip) {
        D3D12_DEPTH_STENCIL_VIEW_DESC view{};view.Format=DXGI_FORMAT_D32_FLOAT;view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
        view.Texture2DArray={mip,layer,1};const auto cpu=handle(layer*2+mip);
        gpu.device->CreateDepthStencilView(depth_image.Get(),&view,cpu);depth::Created(gpu.device.Get(),depth_image.Get(),&view,cpu);
        gpu.list->ClearDepthStencilView(cpu,D3D12_CLEAR_FLAG_DEPTH,0.25F,0,0,nullptr);
    }
    gpu.device->CopyDescriptorsSimple(1,handle(4),handle(3),hd.Type);
    const UINT one=1;auto to=handle(4),from=handle(3);
    depth::Copied(gpu.device.Get(),1,&to,&one,1,&from,&one,hd.Type);
    depth::Record record;
    if(!depth::Find(gpu.device.Get(),to.ptr,depth_image.Get(),record))throw std::runtime_error("DSV copy metadata unavailable");
    gpu.device->CreateDepthStencilView(depth_image.Get(),&record.description,handle(5));
    gpu.list->ClearDepthStencilView(handle(5),D3D12_CLEAR_FLAG_DEPTH,0.75F,0,0,nullptr);gpu.Submit();
    for(UINT part=0;part<4;++part){const float expected=part==3?0.75F:0.25F;unsigned bits=0;memcpy(&bits,&expected,4);gpu.Verify(depth_image.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,bits,part);}
    record.description.Flags=D3D12_DSV_FLAG_READ_ONLY_DEPTH;
    gpu.device->CreateDepthStencilView(depth_image.Get(),&record.description,handle(6));
    depth::Created(gpu.device.Get(),depth_image.Get(),&record.description,handle(6));
    to=handle(7);from=handle(6);depth::Copied(gpu.device.Get(),1,&to,nullptr,1,&from,nullptr,hd.Type);
    if(!depth::Find(gpu.device.Get(),to.ptr,depth_image.Get(),record) || record.description.Flags!=D3D12_DSV_FLAG_READ_ONLY_DEPTH)
        throw std::runtime_error("Native DSV read-only flag changed during copy");
    from=handle(5);depth::Copied(gpu.device.Get(),1,&to,nullptr,1,&from,nullptr,hd.Type);
    if(depth::Find(gpu.device.Get(),to.ptr,depth_image.Get(),record))throw std::runtime_error("Unknown DSV copy retained stale flags");
    depth::Forget(gpu.device.Get(),depth_image.Get());
    if(depth::Find(gpu.device.Get(),handle(4).ptr,depth_image.Get(),record))throw std::runtime_error("Retired resource retained DSV metadata");
    twinmeleon::downstream_replay::retain_cpu_metadata=false;
    depth::Created(gpu.device.Get(),depth_image.Get(),&record.description,handle(6));
    depth::Copied(gpu.device.Get(),1,&to,nullptr,1,&from,nullptr,hd.Type);
    if(!depth::devices.at(gpu.device.Get()).views.empty() || depth::Find(gpu.device.Get(),handle(6).ptr,depth_image.Get(),record))
        throw std::runtime_error("Disabled post-effects metadata still recorded DSV changes");
    shape.Width=shape.Height=4;shape.DepthOrArraySize=shape.MipLevels=1;
    shape.Format=DXGI_FORMAT_R32_UINT;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto pending=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    ComPtr<ID3D12Fence> retired;
    for(UINT value:{17u,31u}) {
        gpu.Begin();gpu.Stamp(pending.Get(),0,value);Check(gpu.list->Close(),"retirement test close");
        ID3D12CommandList* lists[]={gpu.list.Get()};gpu.queue->ExecuteCommandLists(1,lists);
        Check(twinmeleon::d3d12_replay_retirement::wait(gpu.queue.Get(),retired,value),"private queue retirement");
        if(retired->GetCompletedValue()<value)throw std::runtime_error("Retirement returned before GPU completion");
        gpu.Verify(pending.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,value);
    }
    std::cout<<"{\"existingRenderTargetDescription\":true,\"nativeMipAndArrayPixelsVerified\":true,\"otherSubresourcesPreserved\":true,\"depthPixelsVerified\":true,\"depthReadOnlyFlagPreserved\":true,\"depthOverwriteAndRetirement\":true,\"queueRetirementPixelsVerified\":true}"<<std::endl;
}
