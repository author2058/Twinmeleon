#pragma once
#include "lane_transport.hpp"
#include "host_resource_bank.hpp"

inline void SnapshotInputFailureTest() {
    D3D12_RESOURCE_DESC desc{};
    ngx_source::ValidateSnapshotInput(desc,0,0);
    desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=1473;desc.Height=807;
    desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R32_FLOAT;
    ngx_source::ValidateSnapshotInput(desc,1,0);
    auto pyramid=desc;pyramid.MipLevels=12;ngx_source::ValidateSnapshotInput(pyramid,1,0);
    for(unsigned property=0;property<4;++property) {
        auto invalid=desc;
        if(property==0)invalid.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE3D;
        if(property==1){invalid.MipLevels=2;invalid.Format=DXGI_FORMAT_R24G8_TYPELESS;}
        if(property==2)invalid.DepthOrArraySize=2;
        if(property==3)invalid.SampleDesc.Count=4;
        bool rejected=false;
        try {ngx_source::ValidateSnapshotInput(invalid,1,0);}
        catch(const ngx_host::HostFailure& error) {
            const std::string detail=error.what();
            rejected=detail.find("role=depth")!=std::string::npos && detail.find("width=1473")!=std::string::npos &&
                detail.find("mips=")!=std::string::npos && detail.find("array=")!=std::string::npos && detail.find("samples=")!=std::string::npos;
        }
        if(!rejected)throw std::runtime_error("Unsupported snapshot shape did not retain its recoverable type and resource details");
    }
    std::cout<<"{\"snapshotInputFailure\":true,\"knownFailureType\":true,\"resourceDetails\":true}"<<std::endl;
}

inline void TypelessDepthSnapshotTest() {
    ComPtr<ID3D12Debug1> debug;
    Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"typeless depth debug layer");
    debug->EnableDebugLayer();debug->SetEnableGPUBasedValidation(TRUE);
    Gpu source,host;host.Submit();
    ComPtr<ID3D12InfoQueue> source_messages,host_messages;
    Check(source.device.As(&source_messages),"typeless source messages");
    Check(host.device.As(&host_messages),"typeless host messages");
    source_messages->ClearStoredMessages();host_messages->ClearStoredMessages();
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    shape.Width=17;shape.Height=9;shape.DepthOrArraySize=shape.MipLevels=1;shape.SampleDesc.Count=1;
    shape.Format=DXGI_FORMAT_R32_TYPELESS;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_CLEAR_VALUE clear{};clear.Format=DXGI_FORMAT_D32_FLOAT;clear.DepthStencil.Depth=0.375f;
    ComPtr<ID3D12Resource> original;
    Check(source.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,
        D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,IID_PPV_ARGS(&original)),"typeless depth source");
    D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};heap_desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;heap_desc.NumDescriptors=1;
    ComPtr<ID3D12DescriptorHeap> dsv_heap;
    Check(source.device->CreateDescriptorHeap(&heap_desc,IID_PPV_ARGS(&dsv_heap)),"typeless depth view heap");
    D3D12_DEPTH_STENCIL_VIEW_DESC view{};view.Format=DXGI_FORMAT_D32_FLOAT;view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
    const auto dsv=dsv_heap->GetCPUDescriptorHandleForHeapStart();source.device->CreateDepthStencilView(original.Get(),&view,dsv);
    source.list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,0.375f,0,0,nullptr);
    constexpr auto reading=static_cast<D3D12_RESOURCE_STATES>(D3D12_RESOURCE_STATE_DEPTH_READ|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    auto change=Transition(original.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,reading);source.list->ResourceBarrier(1,&change);
    auto output_desc=shape;output_desc.Format=DXGI_FORMAT_R32_FLOAT;output_desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto output=Texture(source.device.Get(),output_desc,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);source.Submit();
    Shared owner;owner.producer_pid=GetCurrentProcessId();
    std::array<ngx_source::LaneTransport,2> lanes;
    std::array<D3D12_RESOURCE_DESC,4> shapes{};shapes[1]=shape;shapes[3]=output_desc;
    continuation::Segment segment;segment.inputs[1]=original;segment.inputs[3]=output;segment.evaluation=42;
    ngx_source::FrameParameters parameters;parameters.width=17;parameters.height=9;
    for(unsigned slot=0;slot<lanes.size();++slot) {
        auto& lane=lanes[slot];lane.Initialize(source.device.Get(),owner,slot);
        lane.PrepareBank(source.device.Get(),shapes,0);
        const auto snapshot=lane.banks[0].snapshots[1]->GetDesc();
        if(snapshot.Format!=DXGI_FORMAT_R32_FLOAT || (snapshot.Flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS))
            throw std::runtime_error("32-bit depth snapshot must use compatible bit-copy without a conversion UAV");
        lane.RecordInputs(source.device.Get(),segment,parameters,1,true,[](auto,auto){return reading;});
        ID3D12CommandList* lists[]={lane.commands.Get()};source.queue->ExecuteCommandLists(1,lists);lane.PublishInput(source.queue.Get());
        WaitFence(lane.ready.Get(),1,source.event,GetTickCount64()+30000);
        auto received=Open<ID3D12Resource>(host.device.Get(),owner.producer_pid,ResourceSuffix(lane.packet,L"depth").c_str());
        host.Verify(received.Get(),D3D12_RESOURCE_STATE_COMMON,0x3ec00000);
    }
    for(auto messages:{source_messages.Get(),host_messages.Get()})for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T bytes=0;Check(messages->GetMessage(i,nullptr,&bytes),"typeless depth message size");
        std::vector<BYTE> data(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());
        Check(messages->GetMessage(i,message,&bytes),"typeless depth message");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);
    }
    std::cout<<"{\"typelessDepthSnapshot\":true,\"lanes\":2,\"sourceFormat\":39,\"hostFormat\":41,\"bitExactDepth\":true,\"conversionDispatches\":0,\"gpuValidationErrors\":0}"<<std::endl;
}

