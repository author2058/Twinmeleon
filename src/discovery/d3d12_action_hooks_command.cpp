#include "d3d12_action_hook_state.hpp"
#include "d3d12_action_recorder_internal.hpp"
#include "d3d12_downstream_replay.hpp"
#include "../diagnostics/dual_nr_cost_probe.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

namespace twinmeleon
{
namespace
{
using Microsoft::WRL::ComPtr;
std::atomic<std::uint64_t> submission_observation_sequence = 0;

d3d12_action_recorder *recorder_for(ID3D12GraphicsCommandList *command_list) noexcept
{
    d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
    return recorder != nullptr && recorder->is_recording(command_list) ? recorder : nullptr;
}

d3d12_action_recorder *recorder_for_interface(const void *command_list) noexcept
{
    d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
    return recorder != nullptr && recorder->is_recording_interface(command_list) ? recorder : nullptr;
}

void observe_runtime_other(ID3D12GraphicsCommandList *command_list) noexcept
{
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr)
    {
        recorder->observe_runtime_action_before(
            command_list, d3d12_runtime_action_kind::other, std::span<const std::uint64_t>());
    }
}


HRESULT STDMETHODCALLTYPE hook_close(ID3D12GraphicsCommandList *command_list)
{
    const HRESULT result = original_close(command_list);
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr && recorder->needs_close_observation(command_list))
    {
        recorder->finish_frame(command_list, result);
    }
    return result;
}

void STDMETHODCALLTYPE hook_execute_command_lists(
    ID3D12CommandQueue *queue,
    UINT command_list_count,
    ID3D12CommandList *const *command_lists)
{
    auto *recorder = active_recorder.load(std::memory_order_acquire);
    const bool capture = recorder != nullptr && recorder->recording_commands();
    const auto begin = capture ? ++submission_observation_sequence : 0;
    original_execute_command_lists(queue, command_list_count, command_lists);
    downstream_replay::submitted(queue, command_list_count, command_lists);
    const auto end = capture ? ++submission_observation_sequence : 0;
    if (recorder != nullptr)
    {
        recorder->finish_submission(queue, command_list_count, command_lists, begin, end);
    }
}

HRESULT STDMETHODCALLTYPE hook_queue_signal(
    ID3D12CommandQueue *queue,
    ID3D12Fence *fence,
    UINT64 value)
{
    const HRESULT result = original_queue_signal(queue, fence, value);
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr)
    {
        recorder->finish_queue_signal(queue, fence, value, result);
    }
    return result;
}

HRESULT STDMETHODCALLTYPE hook_present(IDXGISwapChain *swap_chain, UINT sync_interval, UINT flags)
{
    struct PresentScope {
        UINT previous=downstream_replay::current_present_flags;
        explicit PresentScope(UINT value){downstream_replay::current_present_flags=value;}
        ~PresentScope(){downstream_replay::current_present_flags=previous;}
    } present_scope(flags);
    downstream_replay::present(swap_chain);
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr)
    {
        recorder->observe_present(swap_chain);
    }
    return original_present(swap_chain, sync_interval, flags);
}

HRESULT STDMETHODCALLTYPE hook_reset(
    ID3D12GraphicsCommandList *command_list,
    ID3D12CommandAllocator *allocator,
    ID3D12PipelineState *initial_state)
{
    const downstream_replay::public_observation_scope observation_scope;
    const HRESULT result = original_reset(command_list, allocator, initial_state);
    if (SUCCEEDED(result))
    {
        if(observation_scope.owner) {
            downstream_replay::reset(command_list);
            downstream_replay::pipeline(command_list,initial_state);
        }
        if(downstream_replay::deferred_commands_enabled.load(std::memory_order_relaxed) &&
           !downstream_replay::command_replay_depth && !downstream_replay::native_evaluation_depth &&
           downstream_replay::public_observation_depth==1 && !suppress_device_observation)
            if(const auto capture=downstream_replay::command_capture_reset.load(std::memory_order_acquire))capture(command_list,initial_state);
        if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
            recorder != nullptr)
        {
            // A standalone native observer does not necessarily have a provider Present callback.
            // Poll a prior submission here so discovery capture completion is driven by the next
            // ordinary D3D12 command-list lifecycle event instead of a product-specific host.
            recorder->poll_completion();
            recorder->begin_command_list_from_reset(command_list, initial_state);
        }
    }
    return result;
}

void STDMETHODCALLTYPE hook_clear_state(
    ID3D12GraphicsCommandList *command_list,
    ID3D12PipelineState *initial_state)
{
    const downstream_replay::public_observation_scope observation_scope;
    original_clear_state(command_list, initial_state);
    if(observation_scope.owner) {
        downstream_replay::reset(command_list);
        downstream_replay::pipeline(command_list,initial_state);
    }
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr)
    {
        recorder->observe_command_list_clear_state(command_list, initial_state);
    }
}

