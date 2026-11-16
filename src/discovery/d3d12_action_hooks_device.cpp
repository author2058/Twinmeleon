#include "d3d12_action_hook_state.hpp"

#include "d3d12_downstream_replay.hpp"
#include "d3d12_shader_usage.hpp"
#include "d3d12_descriptor_copy_observation.hpp"
#include "d3d12_descriptor_view_observation.hpp"
#include "d3d12_descriptor_heap_diagnostics.hpp"
namespace twinmeleon
{
using Microsoft::WRL::ComPtr;

namespace {
void observed_view(const descriptor_view_observation& observation,ID3D12Device* device,
    D3D12_CPU_DESCRIPTOR_HANDLE destination,ID3D12Resource* resource,ID3D12Resource* counter,const void* description) {
    observation.finish(destination.ptr,[&] {
        downstream_replay::view(device,destination,observation.kind,resource,counter,description);
    },[&](std::uintptr_t handle) {
        const D3D12_CPU_DESCRIPTOR_HANDLE actual{handle};
        const auto type=observation.kind==4?D3D12_DESCRIPTOR_HEAP_TYPE_RTV:
            observation.kind==5?D3D12_DESCRIPTOR_HEAP_TYPE_DSV:D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        downstream_replay::copy_views(device,1,&destination,nullptr,1,&actual,nullptr,type);
    });
}
}

HRESULT STDMETHODCALLTYPE hook_create_graphics_pipeline_state(
    ID3D12Device *device,
    const D3D12_GRAPHICS_PIPELINE_STATE_DESC *description,
    REFIID iid,
    void **pipeline_state)
{
    const HRESULT result = original_create_graphics_pipeline_state(
        device, description, iid, pipeline_state);
    if (!suppress_device_observation && SUCCEEDED(result) && description != nullptr &&
        pipeline_state != nullptr && *pipeline_state != nullptr)
    {
        ComPtr<ID3D12PipelineState> pipeline;
        if (SUCCEEDED(static_cast<IUnknown *>(*pipeline_state)->QueryInterface(IID_PPV_ARGS(&pipeline))))
        {
            if (downstream_replay::enabled()) d3d12_shader_usage::Created(pipeline.Get(),*description);
            if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
                recorder != nullptr)
            {
                recorder->observe_graphics_pipeline_created(pipeline.Get(), *description);
            }
        }
    }
    return result;
}

HRESULT STDMETHODCALLTYPE hook_create_compute_pipeline_state(
    ID3D12Device *device,
    const D3D12_COMPUTE_PIPELINE_STATE_DESC *description,
    REFIID iid,
    void **pipeline_state)
{
    const HRESULT result = original_create_compute_pipeline_state(
        device, description, iid, pipeline_state);
    if (!suppress_device_observation && SUCCEEDED(result) && description != nullptr &&
        pipeline_state != nullptr && *pipeline_state != nullptr)
    {
        ComPtr<ID3D12PipelineState> pipeline;
        if (SUCCEEDED(static_cast<IUnknown *>(*pipeline_state)->QueryInterface(IID_PPV_ARGS(&pipeline))))
        {
            if (downstream_replay::enabled()) d3d12_shader_usage::Created(pipeline.Get(),*description);
            if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
                recorder != nullptr)
            {
                recorder->observe_compute_pipeline_created(pipeline.Get(), *description);
            }
        }
    }
    return result;
}

HRESULT STDMETHODCALLTYPE hook_create_descriptor_heap(
    ID3D12Device *device,
    const D3D12_DESCRIPTOR_HEAP_DESC *description,
    REFIID iid,
    void **descriptor_heap)
{
    const HRESULT result = original_create_descriptor_heap(device, description, iid, descriptor_heap);
    if (!suppress_device_observation && SUCCEEDED(result) && descriptor_heap != nullptr &&
        *descriptor_heap != nullptr)
    {
        ComPtr<ID3D12DescriptorHeap> heap;
        if (SUCCEEDED(static_cast<IUnknown *>(*descriptor_heap)->QueryInterface(IID_PPV_ARGS(&heap))))
        {
            descriptor_heap_diagnostics::observe(device,heap.Get());
            downstream_replay::descriptor_heap(heap.Get());
            if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
                recorder != nullptr)
            {
                recorder->observe_descriptor_heap_created(device, heap.Get());
            }
        }
    }
    return result;
}

