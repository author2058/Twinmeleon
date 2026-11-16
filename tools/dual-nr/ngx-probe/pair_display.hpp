#pragma once
#include "../../../src/core/frame_pair.hpp"
#include "../../../src/core/comparison_selection.hpp"
#include "../../../src/compositor/d3d12_boundary_compositor.hpp"
#include <atomic>
#include <mutex>

namespace ngx_source {
struct DisplaySettings { unsigned pair=0,mode=2; float wipe=0.5F; bool divider=true; float crop=0.5F; twinmeleon::layout_animation_frame animation{}; };
inline unsigned ComparisonAfterSelection(unsigned current,size_t previous_count,size_t selected_count,unsigned single_slot) {
    if(selected_count==1)return single_slot+1;
    // A newly completed dual selection compares the two plugins. Reapplying
    // an existing dual selection must retain the user's native comparison.
    return selected_count==2 && previous_count!=2?0:current;
}
inline const DisplaySettings& ComparisonLabelDisplay(const DisplaySettings& requested,const DisplaySettings* completed,
    unsigned target_pair,bool changing) {
    // Startup labels describe the target selection. A prior frame may still
    // belong to the outgoing lane even after its host has stopped.
    return completed && !changing && completed->pair==target_pair?*completed:requested;
}
// Keep the existing private 0/1/2 encoding; new layouts use the product values.
inline constexpr twinmeleon::display_mode DisplayMode(unsigned mode) {
    return mode==2 ? twinmeleon::display_mode::wipe : static_cast<twinmeleon::display_mode>(mode);
}
inline constexpr unsigned PrivateMode(twinmeleon::display_mode mode) {
    return mode==twinmeleon::display_mode::wipe ? 2 : static_cast<unsigned>(mode);
}
inline std::mutex display_mutex;
inline DisplaySettings display;
inline std::atomic<unsigned> pair_frame{};
inline twinmeleon::texture_ref TextureRef(ID3D12Resource* resource) {
    const auto desc=resource->GetDesc();
    return {reinterpret_cast<uint64_t>(resource),static_cast<unsigned>(desc.Width),desc.Height,static_cast<unsigned>(desc.Format),twinmeleon::graphics_api::d3d12};
}
inline twinmeleon::d3d12_boundary_command_api CommandApi() {
    twinmeleon::d3d12_boundary_command_api commands;
    commands.resource_barrier=[](ID3D12GraphicsCommandList* c,UINT n,const D3D12_RESOURCE_BARRIER* v){c->ResourceBarrier(n,v);};
    commands.set_pipeline_state=[](ID3D12GraphicsCommandList* c,ID3D12PipelineState* v){c->SetPipelineState(v);};
    commands.set_descriptor_heaps=[](ID3D12GraphicsCommandList* c,UINT n,ID3D12DescriptorHeap*const* v){c->SetDescriptorHeaps(n,v);};
    commands.set_compute_root_signature=[](ID3D12GraphicsCommandList* c,ID3D12RootSignature* v){c->SetComputeRootSignature(v);};
    commands.set_compute_root_descriptor_table=[](ID3D12GraphicsCommandList* c,UINT n,D3D12_GPU_DESCRIPTOR_HANDLE v){c->SetComputeRootDescriptorTable(n,v);};
    commands.set_compute_root_constants=[](ID3D12GraphicsCommandList* c,UINT n,UINT count,const void* v,UINT offset){c->SetComputeRoot32BitConstants(n,count,v,offset);};
    commands.dispatch=[](ID3D12GraphicsCommandList* c,UINT x,UINT y,UINT z){c->Dispatch(x,y,z);};
    return commands;
}
}
