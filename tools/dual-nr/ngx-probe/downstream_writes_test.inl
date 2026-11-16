#include "../../../src/discovery/d3d12_replay_immediate_writes.hpp"
namespace write_test {
using twinmeleon::d3d12_replay_writes::BufferRange;
inline std::array<BufferRange,2> ranges;
inline std::string failure;
inline UINT immediate_calls=0,native_calls=0,float_calls=0;
inline bool expect_modes=true;
inline std::array<ID3D12Resource*,2> colors{};
inline ID3D12Resource* original_color=nullptr;
inline ID3D12Device* device=nullptr;
inline ID3D12DescriptorHeap *shader=nullptr,*cpu=nullptr,*original_shader=nullptr;
inline D3D12_UNORDERED_ACCESS_VIEW_DESC description{};
inline void VerifyRect(Gpu& gpu,ID3D12Resource* resource) {
    const auto shape=resource->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes=0;
    gpu.device->GetCopyableFootprints(&shape,0,1,0,&footprint,nullptr,nullptr,&bytes);
    D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;
    buffer.Height=1;buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_READBACK;ComPtr<ID3D12Resource> readback;
    Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)),"float clear readback");
    gpu.Begin();auto before=Transition(resource,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);gpu.list->ResourceBarrier(1,&before);
    D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=resource;from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    to.pResource=readback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;
    gpu.list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
    std::swap(before.Transition.StateBefore,before.Transition.StateAfter);gpu.list->ResourceBarrier(1,&before);gpu.Submit();
    void* data=nullptr;D3D12_RANGE region{0,SIZE_T(bytes)};Check(readback->Map(0,&region,&data),"float clear map");
    bool equal=true;
    for(UINT y=0;y<8;++y)for(UINT x=0;x<8;++x) {
        FLOAT value=0;memcpy(&value,static_cast<const BYTE*>(data)+footprint.Offset+y*footprint.Footprint.RowPitch+x*4,4);
        equal&=value==((x>=2 && x<6 && y>=1 && y<7)?0.75f:0.25f);
    }
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);
    if(!equal)throw std::runtime_error("Float UAV clear changed pixels outside its captured rectangle or omitted its private write");
}
}