void STDMETHODCALLTYPE hook_set_pipeline_state(
    ID3D12GraphicsCommandList *command_list,
    ID3D12PipelineState *pipeline_state)
{
    const downstream_replay::public_observation_scope observation_scope;
    if(observation_scope.owner)downstream_replay::pipeline(command_list,pipeline_state);
    d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
    d3d12_runtime_observation observation = d3d12_runtime_observation::none;
    if (recorder != nullptr)
    {
        if (recorder->observation_enabled())
        {
            ngx_cost::Scope cost(ngx_cost::legacy_pipeline_blob);
            const std::uint64_t values[] = { pipeline_cached_blob_size(pipeline_state) };
            observation = recorder->observe_runtime_action_before(
                command_list, d3d12_runtime_action_kind::set_pipeline_state, values);
        }
        else if (ngx_cost::Enabled())
            ngx_cost::Add(ngx_cost::legacy_pipeline_blob_skipped, 0);
        if (recorder->is_recording(command_list))
            recorder->record_set_pipeline_state(pipeline_state);
    }
    original_set_pipeline_state(command_list, pipeline_state);
    if (recorder != nullptr)
    {
        recorder->remember_runtime_pipeline_state(command_list, pipeline_state);
        recorder->finish_runtime_action_after(command_list, observation);
    }
}

void STDMETHODCALLTYPE hook_set_descriptor_heaps(
    ID3D12GraphicsCommandList *command_list,
    UINT count,
    ID3D12DescriptorHeap *const *descriptor_heaps)
{
    const downstream_replay::public_observation_scope observation_scope;
    d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
    d3d12_runtime_observation observation = d3d12_runtime_observation::none;
    if (recorder != nullptr)
    {
        // Heaps may predate the observer. Recover their ranges at the first
        // binding, before any subsequent descriptor copies or table lookups.
        recorder->observe_descriptor_heaps_bound(count, descriptor_heaps);
        const std::uint64_t values[] = { count, descriptor_heap_summary(count, descriptor_heaps) };
        observation = recorder->observe_runtime_action_before(
            command_list, d3d12_runtime_action_kind::set_descriptor_heaps, values);
        if (recorder->is_recording(command_list))
            recorder->record_set_descriptor_heaps(count, descriptor_heaps);
    }
    original_set_descriptor_heaps(command_list, count, descriptor_heaps);
    if(observation_scope.owner)downstream_replay::heaps(command_list, count, descriptor_heaps);
    if (recorder != nullptr)
    {
        recorder->remember_runtime_descriptor_heaps(command_list, count, descriptor_heaps);
        recorder->finish_runtime_action_after(command_list, observation);
    }
}

void STDMETHODCALLTYPE hook_set_compute_root_signature(
    ID3D12GraphicsCommandList *command_list,
    ID3D12RootSignature *root_signature)
{
    const downstream_replay::public_observation_scope observation_scope;
    d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
    d3d12_runtime_observation observation = d3d12_runtime_observation::none;
    if (recorder != nullptr)
    {
        const std::array<std::uint64_t, 8> values = {};
        observation = recorder->observe_runtime_action_before(
            command_list, d3d12_runtime_action_kind::set_compute_root_signature, values);
        if (recorder->is_recording(command_list))
            recorder->record_set_compute_root_signature(root_signature);
    }
    original_set_compute_root_signature(command_list, root_signature);
    if(observation_scope.owner)downstream_replay::compute_root(command_list, root_signature);
    if (recorder != nullptr)
    {
        recorder->remember_runtime_compute_root_signature(command_list, root_signature);
        recorder->finish_runtime_action_after(command_list, observation);
    }
}

void STDMETHODCALLTYPE hook_set_compute_root_descriptor_table(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor)
{
    const downstream_replay::public_observation_scope observation_scope;
    d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
    d3d12_runtime_observation observation = d3d12_runtime_observation::none;
    if (recorder != nullptr)
    {
        const std::uint64_t values[] = { root_parameter_index };
        observation = recorder->observe_runtime_action_before(
            command_list, d3d12_runtime_action_kind::set_compute_root_descriptor_table, values);
        if (recorder->is_recording(command_list))
            recorder->record_set_compute_root_descriptor_table(root_parameter_index, base_descriptor);
    }
    original_set_compute_root_descriptor_table(command_list, root_parameter_index, base_descriptor);
    if(observation_scope.owner)downstream_replay::compute_table(command_list, root_parameter_index, base_descriptor);
    if (recorder != nullptr)
    {
        recorder->remember_runtime_compute_root_descriptor_table(
            command_list, root_parameter_index, base_descriptor);
        recorder->finish_runtime_action_after(command_list, observation);
    }
}

void STDMETHODCALLTYPE hook_set_compute_root_constant(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    UINT value,
    UINT destination_offset)
{
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_set_compute_root_constant(root_parameter_index, value, destination_offset);
    original_set_compute_root_constant(command_list, root_parameter_index, value, destination_offset);
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr)
    {
        recorder->remember_runtime_compute_root_constants(
            command_list, root_parameter_index, 1, &value, destination_offset);
    }
}

void STDMETHODCALLTYPE hook_set_compute_root_constants(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    UINT value_count,
    const void *values,
    UINT destination_offset)
{
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_set_compute_root_constants(root_parameter_index, value_count, values, destination_offset);
    original_set_compute_root_constants(command_list, root_parameter_index, value_count, values, destination_offset);
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr)
    {
        recorder->remember_runtime_compute_root_constants(
            command_list, root_parameter_index, value_count, values, destination_offset);
    }
}