HRESULT STDMETHODCALLTYPE hook_create_root_signature(
    ID3D12Device *device,
    UINT node_mask,
    const void *serialized_blob,
    SIZE_T blob_length,
    REFIID iid,
    void **root_signature)
{
    const HRESULT result = original_create_root_signature(
        device, node_mask, serialized_blob, blob_length, iid, root_signature);
    if (!suppress_device_observation && SUCCEEDED(result) && root_signature != nullptr &&
        *root_signature != nullptr)
    {
        ComPtr<ID3D12RootSignature> signature;
        if (SUCCEEDED(static_cast<IUnknown *>(*root_signature)->QueryInterface(IID_PPV_ARGS(&signature))))
        {
            if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
                recorder != nullptr)
            {
                recorder->observe_root_signature_created(signature.Get(), serialized_blob, blob_length);
            }
        }
    }
    return result;
}

void STDMETHODCALLTYPE hook_create_constant_buffer_view(
    ID3D12Device *device,
    const D3D12_CONSTANT_BUFFER_VIEW_DESC *description,
    D3D12_CPU_DESCRIPTOR_HANDLE destination)
{
    descriptor_view_observation observation(1);
    original_create_constant_buffer_view(device, description, destination);
    observed_view(observation,device,destination,nullptr,nullptr,description);
    if (!suppress_device_observation)
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr && recorder->needs_descriptor_observation())
    {
        recorder->observe_constant_buffer_view_created(description, destination);
    }
}

void STDMETHODCALLTYPE hook_create_shader_resource_view(
    ID3D12Device *device,
    ID3D12Resource *resource,
    const D3D12_SHADER_RESOURCE_VIEW_DESC *description,
    D3D12_CPU_DESCRIPTOR_HANDLE destination)
{
    descriptor_view_observation observation(2);
    original_create_shader_resource_view(device, resource, description, destination);
    observed_view(observation,device,destination,resource,nullptr,description);
    if (!suppress_device_observation)
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr && recorder->needs_descriptor_observation())
    {
        recorder->observe_shader_resource_view_created(resource, description, destination);
    }
}

void STDMETHODCALLTYPE hook_create_unordered_access_view(
    ID3D12Device *device,
    ID3D12Resource *resource,
    ID3D12Resource *counter_resource,
    const D3D12_UNORDERED_ACCESS_VIEW_DESC *description,
    D3D12_CPU_DESCRIPTOR_HANDLE destination)
{
    descriptor_view_observation observation(3);
    original_create_unordered_access_view(
        device, resource, counter_resource, description, destination);
    observed_view(observation,device,destination,resource,counter_resource,description);
    if (!suppress_device_observation)
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr && recorder->needs_descriptor_observation())
    {
        recorder->observe_unordered_access_view_created(
            resource, counter_resource, description, destination);
    }
}

void STDMETHODCALLTYPE hook_create_render_target_view(
    ID3D12Device *device,
    ID3D12Resource *resource,
    const D3D12_RENDER_TARGET_VIEW_DESC *description,
    D3D12_CPU_DESCRIPTOR_HANDLE destination)
{
    descriptor_view_observation observation(4);
    original_create_render_target_view(device, resource, description, destination);
    observed_view(observation,device,destination,resource,nullptr,description);
    if (!suppress_device_observation)
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr && recorder->needs_render_target_descriptor_observation())
    {
        recorder->observe_render_target_view_created(resource, description, destination);
    }
}

void STDMETHODCALLTYPE hook_create_depth_stencil_view(
    ID3D12Device *device,
    ID3D12Resource *resource,
    const D3D12_DEPTH_STENCIL_VIEW_DESC *description,
    D3D12_CPU_DESCRIPTOR_HANDLE destination)
{
    descriptor_view_observation observation(5);
    original_create_depth_stencil_view(device, resource, description, destination);
    observed_view(observation,device,destination,resource,nullptr,description);
    if (!suppress_device_observation)
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr && recorder->needs_render_target_descriptor_observation())
    {
        recorder->observe_depth_stencil_view_created(resource, description, destination);
    }
}