inline void MipDepthSnapshotTest() {
    Gpu source,host;host.Submit();
    ComPtr<ID3D12InfoQueue> source_messages,host_messages;
    Check(source.device.As(&source_messages),"mip source debug messages");Check(host.device.As(&host_messages),"mip host debug messages");
    source_messages->ClearStoredMessages();host_messages->ClearStoredMessages();
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    shape.Width=2048;shape.Height=1024;shape.DepthOrArraySize=1;shape.MipLevels=12;shape.SampleDesc.Count=1;
    shape.Format=DXGI_FORMAT_R32_FLOAT;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto original=Texture(source.device.Get(),shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    auto output_shape=shape;output_shape.MipLevels=1;
    auto output=Texture(source.device.Get(),output_shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;heap.NumDescriptors=12;
    ComPtr<ID3D12DescriptorHeap> cpu_heap,gpu_heap;
    Check(source.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&cpu_heap)),"mip CPU views");
    heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    Check(source.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&gpu_heap)),"mip GPU views");
    const auto stride=source.device->GetDescriptorHandleIncrementSize(heap.Type);
    for(unsigned mip=0;mip<12;++mip) {
        auto cpu=cpu_heap->GetCPUDescriptorHandleForHeapStart(),visible=gpu_heap->GetCPUDescriptorHandleForHeapStart();cpu.ptr+=mip*stride;visible.ptr+=mip*stride;
        D3D12_UNORDERED_ACCESS_VIEW_DESC view{};view.Format=shape.Format;view.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;view.Texture2D.MipSlice=mip;
        source.device->CreateUnorderedAccessView(original.Get(),nullptr,&view,cpu);source.device->CopyDescriptorsSimple(1,visible,cpu,heap.Type);
    }
    Shared owner;owner.producer_pid=GetCurrentProcessId();ngx_source::LaneTransport lane;lane.Initialize(source.device.Get(),owner,0);
    std::array<D3D12_RESOURCE_DESC,4> shapes{};shapes[1]=shape;shapes[3]=output_shape;lane.PrepareBank(source.device.Get(),shapes,0);
    continuation::Segment segment;segment.inputs[1]=original;segment.inputs[3]=output;
    ngx_source::FrameParameters parameters;parameters.width=2048;parameters.height=1024;
    std::array<D3D12_RESOURCE_STATES,12> states;states.fill(D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    HostResourceBank receiver;ID3D12Resource* previous=nullptr;
    continuation::InitialState(original.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    for(unsigned frame=1;frame<=3;++frame) {
        if(frame>1)source.Begin();
        auto* bound_heap=gpu_heap.Get();source.list->SetDescriptorHeaps(1,&bound_heap);
        std::vector<continuation::ResourceState> changes;
        for(unsigned mip=0;mip<12;++mip) {
            auto cpu=cpu_heap->GetCPUDescriptorHandleForHeapStart();auto gpu=gpu_heap->GetGPUDescriptorHandleForHeapStart();cpu.ptr+=mip*stride;gpu.ptr+=mip*stride;
            twinmeleon::d3d12_replay_resource_parts::transition(source.list.Get(),original.Get(),mip,states[mip],D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            const float value=(frame*16+mip+1)/64.0f;const float values[]={value,value,value,value};
            source.list->ClearUnorderedAccessViewFloat(gpu,cpu,original.Get(),values,0,nullptr);
            states[mip]=mip%2?D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            twinmeleon::d3d12_replay_resource_parts::transition(source.list.Get(),original.Get(),mip,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,states[mip]);
            changes.push_back({original,mip,states[mip]});
        }
        source.Submit();continuation::CommitStates(changes);segment.evaluation=frame;
        lane.RecordInputs(source.device.Get(),segment,parameters,frame,true,[](auto resource,auto part){
            D3D12_RESOURCE_STATES state{};
            if(!continuation::ResolveSubmittedState(resource,part,&state))throw std::runtime_error("Mip state missing");return state;
        });
        ID3D12CommandList* lists[]={lane.commands.Get()};source.queue->ExecuteCommandLists(1,lists);lane.PublishInput(source.queue.Get());
        WaitFence(lane.ready.Get(),frame,source.event,GetTickCount64()+30000);
        receiver.Bind(host.device.Get(),owner.producer_pid,0,lane.packet,false,[&](auto desc,bool shared,auto state){return Texture(host.device.Get(),desc,shared,state);});
        if(receiver.private_inputs[1]->GetDesc().MipLevels!=12 || (previous && previous!=receiver.private_inputs[1].Get()))throw std::runtime_error("Mip shape or private resource reuse changed");
        previous=receiver.private_inputs[1].Get();host.Begin();receiver.CopyInputs(host.list.Get(),false);host.Submit();
        for(unsigned mip=0;mip<12;++mip) {
            const float value=(frame*16+mip+1)/64.0f;unsigned expected;memcpy(&expected,&value,sizeof(expected));
            host.Verify(previous,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,expected,mip);
            source.Verify(original.Get(),states[mip],expected,mip);
        }
        lane.pending.reset();
    }
    auto base_shape=shape;base_shape.MipLevels=1;
    auto base=Texture(source.device.Get(),base_shape,false,D3D12_RESOURCE_STATE_COMMON);
    source.Begin();ngx_resources::CopyBaseImage(source.list.Get(),original.Get(),states[0],base.Get(),D3D12_RESOURCE_STATE_COMMON);source.Submit();
    const float original_base=49/64.0f;unsigned original_bits;memcpy(&original_bits,&original_base,sizeof(original_bits));
    source.Verify(base.Get(),D3D12_RESOURCE_STATE_COMMON,original_bits);
    auto cpu=cpu_heap->GetCPUDescriptorHandleForHeapStart(),visible=gpu_heap->GetCPUDescriptorHandleForHeapStart();
    D3D12_UNORDERED_ACCESS_VIEW_DESC base_view{};base_view.Format=shape.Format;base_view.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
    source.device->CreateUnorderedAccessView(base.Get(),nullptr,&base_view,cpu);source.device->CopyDescriptorsSimple(1,visible,cpu,heap.Type);
    source.Begin();auto* bound_heap=gpu_heap.Get();source.list->SetDescriptorHeaps(1,&bound_heap);
    auto writable=Transition(base.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);source.list->ResourceBarrier(1,&writable);
    const float changed=0.125f,values[]={changed,changed,changed,changed};
    source.list->ClearUnorderedAccessViewFloat(gpu_heap->GetGPUDescriptorHandleForHeapStart(),cpu,base.Get(),values,0,nullptr);
    ngx_resources::CopyBaseImage(source.list.Get(),base.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,original.Get(),states[0]);source.Submit();
    for(unsigned mip=0;mip<12;++mip) {
        const float value=mip?(49+mip)/64.0f:changed;unsigned expected;memcpy(&expected,&value,sizeof(expected));
        source.Verify(original.Get(),states[mip],expected,mip);
    }
    continuation::ForgetResource(original.Get());
    for(auto* messages:{source_messages.Get(),host_messages.Get()})for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T bytes=0;Check(messages->GetMessage(i,nullptr,&bytes),"mip message length");std::vector<BYTE> data(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());
        Check(messages->GetMessage(i,message,&bytes),"mip message");if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);
    }
    std::cout<<"{\"mipDepthSnapshot\":true,\"mips\":12,\"frames\":3,\"mixedStatesRestored\":true,\"allMipPixelsExact\":true,\"privateReused\":true,\"baseImageRoundTrip\":true,\"otherMipsUntouched\":true,\"gpuValidationErrors\":0}"<<std::endl;
}