void STDMETHODCALLTYPE hook_set_compute_root_cbv(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    D3D12_GPU_VIRTUAL_ADDRESS address)
{
    d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
    d3d12_runtime_observation observation = d3d12_runtime_observation::none;
    if (recorder != nullptr)
    {
        const std::uint64_t values[] = { root_parameter_index };
        observation = recorder->observe_runtime_action_before(
            command_list, d3d12_runtime_action_kind::set_compute_root_cbv, values);
        if (recorder->is_recording(command_list))
            recorder->record_set_compute_root_view(0, root_parameter_index, address);
    }
    original_set_compute_root_cbv(command_list, root_parameter_index, address);
    if (recorder != nullptr)
    {
        recorder->remember_runtime_compute_root_view(
            command_list, 0, root_parameter_index, address);
        recorder->finish_runtime_action_after(command_list, observation);
    }
}

void STDMETHODCALLTYPE hook_set_compute_root_srv(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    D3D12_GPU_VIRTUAL_ADDRESS address)
{
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_set_compute_root_view(1, root_parameter_index, address);
    original_set_compute_root_srv(command_list, root_parameter_index, address);
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr)
    {
        recorder->remember_runtime_compute_root_view(
            command_list, 1, root_parameter_index, address);
    }
}

void STDMETHODCALLTYPE hook_set_compute_root_uav(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    D3D12_GPU_VIRTUAL_ADDRESS address)
{
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_set_compute_root_view(2, root_parameter_index, address);
    original_set_compute_root_uav(command_list, root_parameter_index, address);
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr)
    {
        recorder->remember_runtime_compute_root_view(
            command_list, 2, root_parameter_index, address);
    }
}

void STDMETHODCALLTYPE hook_set_graphics_root_signature(
    ID3D12GraphicsCommandList *command_list,
    ID3D12RootSignature *root_signature)
{
    const downstream_replay::public_observation_scope observation_scope;
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_set_graphics_root_signature(root_signature);
    original_set_graphics_root_signature(command_list, root_signature);
    if(observation_scope.owner)downstream_replay::root(command_list, root_signature);
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr)
    {
        recorder->clear_runtime_graphics_descriptor_tables(command_list);
    }
}

void STDMETHODCALLTYPE hook_set_graphics_root_descriptor_table(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor)
{
    const downstream_replay::public_observation_scope observation_scope;
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_set_graphics_root_descriptor_table(root_parameter_index, base_descriptor);
    original_set_graphics_root_descriptor_table(command_list, root_parameter_index, base_descriptor);
    if(observation_scope.owner)downstream_replay::table(command_list, root_parameter_index, base_descriptor);
    if (d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
        recorder != nullptr)
    {
        recorder->remember_runtime_graphics_descriptor_table(
            command_list, root_parameter_index, base_descriptor);
    }
}

void STDMETHODCALLTYPE hook_set_graphics_root_constant(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    UINT value,
    UINT destination_offset)
{
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_set_graphics_root_constant(root_parameter_index, value, destination_offset);
    original_set_graphics_root_constant(command_list, root_parameter_index, value, destination_offset);
}

void STDMETHODCALLTYPE hook_set_graphics_root_constants(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    UINT value_count,
    const void *values,
    UINT destination_offset)
{
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
    {
        recorder->record_set_graphics_root_constants(
            root_parameter_index, value_count, values, destination_offset);
    }
    original_set_graphics_root_constants(
        command_list, root_parameter_index, value_count, values, destination_offset);
}

void STDMETHODCALLTYPE hook_set_graphics_root_cbv(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    D3D12_GPU_VIRTUAL_ADDRESS address)
{
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_set_graphics_root_view(0, root_parameter_index, address);
    original_set_graphics_root_cbv(command_list, root_parameter_index, address);
}

void STDMETHODCALLTYPE hook_set_graphics_root_srv(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    D3D12_GPU_VIRTUAL_ADDRESS address)
{
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_set_graphics_root_view(1, root_parameter_index, address);
    original_set_graphics_root_srv(command_list, root_parameter_index, address);
}

void STDMETHODCALLTYPE hook_set_graphics_root_uav(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    D3D12_GPU_VIRTUAL_ADDRESS address)
{
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_set_graphics_root_view(2, root_parameter_index, address);
    original_set_graphics_root_uav(command_list, root_parameter_index, address);
}

void STDMETHODCALLTYPE hook_set_render_targets(
    ID3D12GraphicsCommandList *command_list,
    UINT render_target_count,
    const D3D12_CPU_DESCRIPTOR_HANDLE *render_targets,
    BOOL single_contiguous_range,
    const D3D12_CPU_DESCRIPTOR_HANDLE *depth_stencil)
{
    const downstream_replay::public_observation_scope observation_scope;
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
    {
        recorder->record_set_render_targets(
            render_target_count, render_targets, single_contiguous_range, depth_stencil);
    }
    original_set_render_targets(
        command_list, render_target_count, render_targets, single_contiguous_range, depth_stencil);
    if(observation_scope.owner)downstream_replay::targets(command_list, render_target_count, render_targets, single_contiguous_range, depth_stencil);
}

void STDMETHODCALLTYPE hook_draw_instanced(
    ID3D12GraphicsCommandList *command_list,
    UINT vertex_count,
    UINT instance_count,
    UINT start_vertex,
    UINT start_instance)
{
    const downstream_replay::public_observation_scope observation_scope;
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_draw_instanced(vertex_count, instance_count, start_vertex, start_instance);
    if (observation_scope.owner) downstream_replay::before_draw(command_list);
    original_draw_instanced(command_list, vertex_count, instance_count, start_vertex, start_instance);
    if (observation_scope.owner) downstream_replay::after_draw(command_list, false, vertex_count, instance_count, start_vertex, 0, start_instance);
}

