#pragma once
#include "host_contract.hpp"
#include "resource_transport.hpp"
#include "pixel_pair_diagnostic.hpp"
#include "gpu_cost_probe.hpp"
#include "audience_fg_contract.hpp"
#include "../../../src/discovery/d3d12_downstream_replay.hpp"
#include "../../../src/discovery/d3d12_replay_resource_parts.hpp"
#include <optional>
#include <vector>

namespace ngx_source {
using namespace ngx_host;
inline ngx_parameters::FeatureLifetimes feature_lifetimes;
inline void ValidateSnapshotInput(const D3D12_RESOURCE_DESC& desc,unsigned slot,unsigned stage) {
    if(desc.Dimension==D3D12_RESOURCE_DIMENSION_UNKNOWN)return;
    const bool converted_depth=slot==1 && desc.Format!=DXGI_FORMAT_R32_FLOAT && desc.Format!=DXGI_FORMAT_R32_TYPELESS;
    if(desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.MipLevels && (!converted_depth || desc.MipLevels==1) && desc.DepthOrArraySize==1 && desc.SampleDesc.Count==1)return;
    const char* roles[]={"color","depth","motion"};
    throw HostFailure("Source snapshot requires non-MSAA Texture2D inputs without arrays; converted depth requires one mip; role="+std::string(roles[slot])+
        ", stage="+std::to_string(stage)+", dimension="+std::to_string(desc.Dimension)+", width="+std::to_string(desc.Width)+
        ", height="+std::to_string(desc.Height)+", format="+std::to_string(desc.Format)+", mips="+std::to_string(desc.MipLevels)+
        ", array="+std::to_string(desc.DepthOrArraySize)+", samples="+std::to_string(desc.SampleDesc.Count));
}
struct FrameParameters {
    std::shared_ptr<const ngx_parameters::FeatureLease> feature_lease;
    std::optional<twmn_audience_fg::CommonConstants> audience_constants;
    std::uint64_t audience_constants_serial=0;
    ngx_parameters::Frame frame;
    unsigned width=0,height=0,input_stage=0;
    unsigned long long scene_frame=0;
    unsigned continued_present=0;
    DXGI_FORMAT depth_read_format=DXGI_FORMAT_UNKNOWN;
    std::vector<ComPtr<ID3D12Resource>> resources;
    std::vector<ComPtr<ID3D12Resource>> observations;
    twinmeleon::downstream_replay::boundary_frame independent_scene;
    bool independent_bootstrap=false;
    bool independent_layout=false;
    bool source_effects=false;
};

// One lane owns its in-flight snapshot, parameter mapping and acknowledgements.
// The game device, source observations and final compositor remain shared.
struct LaneTransport {
    HANDLE input=nullptr,output_event=nullptr,closing=nullptr,ack=nullptr,registered=nullptr,process=nullptr;
    HANDLE ui_request=nullptr,ui_ready=nullptr,ui_consumed=nullptr,failed_event=nullptr;
    HANDLE present_request=nullptr,present_ready=nullptr;
    std::vector<HANDLE> handles;
    ComPtr<ID3D12Resource> output;
    ComPtr<ID3D12Fence> host_done,ready,consumed;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> commands;
    Kernel depth;
    ngx_cost::GpuSpan input_cost;
    struct Bank {
        std::array<ComPtr<ID3D12Resource>,3> snapshots;
        std::array<HANDLE,3> handles{};
        std::array<unsigned,3> subresources{};
        ComPtr<ID3D12Resource> returned;
        unsigned generation=1;
        bool initialized=false;
    };
    std::array<Bank,3> banks;
    std::optional<FrameParameters> pending;
    Shared packet;
    ParameterBuffer parameter_buffer;
    ngx_resources::Source additional;
    bool bootstrap=false,output_received=false,submitted=false;
    unsigned epoch=1;