void DownstreamWritesTest(Gpu& gpu,twinmeleon::downstream_replay::route_callbacks callbacks) {
    namespace writes=twinmeleon::d3d12_replay_writes;
    namespace test=write_test;
    test::failure.clear();test::immediate_calls=test::native_calls=test::float_calls=0;
    D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=256;
    buffer.Height=1;buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    auto original=Texture(gpu.device.Get(),buffer,false,D3D12_RESOURCE_STATE_COPY_DEST);
    auto a=Texture(gpu.device.Get(),buffer,false,D3D12_RESOURCE_STATE_COPY_DEST),b=Texture(gpu.device.Get(),buffer,false,D3D12_RESOURCE_STATE_COPY_DEST);
    auto control=Texture(gpu.device.Get(),buffer,false,D3D12_RESOURCE_STATE_COPY_DEST);
    test::ranges={writes::BufferRange{original->GetGPUVirtualAddress(),a->GetGPUVirtualAddress(),256},
        writes::BufferRange{original->GetGPUVirtualAddress(),b->GetGPUVirtualAddress(),256}};
    const auto& range=test::ranges[0];
    if(range.map(range.original-4) || range.map(range.original+256) || range.map(range.original+252)!=range.replacement+252)
        throw std::runtime_error("Immediate address mapping lost its buffer offset or accepted another resource");
    bool invalid=false;try{(void)range.map(range.original+1);}catch(const std::runtime_error&){invalid=true;}
    if(!invalid)throw std::runtime_error("Immediate write accepted an unaligned private address");
    callbacks.write_immediate=[](ID3D12GraphicsCommandList* to,UINT count,const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER* values,const D3D12_WRITEBUFFERIMMEDIATE_MODE* modes) noexcept {
        try {
            ++test::immediate_calls;
            if(count!=128 || (modes!=nullptr)!=test::expect_modes)throw std::runtime_error("Immediate arguments or null modes were not captured");
            for(UINT i=0;i<count;++i)if(modes && modes[i]!=(i%2?D3D12_WRITEBUFFERIMMEDIATE_MODE_DEFAULT:D3D12_WRITEBUFFERIMMEDIATE_MODE_MARKER_OUT))
                throw std::runtime_error("Immediate per-write ordering mode was changed");
            for(const auto& mapped:test::ranges)
                if(!writes::Immediate(to,count,values,modes,[&](auto address){return mapped.map(address);}))
                    throw std::runtime_error("Immediate private destination was not selected");
        }catch(const std::runtime_error& error){test::failure=error.what();}
    };
    for(unsigned run=0;run<2;++run) {
        if(run) {
            auto replacement=Texture(gpu.device.Get(),buffer,false,D3D12_RESOURCE_STATE_COPY_DEST);
            const auto previous_address=original->GetGPUVirtualAddress();original=std::move(replacement);
            if(previous_address==original->GetGPUVirtualAddress())throw std::runtime_error("Replacement buffer did not provide a distinct address for the lifetime check");
            for(auto& mapping:test::ranges)mapping.original=original->GetGPUVirtualAddress();
        }
        test::expect_modes=run==0;const UINT value=run?83u:61u;
        gpu.Begin();continuation::Attach(gpu.list.Get());twinmeleon::downstream_replay::deferred_commands_enabled=true;
        std::array<D3D12_WRITEBUFFERIMMEDIATE_PARAMETER,128> values{};
        std::array<D3D12_WRITEBUFFERIMMEDIATE_MODE,128> modes{};
        for(UINT i=0;i<64;++i) {
            values[i*2]={original->GetGPUVirtualAddress()+i*4,value};
            values[i*2+1]={control->GetGPUVirtualAddress()+i*4,71};
            modes[i*2]=D3D12_WRITEBUFFERIMMEDIATE_MODE_MARKER_OUT;modes[i*2+1]=D3D12_WRITEBUFFERIMMEDIATE_MODE_DEFAULT;
        }
        ComPtr<ID3D12GraphicsCommandList2> immediate;Check(gpu.list.As(&immediate),"write test list2");
        immediate->WriteBufferImmediate(UINT(values.size()),values.data(),test::expect_modes?modes.data():nullptr);
        for(auto& entry:values){entry.Value=99;entry.Dest=control->GetGPUVirtualAddress();}modes.fill(D3D12_WRITEBUFFERIMMEDIATE_MODE_MARKER_IN);
        Check(gpu.list->Close(),"write test close");
        for(auto& operation:continuation::Find(gpu.list.Get())->tape->operations)if(operation.kind==66) {
            auto native=operation.original_commands;
            operation.original_commands=[native](auto* to){++test::native_calls;native(to);};
        }
        twinmeleon::downstream_replay::route_observer=&callbacks;
        ID3D12CommandList* submit[]={gpu.list.Get()};continuation::SubmitPlainDeferred(gpu.queue.Get(),1,submit);
        Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"write test signal");WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
        twinmeleon::downstream_replay::route_observer=nullptr;twinmeleon::downstream_replay::deferred_commands_enabled=false;
        continuation::Detach(gpu.list.Get());continuation::Retire();
        if(!test::failure.empty())throw std::runtime_error(test::failure);
        gpu.Verify(original.Get(),D3D12_RESOURCE_STATE_COPY_DEST,value);gpu.Verify(a.Get(),D3D12_RESOURCE_STATE_COPY_DEST,value);
        gpu.Verify(b.Get(),D3D12_RESOURCE_STATE_COPY_DEST,value);gpu.Verify(control.Get(),D3D12_RESOURCE_STATE_COPY_DEST,71);
    }
    if(test::immediate_calls!=2 || test::native_calls!=2)throw std::runtime_error("Immediate routing duplicated or omitted an original operation");

    D3D12_RESOURCE_DESC texture{};texture.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;texture.Width=texture.Height=8;
    texture.DepthOrArraySize=texture.MipLevels=1;texture.SampleDesc.Count=1;texture.Format=DXGI_FORMAT_R32_FLOAT;texture.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto color=Texture(gpu.device.Get(),texture,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    auto color_a=Texture(gpu.device.Get(),texture,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS),color_b=Texture(gpu.device.Get(),texture,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    auto other=Texture(gpu.device.Get(),texture,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;heap.NumDescriptors=3;
    ComPtr<ID3D12DescriptorHeap> clear_cpu,private_cpu,private_shader;
    Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&clear_cpu)),"float clear CPU heap");
    Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&private_cpu)),"float clear private CPU heap");
    heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&private_shader)),"float clear private shader heap");
    test::description={};test::description.Format=texture.Format;test::description.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
    gpu.Begin();const FLOAT initial[]{0.25f,0.25f,0.25f,0.25f};unsigned index=0;
    for(auto* resource:{color.Get(),color_a.Get(),color_b.Get()}) {
        writes::FloatClear(gpu.device.Get(),gpu.list.Get(),resource,nullptr,&test::description,gpu.descriptors.Get(),index,clear_cpu.Get(),index,initial,0,nullptr);++index;
        D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;barrier.UAV.pResource=resource;gpu.list->ResourceBarrier(1,&barrier);
    }
    gpu.Submit();
    test::colors={color_a.Get(),color_b.Get()};test::original_color=color.Get();test::device=gpu.device.Get();
    test::shader=private_shader.Get();test::cpu=private_cpu.Get();test::original_shader=gpu.descriptors.Get();
    callbacks.clear_float=[](ID3D12GraphicsCommandList* to,D3D12_CPU_DESCRIPTOR_HANDLE,ID3D12Resource* resource,const FLOAT* values,UINT count,const D3D12_RECT* rects) noexcept {
        ++test::float_calls;
        if(resource!=test::original_color || count!=1 || values[0]!=0.75f || rects[0].left!=2 || rects[0].right!=6) {
            test::failure="Float clear values, view identity or rectangle were not captured";return;
        }
        for(UINT side=0;side<2;++side)
            writes::FloatClear(test::device,to,test::colors[side],nullptr,&test::description,test::shader,side,test::cpu,side,values,count,rects);
        to->SetDescriptorHeaps(1,&test::original_shader);
    };
    const auto native_cpu=clear_cpu->GetCPUDescriptorHandleForHeapStart();
    gpu.device->CreateUnorderedAccessView(color.Get(),nullptr,&test::description,native_cpu);
    gpu.device->CreateUnorderedAccessView(color.Get(),nullptr,&test::description,gpu.descriptors->GetCPUDescriptorHandleForHeapStart());
    gpu.Begin();continuation::Attach(gpu.list.Get());twinmeleon::downstream_replay::deferred_commands_enabled=true;
    auto* native_heap=gpu.descriptors.Get();gpu.list->SetDescriptorHeaps(1,&native_heap);
    FLOAT value[]{0.75f,0.75f,0.75f,0.75f};D3D12_RECT rectangle{2,1,6,7};
    gpu.list->ClearUnorderedAccessViewFloat(gpu.descriptors->GetGPUDescriptorHandleForHeapStart(),native_cpu,color.Get(),value,1,&rectangle);
    gpu.device->CreateUnorderedAccessView(other.Get(),nullptr,&test::description,native_cpu);
    std::fill_n(value,4,0.5f);rectangle={0,0,8,8};Check(gpu.list->Close(),"float clear frozen close");
    for(auto& operation:continuation::Find(gpu.list.Get())->tape->operations)if(operation.kind==50) {
        auto native=operation.original_commands;
        operation.original_commands=[native](auto* to){++test::native_calls;native(to);};
    }
    twinmeleon::downstream_replay::route_observer=&callbacks;
    ID3D12CommandList* submit[]={gpu.list.Get()};continuation::SubmitPlainDeferred(gpu.queue.Get(),1,submit);
    Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"float clear frozen signal");WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    twinmeleon::downstream_replay::route_observer=nullptr;twinmeleon::downstream_replay::deferred_commands_enabled=false;
    continuation::Detach(gpu.list.Get());continuation::Retire();
    if(!test::failure.empty())throw std::runtime_error(test::failure);
    if(test::float_calls!=1 || test::native_calls!=3)throw std::runtime_error("Float clear routing duplicated or omitted an original operation");
    for(auto* resource:{color.Get(),color_a.Get(),color_b.Get()})test::VerifyRect(gpu,resource);
    std::cout<<"{\"downstreamWrites\":true,\"twoPrivateBranches\":true,\"immediateOffsets\":true,\"mixedSharedAddresses\":true,\"perWriteModes\":true,\"nullModes\":true,\"argumentsFrozen\":true,\"floatRectangles\":true,\"overwrittenUavSnapshot\":true,\"nativeCallsOnce\":true,\"gpuBytesVerified\":true}"<<std::endl;
}