void STDMETHODCALLTYPE hook_draw_indexed_instanced(
    ID3D12GraphicsCommandList *command_list,
    UINT index_count,
    UINT instance_count,
    UINT start_index,
    INT base_vertex,
    UINT start_instance)
{
    const downstream_replay::public_observation_scope observation_scope;
    d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
    d3d12_runtime_observation observation = d3d12_runtime_observation::none;
    if (recorder != nullptr)
    {
        const std::uint64_t values[] = {
            index_count,
            instance_count,
            start_index,
            static_cast<std::uint64_t>(static_cast<std::int64_t>(base_vertex)),
            start_instance,
        };
        observation = recorder->observe_runtime_action_before(
            command_list, d3d12_runtime_action_kind::draw_indexed_instanced, values);
        if (recorder->is_recording(command_list))
        {
            recorder->record_draw_indexed_instanced(
                index_count, instance_count, start_index, base_vertex, start_instance);
        }
    }
    if (observation_scope.owner) downstream_replay::before_draw(command_list);
    original_draw_indexed_instanced(
        command_list, index_count, instance_count, start_index, base_vertex, start_instance);
    if (observation_scope.owner) downstream_replay::after_draw(command_list, true, index_count, instance_count, start_index, base_vertex, start_instance);
    if (recorder != nullptr)
        recorder->finish_runtime_action_after(command_list, observation);
}

void STDMETHODCALLTYPE hook_clear_render_target_view(
    ID3D12GraphicsCommandList *command_list,
    D3D12_CPU_DESCRIPTOR_HANDLE render_target,
    const FLOAT color[4],
    UINT rectangle_count,
    const D3D12_RECT *rectangles)
{
    const downstream_replay::public_observation_scope observation_scope;
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_clear_render_target_view(render_target, rectangle_count);
    original_clear_render_target_view(
        command_list, render_target, color, rectangle_count, rectangles);
    if (observation_scope.owner) downstream_replay::clear_target(command_list, render_target, color, rectangle_count, rectangles);
}

void STDMETHODCALLTYPE hook_clear_depth_stencil_view(
    ID3D12GraphicsCommandList *command_list,
    D3D12_CPU_DESCRIPTOR_HANDLE depth_stencil,
    D3D12_CLEAR_FLAGS flags,
    FLOAT depth,
    UINT8 stencil,
    UINT rectangle_count,
    const D3D12_RECT *rectangles)
{
    const downstream_replay::public_observation_scope observation_scope;
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
    {
        recorder->record_clear_depth_stencil_view(
            depth_stencil, flags, rectangle_count);
    }
    original_clear_depth_stencil_view(
        command_list, depth_stencil, flags, depth, stencil, rectangle_count, rectangles);
    if (observation_scope.owner) downstream_replay::clear_depth(command_list, depth_stencil, flags, depth, stencil, rectangle_count, rectangles);
}

void STDMETHODCALLTYPE hook_dispatch(ID3D12GraphicsCommandList *command_list, UINT x, UINT y, UINT z)
{
    const downstream_replay::public_observation_scope observation_scope;
    if (observation_scope.owner) downstream_replay::dispatch(command_list);
    d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
    d3d12_runtime_observation observation = d3d12_runtime_observation::none;
    if (recorder != nullptr)
    {
        const std::uint64_t values[] = { x, y, z };
        observation = recorder->observe_runtime_action_before(
            command_list, d3d12_runtime_action_kind::dispatch, values);
        if (recorder->is_recording(command_list))
            recorder->record_dispatch(x, y, z);
    }
    original_dispatch(command_list, x, y, z);
    if (observation_scope.owner) downstream_replay::after_dispatch(command_list, x, y, z);
    if (recorder != nullptr)
        recorder->finish_runtime_action_after(command_list, observation);
}

