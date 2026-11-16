#pragma once
#include "audience_pair.hpp"
#include "../../../src/discovery/d3d12_downstream_replay.hpp"
#include <deque>

namespace ngx_source {
// A GPU-only adapter from original-format downstream results to the existing
// floating-point audience transport. Its command memory follows its own fence;
// the earlier host-return completion cannot cover work submitted at this point.
struct PostEffectsAudience {
    struct Batch {
        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12GraphicsCommandList> commands;
        std::array<Kernel,2> kernels;
        std::array<ComPtr<ID3D12Resource>,2> normalized;
        twinmeleon::downstream_replay::final_frame frame;
        UINT64 serial=0;
    };
    ComPtr<ID3D12Fence> ready;
    std::deque<Batch> pending;
    std::vector<Batch> pool;
    UINT64 serial=0, last_frame=0;
    void Initialize(ID3D12Device* device) {
        if(!ready)Check(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&ready)),"Post-effects audience ready fence");
    }
    bool Publish(ID3D12Device* device,ID3D12CommandQueue* queue,AudiencePair& audience,
        const twinmeleon::downstream_replay::final_frame& frame,const DisplaySettings& settings,unsigned late_mask,unsigned wanted_mask) {
        ngx_cost::Scope cpu(ngx_cost::source_postfx_audience_cpu);
        late_mask&=wanted_mask&audience.frame_mask;
        const unsigned mask=frame.serial && frame.serial!=last_frame?wanted_mask&~late_mask:0u;
        if(!(mask|late_mask))return false;
        while(!pending.empty() && ready->GetCompletedValue()>=pending.front().serial) {
            pool.push_back(std::move(pending.front()));pending.pop_front();
        }
        Batch batch;
        if(!pool.empty()){batch=std::move(pool.back());pool.pop_back();}
        if(!batch.allocator) {
            Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&batch.allocator)),"Post-effects audience allocator");
            Check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,batch.allocator.Get(),nullptr,IID_PPV_ARGS(&batch.commands)),"Post-effects audience list");
            for(auto& kernel:batch.kernels)kernel.Init(device,color_copy_shader);
        } else {
            Check(batch.allocator->Reset(),"Post-effects audience allocator reset");
            Check(batch.commands->Reset(batch.allocator.Get(),nullptr),"Post-effects audience list reset");
        }
        auto output=mask?frame.surfaces[0].resource()->GetDesc():D3D12_RESOURCE_DESC{};output.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        // A swap-chain description only promises render-target writes. The
        // existing normalization kernel needs a private UAV destination.
        output.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        ID3D12Resource* images[2]{};
        for(unsigned side=0;side<2;++side) {
            if(!(mask&(1u<<side)))continue;
            const auto branch=twinmeleon::comparison_replay_side(settings.pair,side);
            if(!batch.normalized[side] || !input_probe::SameShape(batch.normalized[side]->GetDesc(),output))
                batch.normalized[side]=Texture(device,output,false,D3D12_RESOURCE_STATE_COMMON);
            const auto shape=frame.surfaces[branch].resource()->GetDesc();
            const D3D12_RESOURCE_BARRIER before[]={
                Transition(frame.surfaces[branch].resource().Get(),frame.surfaces[branch].state(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                Transition(batch.normalized[side].Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS)};
            batch.commands->ResourceBarrier(2,before);
            batch.kernels[side].Draw(device,batch.commands.Get(),frame.surfaces[branch].resource().Get(),shape.Format,batch.normalized[side].Get(),
                static_cast<unsigned>(shape.Width),shape.Height,static_cast<unsigned>(output.Width),output.Height);
            const D3D12_RESOURCE_BARRIER after[]={
                Transition(frame.surfaces[branch].resource().Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,frame.surfaces[branch].state()),
                Transition(batch.normalized[side].Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON)};
            batch.commands->ResourceBarrier(2,after);images[side]=batch.normalized[side].Get();
        }
        const auto next=++serial;
        audience.Copy(queue,batch.commands.Get(),images[0],images[1],next,settings,0,{0,0},{frame.source,frame.source},mask);
        // Even a fully late pair needs a signal after those copies on this queue.
        audience.written=next;audience.pair.serial=next;
        audience.pair.available_mask=mask|late_mask;
        audience.pair.game_post_effects_mask=mask&twinmeleon::comparison_replay_mask(settings.pair,frame.replayed_mask);
        Check(batch.commands->Close(),"Post-effects audience close");
        ID3D12CommandList* lists[]={batch.commands.Get()};queue->ExecuteCommandLists(1,lists);
        Check(queue->Signal(ready.Get(),next),"Post-effects audience signal");
        batch.frame=frame;batch.serial=next;pending.push_back(std::move(batch));if(mask)last_frame=frame.serial;
        return true;
    }
};
}
