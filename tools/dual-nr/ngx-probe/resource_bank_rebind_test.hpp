#pragma once
#include "continuation.hpp"
#include "lane_transport.hpp"
#include "host_resource_bank.hpp"

// Two real D3D12 devices exchange named shared resources. A nullable depth
// resource appears/disappears while color, output, events and fences survive.
inline void ResourceBankRebindTest() {
    Gpu source,host;host.Submit();Shared owner;owner.producer_pid=GetCurrentProcessId();owner.staged_transport=1;
    ngx_source::LaneTransport lane;lane.Initialize(source.device.Get(),owner,0);
    const auto original_epoch=lane.epoch;const auto ready=lane.ready.Get(),consumed=lane.consumed.Get();
    const auto input=lane.input,ack=lane.ack;
    std::array<D3D12_RESOURCE_DESC,4> shapes{};
    auto& color=shapes[0];color.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;color.Width=color.Height=8;
    color.DepthOrArraySize=color.MipLevels=color.SampleDesc.Count=1;color.Format=DXGI_FORMAT_R32_UINT;
    color.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    shapes[3]=color;shapes[3].Flags|=D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
    lane.PrepareBank(source.device.Get(),shapes,1);
    HostResourceBank receiver;
    ID3D12Resource* retained_color=nullptr,*retained_output=nullptr;
    for(unsigned sequence=1;sequence<=4;++sequence) {
        if(sequence>1) {
            if(sequence==2 || sequence==4){shapes[1]=color;shapes[1].Format=DXGI_FORMAT_R32_FLOAT;}
            else shapes[1]={};
            if(sequence==4)shapes[0].Width=16;
            lane.RebindBank(source.device.Get(),shapes,1);
            source.Begin();
        }
        auto stamped=Texture(source.device.Get(),shapes[0],false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        source.Stamp(stamped.Get(),0,sequence);
        auto change=Transition(stamped.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
        source.list->ResourceBarrier(1,&change);
        change=Transition(lane.banks[1].snapshots[0].Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
        source.list->ResourceBarrier(1,&change);source.list->CopyResource(lane.banks[1].snapshots[0].Get(),stamped.Get());
        change=Transition(lane.banks[1].snapshots[0].Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
        source.list->ResourceBarrier(1,&change);source.Submit();
        Shared packet;static_cast<InputPacket&>(packet)=lane.packet;packet.input_stage=1;
        packet.input_generation=lane.banks[1].generation;packet.output=shapes[3];
        for(unsigned i=0;i<3;++i)if(lane.banks[1].snapshots[i])packet.inputs[i]=lane.banks[1].snapshots[i]->GetDesc();
        if(!receiver.Bind(host.device.Get(),owner.producer_pid,0,packet,false,[&](auto desc,bool shared,auto state){return Texture(host.device.Get(),desc,shared,state);}))
            throw std::runtime_error("Resource bank did not import the next generation");
        if(sequence==1){
            retained_color=receiver.private_inputs[0].Get();retained_output=receiver.output.Get();receiver.copied[0]=true;
            D3D12_HEAP_PROPERTIES shared_heap{},private_heap{};D3D12_HEAP_FLAGS shared_flags{},private_flags{};
            Check(receiver.inputs[0]->GetHeapProperties(&shared_heap,&shared_flags),"shared input heap properties");
            Check(retained_color->GetHeapProperties(&private_heap,&private_flags),"private input heap properties");
            // Record the queried contract for the direct-input investigation;
            // do not freeze today's allocation flags as a future test oracle.
            std::cout<<"{\"directInputContract\":true,\"sharedResourceFlags\":"<<receiver.inputs[0]->GetDesc().Flags
                <<",\"privateResourceFlags\":"<<retained_color->GetDesc().Flags
                <<",\"sharedHeapFlags\":"<<shared_flags<<",\"privateHeapFlags\":"<<private_flags<<"}"<<std::endl;
        }
        else if(sequence<4 && (receiver.private_inputs[0].Get()!=retained_color || !receiver.copied[0]))
            throw std::runtime_error("Unchanged private color or its GPU state was discarded");
        if(sequence==4 && (receiver.private_inputs[0].Get()==retained_color || receiver.copied[0]))
            throw std::runtime_error("Changed color shape did not get a fresh private texture/state");
        if(receiver.output.Get()!=retained_output)throw std::runtime_error("Depth changes replaced unchanged plugin output");
        if(bool(receiver.private_inputs[1])!=(sequence==2 || sequence==4))throw std::runtime_error("Nullable depth was not rebound");
        if(lane.epoch!=original_epoch || lane.ready.Get()!=ready || lane.consumed.Get()!=consumed || lane.input!=input || lane.ack!=ack)
            throw std::runtime_error("Resource rebinding replaced lane lifecycle or synchronization");
        auto returned=Open<ID3D12Resource>(source.device.Get(),owner.producer_pid,LaneSuffix(0,ResourceSuffix(packet,L"output-resource").c_str()).c_str());
        if(!input_probe::SameShape(returned->GetDesc(),shapes[3]))throw std::runtime_error("Returned generation has the wrong output");
        host.Verify(receiver.inputs[0].Get(),D3D12_RESOURCE_STATE_COMMON,sequence);
    }
    std::cout<<"{\"resourceBankRebind\":true,\"generations\":4,\"nullableDepth\":true,\"freshPixels\":true,\"unchangedPrivateObjectsPreserved\":true,\"laneSynchronizationPreserved\":true}"<<std::endl;
}

inline void InputBatchTest() {
    Gpu source,host;host.Submit();Shared owner;owner.producer_pid=GetCurrentProcessId();owner.staged_transport=1;
    std::array<ngx_source::LaneTransport,2> lanes;
    std::array<D3D12_RESOURCE_DESC,4> shapes{};auto& shape=shapes[0];
    shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;shape.Width=shape.Height=8;
    shape.DepthOrArraySize=shape.MipLevels=shape.SampleDesc.Count=1;shape.Format=DXGI_FORMAT_R32_UINT;
    shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;shapes[3]=shape;
    auto color=Texture(source.device.Get(),shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    source.Stamp(color.Get(),0,77);source.Submit();
    continuation::Segment segment;segment.inputs[0]=color;segment.inputs[3]=color;segment.evaluation=42;
    ngx_source::FrameParameters parameters;parameters.width=parameters.height=8;parameters.input_stage=present_stage;
    std::array<ID3D12CommandList*,2> recorded{};
    for(unsigned i=0;i<lanes.size();++i) {
        auto& lane=lanes[i];lane.Initialize(source.device.Get(),owner,i);lane.PrepareBank(source.device.Get(),shapes,present_stage);
        lane.RecordInputs(source.device.Get(),segment,parameters,1,false,[](auto,auto){return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;});
        if(lane.ready->GetCompletedValue()!=0 || lane.submitted)throw std::runtime_error("Recorded input was published before the batch submission");
        recorded[i]=lane.commands.Get();
    }
    source.queue->ExecuteCommandLists(static_cast<UINT>(recorded.size()),recorded.data());
    for(unsigned i=0;i<lanes.size();++i) {
        auto& lane=lanes[i];lane.PublishInput(source.queue.Get());
        WaitFence(lane.ready.Get(),1,source.event,GetTickCount64()+30000);
        if(lane.packet.sequence!=1 || lane.packet.source_sequence!=42 || !lane.submitted)
            throw std::runtime_error("Input batch lost its per-lane frame identity");
        lane.parameter_buffer.Read(lane.packet);
        auto received=Open<ID3D12Resource>(host.device.Get(),owner.producer_pid,ResourceSuffix(lane.packet,L"color").c_str());
        host.Verify(received.Get(),D3D12_RESOURCE_STATE_COMMON,77);
    }
    std::cout<<"{\"inputBatch\":true,\"lanes\":2,\"submissions\":1,\"readinessAfterSubmit\":true,\"sameFramePixels\":true,\"privateParametersAndFences\":true}"<<std::endl;
}