void STDMETHODCALLTYPE hook_copy_descriptors(
    ID3D12Device *device,
    UINT destination_range_count,
    const D3D12_CPU_DESCRIPTOR_HANDLE *destination_range_starts,
    const UINT *destination_range_sizes,
    UINT source_range_count,
    const D3D12_CPU_DESCRIPTOR_HANDLE *source_range_starts,
    const UINT *source_range_sizes,
    D3D12_DESCRIPTOR_HEAP_TYPE type)
{
    descriptor_copy_observation observation;
    original_copy_descriptors(
        device, destination_range_count, destination_range_starts, destination_range_sizes,
        source_range_count, source_range_starts, source_range_sizes, type);
    if(!observation.native_observed)downstream_replay::copy_views(device, destination_range_count, destination_range_starts, destination_range_sizes,
        source_range_count, source_range_starts, source_range_sizes, type);
    if (!suppress_device_observation)
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr && recorder->needs_descriptor_observation())
    {
        recorder->observe_descriptors_copied(
            device, destination_range_count, destination_range_starts, destination_range_sizes,
            source_range_count, source_range_starts, source_range_sizes, type);
    }
}

void STDMETHODCALLTYPE hook_copy_descriptors_simple(
    ID3D12Device *device,
    UINT descriptor_count,
    D3D12_CPU_DESCRIPTOR_HANDLE destination_start,
    D3D12_CPU_DESCRIPTOR_HANDLE source_start,
    D3D12_DESCRIPTOR_HEAP_TYPE type)
{
    descriptor_copy_observation observation;
    original_copy_descriptors_simple(
        device, descriptor_count, destination_start, source_start, type);
    if(!observation.native_observed)downstream_replay::copy_views(device, 1, &destination_start, &descriptor_count,
        1, &source_start, &descriptor_count, type);
    if (!suppress_device_observation)
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr && recorder->needs_descriptor_observation())
    {
        recorder->observe_descriptors_copied_simple(
            device, descriptor_count, destination_start, source_start, type);
    }
}


bool d3d12_action_recorder::install_device_hooks(ID3D12Device *device) noexcept
{
    if (device == nullptr)
        return false;
    void **vtable = *reinterpret_cast<void ***>(device);
    if (vtable == nullptr)
        return false;
    if (hooked_device_vtable_ != nullptr && hooked_device_vtable_ != vtable)
        return false;

    active_recorder.store(this, std::memory_order_release);
    bool ok = true;
    ok &= patch_vtable_slot(
        vtable, 10, reinterpret_cast<void *>(&hook_create_graphics_pipeline_state),
        original_create_graphics_pipeline_state);
    ok &= patch_vtable_slot(
        vtable, 11, reinterpret_cast<void *>(&hook_create_compute_pipeline_state),
        original_create_compute_pipeline_state);
    ok &= patch_vtable_slot(
        vtable, 14, reinterpret_cast<void *>(&hook_create_descriptor_heap),
        original_create_descriptor_heap);
    ok &= patch_vtable_slot(
        vtable, 16, reinterpret_cast<void *>(&hook_create_root_signature),
        original_create_root_signature);
    ok &= patch_vtable_slot(
        vtable, 17, reinterpret_cast<void *>(&hook_create_constant_buffer_view),
        original_create_constant_buffer_view);
    ok &= patch_vtable_slot(
        vtable, 18, reinterpret_cast<void *>(&hook_create_shader_resource_view),
        original_create_shader_resource_view);
    ok &= patch_vtable_slot(
        vtable, 19, reinterpret_cast<void *>(&hook_create_unordered_access_view),
        original_create_unordered_access_view);
    ok &= patch_vtable_slot(
        vtable, 20, reinterpret_cast<void *>(&hook_create_render_target_view),
        original_create_render_target_view);
    ok &= patch_vtable_slot(
        vtable, 21, reinterpret_cast<void *>(&hook_create_depth_stencil_view),
        original_create_depth_stencil_view);
    ok &= patch_vtable_slot(
        vtable, 23, reinterpret_cast<void *>(&hook_copy_descriptors),
        original_copy_descriptors);
    ok &= patch_vtable_slot(
        vtable, 24, reinterpret_cast<void *>(&hook_copy_descriptors_simple),
        original_copy_descriptors_simple);
    if (ok)
        hooked_device_vtable_ = vtable;
    return ok;
}


} // namespace twinmeleon
