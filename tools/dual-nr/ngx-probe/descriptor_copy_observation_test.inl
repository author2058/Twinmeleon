#include "source_descriptor_copies.hpp"
#include "../../../src/discovery/d3d12_descriptor_view_observation.hpp"
// The GPU fixture links the actual native entry wrappers and supplies only the
// metadata sink. The product supplies its existing descriptor catalog here.
namespace twinmeleon::downstream_replay {
void copy_views(ID3D12Device* device,UINT dc,const D3D12_CPU_DESCRIPTOR_HANDLE* destinations,const UINT* sizes,
    UINT sc,const D3D12_CPU_DESCRIPTOR_HANDLE* sources,const UINT* source_sizes,D3D12_DESCRIPTOR_HEAP_TYPE type) noexcept {
    if(const auto* observer=route_observer.load();observer && observer->copy_views)
        observer->copy_views(device,dc,destinations,sizes,sc,sources,source_sizes,type);
}
}
void DescriptorCopyObservationTest(Gpu& gpu) {
    using ViewObservation=twinmeleon::descriptor_view_observation;
    for(unsigned kind=1;kind<=5;++kind) {
        unsigned fallback=0,aliases=0;std::uintptr_t actual=0;
        {
            ViewObservation outer(kind);
            {ViewObservation child(kind);ViewObservation::native_scope written(kind,23);}
            if(outer.native_observed)throw std::runtime_error("Nested facade changed another view's native outcome");
            {ViewObservation::native_scope unrelated(kind+1,99);}
            if(outer.native_observed)throw std::runtime_error("Another descriptor kind satisfied the view observation");
            outer.finish(11,[&]{++fallback;},[&](auto){++aliases;});
            {ViewObservation::native_scope written(kind,17);
                ViewObservation::native_scope mirror(kind,99);}
            outer.finish(17,[&]{++fallback;},[&](auto){++aliases;});
            outer.finish(11,[&]{++fallback;},[&](auto value){actual=value;++aliases;});
        }
        if(fallback!=1 || aliases!=1 || actual!=17 || ViewObservation::current || ViewObservation::native_depth)
            throw std::runtime_error("Native view reuse, translated handle, mirror suppression or fallback differed");
    }
    using Copy=ngx_source_descriptor_copies::Copy;using Simple=ngx_source_descriptor_copies::Simple;
    const auto old_copy=ngx_source_descriptor_copies::original_copy;const auto old_simple=ngx_source_descriptor_copies::original_simple;
    auto* old_observer=twinmeleon::downstream_replay::route_observer.load();
    struct Restore {Copy copy;Simple simple;const twinmeleon::downstream_replay::route_callbacks* observer;
        ~Restore(){ngx_source_descriptor_copies::original_copy=copy;ngx_source_descriptor_copies::original_simple=simple;twinmeleon::downstream_replay::route_observer=observer;}
    } restore{old_copy,old_simple,old_observer};
    const auto table=*reinterpret_cast<void***>(gpu.device.Get());
    ngx_source_descriptor_copies::original_copy=reinterpret_cast<Copy>(table[23]);
    ngx_source_descriptor_copies::original_simple=reinterpret_cast<Simple>(table[24]);
    static UINT observations=0,total_slots=0;observations=total_slots=0;
    twinmeleon::downstream_replay::route_callbacks observer{};
    observer.copy_views=[](ID3D12Device*,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE*,const UINT* sizes,
        UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,const UINT*,D3D12_DESCRIPTOR_HEAP_TYPE)noexcept {
        ++observations;for(UINT i=0;i<count;++i)total_slots+=sizes?sizes[i]:1;
    };
    twinmeleon::downstream_replay::route_observer=&observer;
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;shape.Width=shape.Height=4;
    shape.DepthOrArraySize=shape.MipLevels=1;shape.SampleDesc.Count=1;shape.Format=DXGI_FORMAT_R32_UINT;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto a=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS),b=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;heap.NumDescriptors=2;
    ComPtr<ID3D12DescriptorHeap> cpu;Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&cpu)),"copy observation CPU heap");
    heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;ComPtr<ID3D12DescriptorHeap> shader;
    Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&shader)),"copy observation GPU heap");
    const auto stride=gpu.device->GetDescriptorHandleIncrementSize(heap.Type);
    const auto first=cpu->GetCPUDescriptorHandleForHeapStart(),to=shader->GetCPUDescriptorHandleForHeapStart();
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};uav.Format=shape.Format;uav.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
    gpu.device->CreateUnorderedAccessView(a.Get(),nullptr,&uav,first);
    gpu.device->CreateUnorderedAccessView(b.Get(),nullptr,&uav,{first.ptr+stride});
    {
        twinmeleon::descriptor_copy_observation facade;
        ngx_source_descriptor_copies::CopiedSimple(gpu.device.Get(),1,to,{first.ptr+stride},heap.Type);
        if(!facade.native_observed)throw std::runtime_error("Facade failed to observe its native simple copy");
        if(!facade.native_observed)twinmeleon::downstream_replay::copy_views(gpu.device.Get(),1,&to,nullptr,1,&first,nullptr,heap.Type);
    }
    if(observations!=1 || total_slots!=1)throw std::runtime_error("Facade and native copy were both observed");
    const auto clear=[&](UINT index,D3D12_CPU_DESCRIPTOR_HANDLE from,ID3D12Resource* resource,UINT value) {
        auto* descriptors=shader.Get();gpu.list->SetDescriptorHeaps(1,&descriptors);const UINT values[]={value,value,value,value};
        auto gpu_handle=shader->GetGPUDescriptorHandleForHeapStart();gpu_handle.ptr+=UINT64(index)*stride;
        gpu.list->ClearUnorderedAccessViewUint(gpu_handle,from,resource,values,0,nullptr);
    };
    gpu.Begin();clear(0,{first.ptr+stride},b.Get(),33);gpu.Submit();gpu.Verify(b.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,33);
    const UINT size=2;ngx_source_descriptor_copies::Copied(gpu.device.Get(),1,&to,&size,1,&first,&size,heap.Type);
    if(observations!=2 || total_slots!=3)throw std::runtime_error("Native-only ranged copy was not observed once");
    gpu.Begin();clear(0,first,a.Get(),17);clear(1,{first.ptr+stride},b.Get(),29);gpu.Submit();
    gpu.Verify(a.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,17);gpu.Verify(b.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,29);
    // An add-on/forwarder chose the second native view. A stale facade value
    // would target A; the translated alias must retain native B without a new view.
    {
        ViewObservation facade(2);
        {ViewObservation::native_scope written(2,first.ptr+stride);}
        facade.finish(to.ptr,[&]{gpu.device->CopyDescriptorsSimple(1,to,first,heap.Type);},[&](std::uintptr_t value) {
            gpu.device->CopyDescriptorsSimple(1,to,{value},heap.Type);
        });
        gpu.Begin();clear(0,{first.ptr+stride},b.Get(),41);gpu.Submit();
        gpu.Verify(a.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,17);
        gpu.Verify(b.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,41);
    }
    {
        twinmeleon::descriptor_copy_observation outer;
        {twinmeleon::descriptor_copy_observation inner;ngx_source_descriptor_copies::CopiedSimple(gpu.device.Get(),1,to,first,heap.Type);
            if(!inner.native_observed)throw std::runtime_error("Nested native observation was lost");}
        if(!outer.native_observed)throw std::runtime_error("Nested facade would duplicate native observation");
    }
    {
        twinmeleon::descriptor_copy_observation facade;
        ngx_source_descriptor_copies::original_simple(gpu.device.Get(),1,to,first,heap.Type);
        if(facade.native_observed)throw std::runtime_error("Unobserved native method disabled the facade fallback");
        twinmeleon::downstream_replay::copy_views(gpu.device.Get(),1,&to,nullptr,1,&first,nullptr,heap.Type);
    }
    if(observations!=4 || total_slots!=5 || twinmeleon::descriptor_copy_observation::current)
        throw std::runtime_error("Descriptor copy observation scope leaked or lost a copy");
    std::cout<<"{\"nativeDescriptorCopies\":true,\"facadeDeduplicated\":true,\"nativeOnlyObserved\":true,\"fallbackPreserved\":true,\"nestedScope\":true,\"gpuSimpleAndRanges\":true,\"nativeViewReuse\":true,\"translatedViewGpuResult\":true,\"internalMirrorIgnored\":true}"<<std::endl;
}