    ~LaneTransport() {
        for(auto& bank:banks)for(auto handle:bank.handles)if(handle)CloseHandle(handle);
        for(auto handle:handles)if(handle)CloseHandle(handle);
        for(auto handle:{input,output_event,closing,ack,registered,process,ui_request,ui_ready,ui_consumed,present_request,present_ready,failed_event})if(handle)CloseHandle(handle);
    }
    void Initialize(ID3D12Device* device,Shared& owner,unsigned index) {
        epoch=owner.lanes[index].epoch;
        packet.producer_pid=owner.producer_pid;packet.generation=owner.generation;
        packet.input_lane=index;packet.input_epoch=epoch;packet.staged_transport=owner.staged_transport;
        additional.scope=InputScope(packet);
        auto event=[&](const wchar_t* name){return Event(owner.producer_pid,LaneSuffix(index,name,epoch).c_str(),true);};
        input=event(L"input");output_event=event(L"output");closing=event(L"closing");ack=event(L"ack");registered=event(L"registered");
        failed_event=event(L"failed");
        if(owner.native_ui){ui_request=event(L"ui-request");ui_ready=event(L"ui-ready");ui_consumed=event(L"ui-consumed");present_request=event(L"present-request");present_ready=event(L"present-ready");}
        Check(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&ready)),"lane ready fence");
        Check(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&consumed)),"lane consumed fence");
        handles.push_back(Share(device,ready.Get(),owner.producer_pid,LaneSuffix(index,L"ready-fence",epoch).c_str()));
        handles.push_back(Share(device,consumed.Get(),owner.producer_pid,LaneSuffix(index,L"consumed-fence",epoch).c_str()));
        Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"lane snapshot allocator");
        Check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&commands)),"lane snapshot list");
        depth.Init(device,depth_copy_shader);
    }
    void PrepareBank(ID3D12Device* device,const std::array<D3D12_RESOURCE_DESC,4>& shapes,unsigned stage) {
        auto& bank=banks.at(stage);if(bank.initialized)return;
        for(unsigned i=0;i<3;++i)ValidateSnapshotInput(shapes[i],i,stage);
        auto names=packet;names.input_stage=stage;names.input_generation=bank.generation;
        const wchar_t* parts[]={L"color",L"depth",L"motion"};
        for(unsigned i=0;i<3;++i) {
            auto desc=shapes[i];if(desc.Dimension==D3D12_RESOURCE_DIMENSION_UNKNOWN)continue;
            D3D12_FEATURE_DATA_FORMAT_INFO format{desc.Format};
            Check(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_INFO,&format,sizeof(format)),"snapshot format planes");
            bank.subresources[i]=desc.MipLevels*format.PlaneCount;
            desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
            if(i==1 && !stage && desc.Format!=DXGI_FORMAT_R32_FLOAT && desc.Format!=DXGI_FORMAT_R32_TYPELESS && desc.Format!=DXGI_FORMAT_R32G8X24_TYPELESS && desc.Format!=DXGI_FORMAT_R24G8_TYPELESS)
                throw HostFailure("NGX source depth conversion is not implemented for format="+
                    std::to_string(static_cast<unsigned>(shapes[i].Format))+", width="+std::to_string(shapes[i].Width)+
                    ", height="+std::to_string(shapes[i].Height)+", flags="+std::to_string(static_cast<unsigned>(shapes[i].Flags)));
            if(i==1 && desc.Format!=DXGI_FORMAT_R32_FLOAT) {
                // R32 typeless depth has the same bits as the host's float view.
                // Only packed depth/stencil inputs need a conversion dispatch.
                if(desc.Format!=DXGI_FORMAT_R32_TYPELESS)desc.Flags|=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                desc.Format=DXGI_FORMAT_R32_FLOAT;
            }
            if(!bank.snapshots[i] || !input_probe::SameShape(bank.snapshots[i]->GetDesc(),desc))
                bank.snapshots[i]=Texture(device,desc,true,D3D12_RESOURCE_STATE_COMMON);
            bank.handles[i]=Share(device,bank.snapshots[i].Get(),packet.producer_pid,ResourceSuffix(names,parts[i]).c_str());
        }
        bank.initialized=true;
    }
    void RebindBank(ID3D12Device* device,const std::array<D3D12_RESOURCE_DESC,4>& shapes,unsigned stage) {
        auto& bank=banks.at(stage);
        if(pending && pending->input_stage==stage)throw std::logic_error("Cannot replace lane resources with that stage in flight");
        for(auto& handle:bank.handles){if(handle)CloseHandle(handle);handle=nullptr;}
        for(unsigned i=0;i<3;++i)if(shapes[i].Dimension==D3D12_RESOURCE_DIMENSION_UNKNOWN)bank.snapshots[i].Reset();
        bank.returned.Reset();++bank.generation;bank.initialized=false;
        PrepareBank(device,shapes,stage);
    }
    template<class State> void RecordInputs(ID3D12Device* device,const continuation::Segment& segment,
                                      const FrameParameters& parameters,unsigned sequence,bool warming,State state,ngx_pixels::Probe* pixels=nullptr,unsigned lane=0,ID3D12CommandQueue* cost_queue=nullptr) {
        if(pending)throw std::runtime_error("Lane snapshot is still in flight");
        pending=parameters;pending->frame.lifetimes=feature_lifetimes.Snapshot();bootstrap=warming;output_received=false;
        packet.input_stage=parameters.input_stage;packet.input_generation=banks[packet.input_stage].generation;
        packet.output=segment.inputs[3]->GetDesc();packet.output.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
        packet.sequence=sequence;packet.source_sequence=segment.evaluation;packet.input_width=parameters.width;packet.input_height=parameters.height;
        packet.diagnostic_pixels=ngx_pixels::Selected(segment.evaluation) && !warming && parameters.input_stage==ngx_stage;
        auto& snapshots=banks[packet.input_stage].snapshots;packet.inputs={};
        if(submitted){Check(allocator->Reset(),"lane snapshot allocator reset");Check(commands->Reset(allocator.Get(),nullptr),"lane snapshot list reset");}
        // The caller has already waited for this allocator's ready fence.
        // Reuse diagnostic queries without adding a GPU completion wait.
        if(cost_queue){input_cost.Read(ngx_cost::source_input_gpu,ngx_cost::source_input_queue_lag);input_cost.Begin(device,cost_queue,commands.Get());}
        for(unsigned i=0;i<3;++i) {
            if(!segment.inputs[i])continue;
            packet.inputs[i]=snapshots[i]->GetDesc();
            auto original=segment.inputs[i].Get();const auto desc=original->GetDesc();
            if(i==1 && desc.Format!=DXGI_FORMAT_R32_FLOAT && desc.Format!=DXGI_FORMAT_R32_TYPELESS) {
                const auto before=state(original,0);
                const auto writes=D3D12_RESOURCE_STATE_RENDER_TARGET|D3D12_RESOURCE_STATE_UNORDERED_ACCESS|D3D12_RESOURCE_STATE_DEPTH_WRITE|D3D12_RESOURCE_STATE_COPY_DEST;
                const auto reading=(before&writes)?D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE:static_cast<D3D12_RESOURCE_STATES>(before|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                ngx_resources::Change(commands.Get(),original,before,reading);
                ngx_resources::Change(commands.Get(),snapshots[i].Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                const auto format=parameters.depth_read_format!=DXGI_FORMAT_UNKNOWN?parameters.depth_read_format:
                    desc.Format==DXGI_FORMAT_R24G8_TYPELESS?DXGI_FORMAT_R24_UNORM_X8_TYPELESS:DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
                depth.Draw(device,commands.Get(),original,format,snapshots[i].Get(),static_cast<unsigned>(desc.Width),desc.Height,static_cast<unsigned>(desc.Width),desc.Height);
                ngx_resources::Change(commands.Get(),snapshots[i].Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON);
                ngx_resources::Change(commands.Get(),original,reading,before);
            } else if(banks[packet.input_stage].subresources[i]>1) {
                // Preserve every mip and its own state; no per-frame scratch allocation.
                for(unsigned part=0;part<banks[packet.input_stage].subresources[i];++part) {
                    const auto before=state(original,part);
                    twinmeleon::d3d12_replay_resource_parts::transition(commands.Get(),original,part,before,D3D12_RESOURCE_STATE_COPY_SOURCE);
                    D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=original;to.pResource=snapshots[i].Get();
                    from.Type=to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;from.SubresourceIndex=to.SubresourceIndex=part;
                    commands->CopyTextureRegion(&to,0,0,0,&from,nullptr);
                    twinmeleon::d3d12_replay_resource_parts::transition(commands.Get(),original,part,D3D12_RESOURCE_STATE_COPY_SOURCE,before);
                }
            } else {
                const auto before=state(original,0);
                ngx_resources::Change(commands.Get(),original,before,D3D12_RESOURCE_STATE_COPY_SOURCE);
                commands->CopyResource(snapshots[i].Get(),original);
                ngx_resources::Change(commands.Get(),original,D3D12_RESOURCE_STATE_COPY_SOURCE,before);
            }
        }
        if(pixels && !warming)for(unsigned i=0;i<3;++i) {
            const char* roles[]={"input_color","input_depth","input_motion"};
            pixels->Record(device,commands.Get(),segment.inputs[i].Get(),segment.inputs[i]?state(segment.inputs[i].Get(),0):D3D12_RESOURCE_STATE_COMMON,snapshots[i].Get(),D3D12_RESOURCE_STATE_COMMON,lane,roles[i]);
        }
        additional.CopyInputs(device,commands.Get(),packet.producer_pid,pending->resources,pending->frame,[&](auto resource){return state(resource,0);},pending->observations);
        // Finite pixel diagnostics verify the standard NGX exposure input too.
        // The normal transport already supplies this resource; no extra copy
        // or readback is requested without the explicit pixel probe.
        if(pixels && pixels->Active() && !warming)for(const auto& wire:pending->frame.evaluation.values) {
            if(wire.value.name!="ExposureTexture" || wire.binding<=4 || wire.binding==ngx_parameters::scratch_binding)continue;
            auto resource=pending->resources.at(static_cast<size_t>(wire.binding-5)).Get();
            const auto& supplied=additional.entries.at({resource,false});
            pixels->Record(device,commands.Get(),resource,state(resource,0),supplied.snapshot.Get(),D3D12_RESOURCE_STATE_COMMON,lane,"input_exposure");
        }
        if(cost_queue)input_cost.End(commands.Get());
        Check(commands->Close(),"lane snapshot close");
    }
    // The caller submits all recorded lanes before publishing any of them.
    // Each lane keeps its own readiness value, parameters and acknowledgement.
    void PublishInput(ID3D12CommandQueue* queue) {
        submitted=true;
        Check(queue->Signal(ready.Get(),packet.sequence),"lane snapshot ready signal");
        parameter_buffer.Publish(packet,pending->frame);
    }
};
}