void STDMETHODCALLTYPE hook_execute_indirect(ID3D12GraphicsCommandList *command_list,
    ID3D12CommandSignature *signature, UINT max_count, ID3D12Resource *arguments,
    UINT64 argument_offset, ID3D12Resource *count_buffer, UINT64 count_offset)
{
    const downstream_replay::public_observation_scope observation_scope;
    if (observation_scope.owner) downstream_replay::before_indirect(command_list, signature, arguments, count_buffer);
    if (auto *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_execute_indirect(signature, max_count, arguments, argument_offset, count_buffer, count_offset);
    original_execute_indirect(command_list, signature, max_count, arguments, argument_offset, count_buffer, count_offset);
    if(observation_scope.owner)downstream_replay::after_indirect(command_list,signature,max_count,arguments,argument_offset,count_buffer,count_offset);
}

void STDMETHODCALLTYPE hook_dispatch_rays(ID3D12GraphicsCommandList4 *command_list,
    const D3D12_DISPATCH_RAYS_DESC *description)
{
    const downstream_replay::public_observation_scope observation_scope;
    if (observation_scope.owner) downstream_replay::unsupported("DispatchRays");
    if (auto *recorder = recorder_for_interface(command_list); recorder != nullptr)
        recorder->record_dispatch_rays(description);
    original_dispatch_rays(command_list, description);
}

void STDMETHODCALLTYPE hook_copy_buffer_region(
    ID3D12GraphicsCommandList *command_list,
    ID3D12Resource *destination,
    UINT64 destination_offset,
    ID3D12Resource *source,
    UINT64 source_offset,
    UINT64 byte_count)
{
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_copy_buffer_region(destination, destination_offset, source, source_offset, byte_count);
    original_copy_buffer_region(command_list, destination, destination_offset, source, source_offset, byte_count);
}

void STDMETHODCALLTYPE hook_copy_texture_region(
    ID3D12GraphicsCommandList *command_list,
    const D3D12_TEXTURE_COPY_LOCATION *destination,
    UINT destination_x,
    UINT destination_y,
    UINT destination_z,
    const D3D12_TEXTURE_COPY_LOCATION *source,
    const D3D12_BOX *source_box)
{
    const downstream_replay::public_observation_scope observation_scope;
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
    {
        recorder->record_copy_texture_region(
            destination, destination_x, destination_y, destination_z, source, source_box);
    }
    if (observation_scope.owner) downstream_replay::before_copy(command_list, destination->pResource, source->pResource);
    original_copy_texture_region(
        command_list, destination, destination_x, destination_y, destination_z, source, source_box);
    if (observation_scope.owner) downstream_replay::copy_texture(command_list, destination, destination_x, destination_y, destination_z, source, source_box);
}

void STDMETHODCALLTYPE hook_copy_resource(
    ID3D12GraphicsCommandList *command_list,
    ID3D12Resource *destination,
    ID3D12Resource *source)
{
    const downstream_replay::public_observation_scope observation_scope;
    d3d12_action_recorder *capture_recorder = active_recorder.load(std::memory_order_acquire);
    d3d12_runtime_observation observation = d3d12_runtime_observation::none;
    if (capture_recorder != nullptr)
    {
        std::array<std::uint64_t, 16> values = {};
        std::size_t value_count = append_resource_signature(destination, values);
        std::array<std::uint64_t, 16> source_values = {};
        const std::size_t source_count = append_resource_signature(source, source_values);
        for (std::size_t index = 0; index < source_count && value_count < values.size(); ++index)
            values[value_count++] = source_values[index];
        observation = capture_recorder->observe_runtime_action_before(
            command_list,
            d3d12_runtime_action_kind::copy_resource,
            std::span<const std::uint64_t>(values.data(), value_count));
    }
    if (d3d12_action_recorder *recording_recorder = recorder_for(command_list);
        recording_recorder != nullptr)
        recording_recorder->record_copy_resource(destination, source);
    if (observation_scope.owner) downstream_replay::before_copy(command_list, destination, source);
    original_copy_resource(command_list, destination, source);
    if (observation_scope.owner) downstream_replay::copy_resource(command_list, destination, source);
    if (capture_recorder != nullptr)
        capture_recorder->finish_runtime_action_after(command_list, observation);
}

void STDMETHODCALLTYPE hook_resolve_subresource(
    ID3D12GraphicsCommandList *command_list,
    ID3D12Resource *destination,
    UINT destination_subresource,
    ID3D12Resource *source,
    UINT source_subresource,
    DXGI_FORMAT format)
{
    observe_runtime_other(command_list);
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
    {
        recorder->record_resolve_subresource(
            destination, destination_subresource, source, source_subresource, format);
    }
    original_resolve_subresource(
        command_list, destination, destination_subresource, source, source_subresource, format);
}

void STDMETHODCALLTYPE hook_resource_barrier(
    ID3D12GraphicsCommandList *command_list,
    UINT count,
    const D3D12_RESOURCE_BARRIER *barriers)
{
    const downstream_replay::public_observation_scope observation_scope;
    if (observation_scope.owner) downstream_replay::barriers(command_list, count, barriers);
    else downstream_replay::diagnostic_nested_barriers(command_list, count, barriers);
    d3d12_action_recorder *recorder = active_recorder.load(std::memory_order_acquire);
    if (recorder == nullptr || barriers == nullptr)
    {
        original_resource_barrier(command_list, count, barriers);
        return;
    }

    if (recorder->is_recording(command_list))
        recorder->record_resource_barriers(count, barriers);

    // A single API call may transition several plausible pre-effect images.
    // Score siblings before any capture so an early low-scoring resource cannot
    // consume the cluster and hide the better image later in the same batch.
    const UINT preferred_a_sibling = recorder->preferred_runtime_capture_a_barrier_sibling(
        command_list, count, barriers);
    bool barrier_call_completed = false;
    for (UINT index = 0; index < count; ++index)
    {
        const D3D12_RESOURCE_BARRIER &barrier = barriers[index];
        if (index < preferred_a_sibling &&
            preferred_a_sibling != UINT_MAX &&
            barrier.Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)
        {
            continue;
        }
        std::array<std::uint64_t, 16> values = {};
        std::size_t value_count = 0;
        d3d12_runtime_action_kind kind = d3d12_runtime_action_kind::transition_barrier;
        ID3D12Resource *capture_source = nullptr;
        D3D12_RESOURCE_STATES capture_state = D3D12_RESOURCE_STATE_COMMON;
        if (barrier.Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)
        {
            kind = d3d12_runtime_action_kind::transition_barrier;
            capture_source = barrier.Transition.pResource;
            capture_state = barrier.Transition.StateBefore;
            value_count = append_resource_signature(capture_source, values);
            values[value_count++] = barrier.Transition.Subresource;
            values[value_count++] = static_cast<std::uint64_t>(barrier.Transition.StateBefore);
            values[value_count++] = static_cast<std::uint64_t>(barrier.Transition.StateAfter);
            values[value_count++] = static_cast<std::uint64_t>(barrier.Flags);
        }
        else if (barrier.Type == D3D12_RESOURCE_BARRIER_TYPE_UAV)
        {
            kind = d3d12_runtime_action_kind::uav_barrier;
            capture_source = barrier.UAV.pResource;
            capture_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            value_count = append_resource_signature(capture_source, values);
            values[value_count++] = static_cast<std::uint64_t>(barrier.Flags);
        }
        else
        {
            if (!barrier_call_completed || recorder->runtime_barrier_sibling_can_advance(
                    d3d12_runtime_action_kind::other))
            {
                recorder->observe_runtime_action_before(
                    command_list,
                    d3d12_runtime_action_kind::other,
                    std::span<const std::uint64_t>());
            }
            continue;
        }

        if (barrier_call_completed && !recorder->runtime_barrier_sibling_can_advance(kind))
            continue;

        const d3d12_runtime_observation current = recorder->observe_runtime_action_before(
            command_list,
            kind,
            std::span<const std::uint64_t>(values.data(), value_count),
            capture_source,
            capture_state);
        if (current != d3d12_runtime_observation::none)
        {
            recorder->note_runtime_after_call_barrier_batch(
                command_list, count, index, barriers);
            if (!barrier_call_completed)
            {
                // A barrier batch is one application call. Keep it intact, but
                // finish a matched boundary before a later sibling can reject
                // the candidate and clear its capture source.
                original_resource_barrier(command_list, count, barriers);
                barrier_call_completed = true;
            }
            recorder->update_runtime_resource_states_after(command_list, count, barriers);
            recorder->finish_runtime_action_after(command_list, current);
        }
    }

    if (!barrier_call_completed)
    {
        original_resource_barrier(command_list, count, barriers);
        recorder->update_runtime_resource_states_after(command_list, count, barriers);
    }
}

void STDMETHODCALLTYPE hook_clear_uav_uint(
    ID3D12GraphicsCommandList *command_list,
    D3D12_GPU_DESCRIPTOR_HANDLE gpu_handle,
    D3D12_CPU_DESCRIPTOR_HANDLE cpu_handle,
    ID3D12Resource *resource,
    const UINT values[4],
    UINT rectangle_count,
    const D3D12_RECT *rectangles)
{
    d3d12_action_recorder *capture_recorder = active_recorder.load(std::memory_order_acquire);
    d3d12_runtime_observation observation = d3d12_runtime_observation::none;
    if (capture_recorder != nullptr)
    {
        std::array<std::uint64_t, 16> signature = {};
        std::size_t value_count = append_resource_signature(resource, signature);
        signature[value_count++] = rectangle_count;
        observation = capture_recorder->observe_runtime_action_before(
            command_list,
            d3d12_runtime_action_kind::clear_uav_uint,
            std::span<const std::uint64_t>(signature.data(), value_count),
            resource,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }
    if (d3d12_action_recorder *recording_recorder = recorder_for(command_list);
        recording_recorder != nullptr)
        recording_recorder->record_clear_unordered_access(
            false, gpu_handle, cpu_handle, resource, rectangle_count);
    original_clear_uav_uint(command_list, gpu_handle, cpu_handle, resource, values, rectangle_count, rectangles);
    if (capture_recorder != nullptr)
        capture_recorder->finish_runtime_action_after(command_list, observation);
}

void STDMETHODCALLTYPE hook_clear_uav_float(
    ID3D12GraphicsCommandList *command_list,
    D3D12_GPU_DESCRIPTOR_HANDLE gpu_handle,
    D3D12_CPU_DESCRIPTOR_HANDLE cpu_handle,
    ID3D12Resource *resource,
    const FLOAT values[4],
    UINT rectangle_count,
    const D3D12_RECT *rectangles)
{
    d3d12_action_recorder *capture_recorder = active_recorder.load(std::memory_order_acquire);
    d3d12_runtime_observation observation = d3d12_runtime_observation::none;
    if (capture_recorder != nullptr)
    {
        std::array<std::uint64_t, 16> signature = {};
        std::size_t value_count = append_resource_signature(resource, signature);
        signature[value_count++] = rectangle_count;
        observation = capture_recorder->observe_runtime_action_before(
            command_list,
            d3d12_runtime_action_kind::clear_uav_float,
            std::span<const std::uint64_t>(signature.data(), value_count),
            resource,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }
    if (d3d12_action_recorder *recording_recorder = recorder_for(command_list);
        recording_recorder != nullptr)
        recording_recorder->record_clear_unordered_access(
            true, gpu_handle, cpu_handle, resource, rectangle_count);
    original_clear_uav_float(command_list, gpu_handle, cpu_handle, resource, values, rectangle_count, rectangles);
    if (capture_recorder != nullptr)
        capture_recorder->finish_runtime_action_after(command_list, observation);
}

void STDMETHODCALLTYPE hook_set_marker(
    ID3D12GraphicsCommandList *command_list,
    UINT metadata,
    const void *data,
    UINT size)
{
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_marker(0, metadata, data, size);
    original_set_marker(command_list, metadata, data, size);
}

void STDMETHODCALLTYPE hook_begin_event(
    ID3D12GraphicsCommandList *command_list,
    UINT metadata,
    const void *data,
    UINT size)
{
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_marker(1, metadata, data, size);
    original_begin_event(command_list, metadata, data, size);
}

void STDMETHODCALLTYPE hook_end_event(ID3D12GraphicsCommandList *command_list)
{
    if (d3d12_action_recorder *recorder = recorder_for(command_list); recorder != nullptr)
        recorder->record_marker(2, 0, nullptr, 0);
    original_end_event(command_list);
}

void STDMETHODCALLTYPE hook_initialize_meta_command(
    ID3D12GraphicsCommandList4 *command_list,
    ID3D12MetaCommand *meta_command,
    const void *parameters,
    SIZE_T parameter_size)
{
    observe_runtime_other(static_cast<ID3D12GraphicsCommandList *>(command_list));
    if (d3d12_action_recorder *recorder = recorder_for_interface(command_list); recorder != nullptr)
        recorder->record_meta_command(true, meta_command, parameters, parameter_size);
    original_initialize_meta_command(command_list, meta_command, parameters, parameter_size);
}

void STDMETHODCALLTYPE hook_execute_meta_command(
    ID3D12GraphicsCommandList4 *command_list,
    ID3D12MetaCommand *meta_command,
    const void *parameters,
    SIZE_T parameter_size)
{
    observe_runtime_other(static_cast<ID3D12GraphicsCommandList *>(command_list));
    if (d3d12_action_recorder *recorder = recorder_for_interface(command_list); recorder != nullptr)
        recorder->record_meta_command(false, meta_command, parameters, parameter_size);
    original_execute_meta_command(command_list, meta_command, parameters, parameter_size);
}



} // namespace

d3d12_command_list_hook_probe d3d12_action_recorder::probe_command_list_hooks(
    ID3D12GraphicsCommandList *command_list) const noexcept
{
    d3d12_command_list_hook_probe result;
    if (command_list == nullptr)
        return result;

    std::scoped_lock lock(mutex_);
    void **vtable = *reinterpret_cast<void ***>(command_list);
    if (vtable == nullptr)
        return result;

    result.valid = true;
    result.same_vtable = hooked_vtable_ == vtable;
    result.reset_hooked = vtable[10] == reinterpret_cast<void *>(&hook_reset);
    result.reset_is_original = vtable[10] == reinterpret_cast<void *>(original_reset);
    result.clear_state_hooked = vtable[11] == reinterpret_cast<void *>(&hook_clear_state);
    result.clear_state_is_original = vtable[11] == reinterpret_cast<void *>(original_clear_state);
    result.clear_uav_float_hooked =
        vtable[50] == reinterpret_cast<void *>(&hook_clear_uav_float);
    result.clear_uav_float_is_original =
        vtable[50] == reinterpret_cast<void *>(original_clear_uav_float);
    return result;
}

bool d3d12_action_recorder::install_hooks(ID3D12GraphicsCommandList *command_list) noexcept
{
    void **vtable = *reinterpret_cast<void ***>(command_list);
    if (vtable == nullptr)
        return false;
    if (hooked_vtable_ != nullptr && hooked_vtable_ != vtable)
        return false;

    active_recorder.store(this, std::memory_order_release);
    bool ok = true;
    ok &= patch_vtable_slot(vtable, 9, reinterpret_cast<void *>(&hook_close), original_close);
    ok &= patch_vtable_slot(vtable, 10, reinterpret_cast<void *>(&hook_reset), original_reset);
    ok &= patch_vtable_slot(vtable, 11, reinterpret_cast<void *>(&hook_clear_state), original_clear_state);
    ok &= patch_vtable_slot(vtable, 12, reinterpret_cast<void *>(&hook_draw_instanced), original_draw_instanced);
    ok &= patch_vtable_slot(
        vtable, 13, reinterpret_cast<void *>(&hook_draw_indexed_instanced),
        original_draw_indexed_instanced);
    ok &= patch_vtable_slot(vtable, 14, reinterpret_cast<void *>(&hook_dispatch), original_dispatch);
    ok &= patch_vtable_slot(vtable, 15, reinterpret_cast<void *>(&hook_copy_buffer_region), original_copy_buffer_region);
    ok &= patch_vtable_slot(vtable, 16, reinterpret_cast<void *>(&hook_copy_texture_region), original_copy_texture_region);
    ok &= patch_vtable_slot(vtable, 17, reinterpret_cast<void *>(&hook_copy_resource), original_copy_resource);
    ok &= patch_vtable_slot(vtable, 19, reinterpret_cast<void *>(&hook_resolve_subresource), original_resolve_subresource);
    ok &= patch_vtable_slot(vtable, 25, reinterpret_cast<void *>(&hook_set_pipeline_state), original_set_pipeline_state);
    ok &= patch_vtable_slot(vtable, 26, reinterpret_cast<void *>(&hook_resource_barrier), original_resource_barrier);
    ok &= patch_vtable_slot(vtable, 28, reinterpret_cast<void *>(&hook_set_descriptor_heaps), original_set_descriptor_heaps);
    ok &= patch_vtable_slot(vtable, 29, reinterpret_cast<void *>(&hook_set_compute_root_signature), original_set_compute_root_signature);
    ok &= patch_vtable_slot(vtable, 30, reinterpret_cast<void *>(&hook_set_graphics_root_signature), original_set_graphics_root_signature);
    ok &= patch_vtable_slot(
        vtable, 31, reinterpret_cast<void *>(&hook_set_compute_root_descriptor_table),
        original_set_compute_root_descriptor_table);
    ok &= patch_vtable_slot(
        vtable, 32, reinterpret_cast<void *>(&hook_set_graphics_root_descriptor_table),
        original_set_graphics_root_descriptor_table);
    ok &= patch_vtable_slot(vtable, 33, reinterpret_cast<void *>(&hook_set_compute_root_constant), original_set_compute_root_constant);
    ok &= patch_vtable_slot(vtable, 34, reinterpret_cast<void *>(&hook_set_graphics_root_constant), original_set_graphics_root_constant);
    ok &= patch_vtable_slot(vtable, 35, reinterpret_cast<void *>(&hook_set_compute_root_constants), original_set_compute_root_constants);
    ok &= patch_vtable_slot(vtable, 36, reinterpret_cast<void *>(&hook_set_graphics_root_constants), original_set_graphics_root_constants);
    ok &= patch_vtable_slot(vtable, 37, reinterpret_cast<void *>(&hook_set_compute_root_cbv), original_set_compute_root_cbv);
    ok &= patch_vtable_slot(vtable, 38, reinterpret_cast<void *>(&hook_set_graphics_root_cbv), original_set_graphics_root_cbv);
    ok &= patch_vtable_slot(vtable, 39, reinterpret_cast<void *>(&hook_set_compute_root_srv), original_set_compute_root_srv);
    ok &= patch_vtable_slot(vtable, 40, reinterpret_cast<void *>(&hook_set_graphics_root_srv), original_set_graphics_root_srv);
    ok &= patch_vtable_slot(vtable, 41, reinterpret_cast<void *>(&hook_set_compute_root_uav), original_set_compute_root_uav);
    ok &= patch_vtable_slot(vtable, 42, reinterpret_cast<void *>(&hook_set_graphics_root_uav), original_set_graphics_root_uav);
    ok &= patch_vtable_slot(vtable, 46, reinterpret_cast<void *>(&hook_set_render_targets), original_set_render_targets);
    ok &= patch_vtable_slot(
        vtable, 47, reinterpret_cast<void *>(&hook_clear_depth_stencil_view),
        original_clear_depth_stencil_view);
    ok &= patch_vtable_slot(
        vtable, 48, reinterpret_cast<void *>(&hook_clear_render_target_view),
        original_clear_render_target_view);
    ok &= patch_vtable_slot(vtable, 49, reinterpret_cast<void *>(&hook_clear_uav_uint), original_clear_uav_uint);
    ok &= patch_vtable_slot(vtable, 50, reinterpret_cast<void *>(&hook_clear_uav_float), original_clear_uav_float);
    ok &= patch_vtable_slot(vtable, 56, reinterpret_cast<void *>(&hook_set_marker), original_set_marker);
    ok &= patch_vtable_slot(vtable, 57, reinterpret_cast<void *>(&hook_begin_event), original_begin_event);
    ok &= patch_vtable_slot(vtable, 58, reinterpret_cast<void *>(&hook_end_event), original_end_event);
    ok &= patch_vtable_slot(vtable, 59, reinterpret_cast<void *>(&hook_execute_indirect), original_execute_indirect);
    ComPtr<ID3D12GraphicsCommandList4> command_list4;
    if (SUCCEEDED(command_list->QueryInterface(IID_PPV_ARGS(&command_list4))) && command_list4 != nullptr)
    {
        void **vtable4 = *reinterpret_cast<void ***>(command_list4.Get());
        if (hooked_vtable4_ != nullptr && hooked_vtable4_ != vtable4)
            ok = false;
        else
        {
            ok &= patch_vtable_slot(
                vtable4, 70, reinterpret_cast<void *>(&hook_initialize_meta_command),
                original_initialize_meta_command);
            ok &= patch_vtable_slot(
                vtable4, 71, reinterpret_cast<void *>(&hook_execute_meta_command),
                original_execute_meta_command);
            ok &= patch_vtable_slot(
                vtable4, 76, reinterpret_cast<void *>(&hook_dispatch_rays), original_dispatch_rays);
            if (ok)
            {
                hooked_vtable4_ = vtable4;
                active_command_list4_.store(command_list4.Get(), std::memory_order_release);
            }
        }
    }
    if (ok)
        hooked_vtable_ = vtable;
    return ok;
}

bool d3d12_action_recorder::install_queue_hooks(ID3D12CommandQueue *queue) noexcept
{
    void **vtable = *reinterpret_cast<void ***>(queue);
    if (vtable == nullptr)
        return false;
    if (hooked_queue_vtable_ != nullptr && hooked_queue_vtable_ != vtable)
        return false;

    const bool ok = patch_vtable_slot(
        vtable, 10, reinterpret_cast<void *>(&hook_execute_command_lists),
        original_execute_command_lists);
    const bool signal_ok = patch_vtable_slot(
        vtable, 14, reinterpret_cast<void *>(&hook_queue_signal), original_queue_signal);
    if (ok && signal_ok)
        hooked_queue_vtable_ = vtable;
    return ok && signal_ok;
}

bool d3d12_action_recorder::install_swap_chain_hooks(IDXGISwapChain *swap_chain) noexcept
{
    void **vtable = *reinterpret_cast<void ***>(swap_chain);
    if (vtable == nullptr)
        return false;
    if (hooked_swap_chain_vtable_ != nullptr && hooked_swap_chain_vtable_ != vtable)
        return false;

    const bool ok = patch_vtable_slot(
        vtable, 8, reinterpret_cast<void *>(&hook_present), original_present);
    if (ok)
        hooked_swap_chain_vtable_ = vtable;
    return ok;
}


} // namespace twinmeleon
