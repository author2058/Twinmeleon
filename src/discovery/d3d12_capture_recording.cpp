#include "d3d12_action_recorder_internal.hpp"
#include "win32_file_write.hpp"
#include "../diagnostics/shader_probe_identity.hpp"

#include <algorithm>
#include <cstdio>
#include <new>

namespace twinmeleon
{
namespace
{
using Microsoft::WRL::ComPtr;





const char *action_name(std::uint16_t kind) noexcept
{
    static constexpr const char *names[] = {
        "set_pipeline_state",
        "set_descriptor_heaps",
        "set_compute_root_signature",
        "set_compute_root_descriptor_table",
        "set_compute_root_constant",
        "set_compute_root_constants",
        "set_compute_root_cbv",
        "set_compute_root_srv",
        "set_compute_root_uav",
        "set_graphics_root_signature",
        "set_graphics_root_descriptor_table",
        "set_graphics_root_constant",
        "set_graphics_root_constants",
        "set_graphics_root_cbv",
        "set_graphics_root_srv",
        "set_graphics_root_uav",
        "set_render_targets",
        "draw_instanced",
        "draw_indexed_instanced",
        "dispatch",
        "copy_buffer_region",
        "copy_texture_region",
        "copy_resource",
        "resolve_subresource",
        "transition_barrier",
        "aliasing_barrier",
        "uav_barrier",
        "clear_uav_uint",
        "clear_uav_float",
        "clear_render_target_view",
        "clear_depth_stencil_view",
        "set_marker",
        "begin_event",
        "end_event",
        "close",
        "resource_definition",
        "pipeline_definition",
        "initialize_meta_command",
        "execute_meta_command",
        "meta_command_definition",
        "execute_command_lists",
        "queue_signal",
        "fence_completed",
        "execute_indirect",
        "dispatch_rays",
        "ngx_output",
    };
    return kind < std::size(names) ? names[kind] : "unknown";
}
} // namespace

void d3d12_action_recorder::record_set_pipeline_state(ID3D12PipelineState *pipeline_state) noexcept
{
    std::scoped_lock lock(mutex_);
    append(action_kind::set_pipeline_state, { pipeline_id(pipeline_state) });
}

void d3d12_action_recorder::record_ngx_output(
    ID3D12Resource *resource, std::uint64_t evaluation, std::uint64_t result) noexcept
{
    std::scoped_lock lock(mutex_);
    append(action_kind::ngx_output, { resource_id(resource), evaluation, result });
}

void d3d12_action_recorder::record_set_descriptor_heaps(
    UINT count,
    ID3D12DescriptorHeap *const *descriptor_heaps) noexcept
{
    std::array<std::uint64_t, 16> features = {};
    {
        std::scoped_lock lock(descriptor_mutex_);
        features = descriptor_heap_features_locked(count, descriptor_heaps);
    }
    std::scoped_lock lock(mutex_);
    append(action_kind::set_descriptor_heaps, features);
}

void d3d12_action_recorder::record_set_compute_root_signature(
    ID3D12RootSignature *root_signature) noexcept
{
    std::scoped_lock lock(mutex_);
    if (sweep_list_record *record = current_sweep_list_locked(); record != nullptr)
        record->compute_root_signature = root_signature;
    else
        capture_compute_root_signature_ = root_signature;
    const root_signature_feature_entry *feature = root_signature_feature_locked(root_signature);
    append(
        action_kind::set_compute_root_signature,
        {
            feature != nullptr ? feature->blob_hash : 0,
            feature != nullptr ? feature->blob_size : 0,
        });
}

void d3d12_action_recorder::record_set_compute_root_descriptor_table(
    UINT root_parameter_index,
    D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor) noexcept
{
    record_root_descriptor_table(false, root_parameter_index, base_descriptor);
}

void d3d12_action_recorder::record_root_descriptor_table(
    bool graphics, UINT root_parameter_index,
    D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor) noexcept
{
    std::array<std::uint64_t, 16> features = {};
    std::array<descriptor_probe_entry, 64> candidates = {};
    std::size_t candidate_count = 0;
    {
        std::scoped_lock lock(descriptor_mutex_);
        features = descriptor_table_features_locked(root_parameter_index, base_descriptor);
        std::uint32_t base_index = 0;
        const descriptor_heap_feature_entry *heap =
            descriptor_heap_for_gpu_locked(base_descriptor, base_index);
        if (heap != nullptr)
        {
            features[15] |= 1; // The GPU handle belongs to an observed heap.
            features[5] = base_index;
            features[6] = heap->descriptor_count;
            features[7] = heap->generation;
            if (features[4] != 0)
                features[15] |= 2; // At least one descriptor in the scanned window is known.
            for (std::uint32_t offset = 0;
                 offset < candidates.size() && base_index + offset < heap->descriptor_count;
                 ++offset)
            {
                const D3D12_CPU_DESCRIPTOR_HANDLE handle = {
                    heap->cpu_start + static_cast<std::size_t>(base_index + offset) * heap->increment,
                };
                const descriptor_feature_entry *view = descriptor_feature_for_cpu_locked(handle);
                ID3D12Resource *resource = view != nullptr ? view->resource : nullptr;
                const std::uint8_t kind = view != nullptr ? view->view_kind : 0;
                if (resource == nullptr || (kind != 2 && kind != 3))
                    continue;
                candidates[candidate_count] = {
                    0, root_parameter_index, offset, kind, fnv1a(&resource, sizeof(resource)),
                };
                candidates[candidate_count].source_heap_unknown = view->source_heap_unknown;
                ++candidate_count;
            }
        }
    }
    std::scoped_lock lock(mutex_);
    sweep_list_record *record = current_sweep_list_locked();
    ID3D12RootSignature *signature = graphics
        ? (record != nullptr ? record->graphics_root_signature : capture_graphics_root_signature_)
        : (record != nullptr ? record->compute_root_signature : capture_compute_root_signature_);
    const root_signature_feature_entry *root = root_signature_feature_locked(signature);
    if (root != nullptr)
    {
        features[15] |= 4;
        if (root->layout.state() == d3d12_root_signature_layout::status::complete)
            features[15] |= 8;
    }
    if (candidate_count != 0)
        features[15] |= 16;
    // Sweep-local diagnostics only. Neither this handle nor these flags may
    // become a reusable matcher feature or a saved TWAB token.
    features[14] = base_descriptor.ptr;
    const std::size_t parent_seq = record != nullptr ? record->actions.size() : action_count_;
    append(graphics ? action_kind::set_graphics_root_descriptor_table
                    : action_kind::set_compute_root_descriptor_table, features);
    if (state_.load(std::memory_order_relaxed) != discovery_capture_state::recording)
        return;
    for (std::size_t index = 0; index < candidate_count; ++index)
    {
        const std::size_t existing_count = record != nullptr
            ? record->descriptor_probes.size() : descriptor_probe_count_;
        if (existing_count >= maximum_descriptor_probes)
        {
            if (record != nullptr)
                record->descriptor_probes_truncated = true;
            else
                descriptor_probe_overflow_ = true;
            break;
        }
        candidates[index].parent_seq = parent_seq;
        if (root != nullptr)
        {
            candidates[index].layout_status = root->layout.state();
            candidates[index].range_match = root->layout.classify(
                root_parameter_index, candidates[index].descriptor_offset,
                candidates[index].view_kind);
        }
        if (record != nullptr)
        {
            try
            {
                record->descriptor_probes.push_back(candidates[index]);
            }
            catch (const std::bad_alloc &)
            {
                fail_recording(discovery_capture_failure::action_capacity);
                return;
            }
        }
        else
        {
            descriptor_probes_[descriptor_probe_count_++] = candidates[index];
        }
    }
}

void d3d12_action_recorder::record_set_compute_root_constant(
    UINT root_parameter_index,
    UINT value,
    UINT destination_offset) noexcept
{
    std::scoped_lock lock(mutex_);
    append(action_kind::set_compute_root_constant, { root_parameter_index, destination_offset, value });
}

void d3d12_action_recorder::record_set_compute_root_constants(
    UINT root_parameter_index,
    UINT value_count,
    const void *values,
    UINT destination_offset) noexcept
{
    const std::uint64_t values_hash =
        values != nullptr && value_count > 0 ? fnv1a(values, static_cast<std::size_t>(value_count) * sizeof(UINT)) : 0;
    std::scoped_lock lock(mutex_);
    append(
        action_kind::set_compute_root_constants,
        { root_parameter_index, destination_offset, value_count, values_hash });
}

void d3d12_action_recorder::record_set_compute_root_view(
    std::uint32_t kind,
    UINT root_parameter_index,
    D3D12_GPU_VIRTUAL_ADDRESS) noexcept
{
    std::scoped_lock lock(mutex_);
    const action_kind action_type = kind == 0
        ? action_kind::set_compute_root_cbv
        : (kind == 1 ? action_kind::set_compute_root_srv : action_kind::set_compute_root_uav);
    append(action_type, { root_parameter_index });
}

void d3d12_action_recorder::record_set_graphics_root_signature(
    ID3D12RootSignature *root_signature) noexcept
{
    std::scoped_lock lock(mutex_);
    if (sweep_list_record *record = current_sweep_list_locked(); record != nullptr)
        record->graphics_root_signature = root_signature;
    else
        capture_graphics_root_signature_ = root_signature;
    const root_signature_feature_entry *feature = root_signature_feature_locked(root_signature);
    append(
        action_kind::set_graphics_root_signature,
        {
            feature != nullptr ? feature->blob_hash : 0,
            feature != nullptr ? feature->blob_size : 0,
        });
}

void d3d12_action_recorder::record_set_graphics_root_descriptor_table(
    UINT root_parameter_index,
    D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor) noexcept
{
    record_root_descriptor_table(true, root_parameter_index, base_descriptor);
}

void d3d12_action_recorder::record_set_graphics_root_constant(
    UINT root_parameter_index,
    UINT value,
    UINT destination_offset) noexcept
{
    std::scoped_lock lock(mutex_);
    append(action_kind::set_graphics_root_constant, { root_parameter_index, destination_offset, value });
}

void d3d12_action_recorder::record_set_graphics_root_constants(
    UINT root_parameter_index,
    UINT value_count,
    const void *values,
    UINT destination_offset) noexcept
{
    const std::uint64_t values_hash =
        values != nullptr && value_count > 0 ? fnv1a(values, static_cast<std::size_t>(value_count) * sizeof(UINT)) : 0;
    std::scoped_lock lock(mutex_);
    append(
        action_kind::set_graphics_root_constants,
        { root_parameter_index, destination_offset, value_count, values_hash });
}

void d3d12_action_recorder::record_set_graphics_root_view(
    std::uint32_t kind,
    UINT root_parameter_index,
    D3D12_GPU_VIRTUAL_ADDRESS) noexcept
{
    std::scoped_lock lock(mutex_);
    const action_kind action_type = kind == 0
        ? action_kind::set_graphics_root_cbv
        : (kind == 1 ? action_kind::set_graphics_root_srv : action_kind::set_graphics_root_uav);
    append(action_type, { root_parameter_index });
}

void d3d12_action_recorder::record_set_render_targets(
    UINT render_target_count,
    const D3D12_CPU_DESCRIPTOR_HANDLE *render_targets,
    BOOL single_contiguous_range,
    const D3D12_CPU_DESCRIPTOR_HANDLE *depth_stencil) noexcept
{
    ID3D12Resource *render_target_resource = nullptr;
    ID3D12Resource *depth_stencil_resource = nullptr;
    std::uint64_t render_target_signature = 0;
    std::uint64_t depth_stencil_signature = 0;
    {
        std::scoped_lock lock(descriptor_mutex_);
        if (render_target_count > 0 && render_targets != nullptr)
        {
            render_target_resource = descriptor_resource_locked(render_targets[0]);
            render_target_signature = descriptor_signature_locked(render_targets[0]);
        }
        if (depth_stencil != nullptr)
        {
            depth_stencil_resource = descriptor_resource_locked(*depth_stencil);
            depth_stencil_signature = descriptor_signature_locked(*depth_stencil);
        }
    }

    std::scoped_lock lock(mutex_);
    append(
        action_kind::set_render_targets,
        {
            render_target_count,
            single_contiguous_range != FALSE ? 1ULL : 0ULL,
            resource_id(render_target_resource),
            resource_id(depth_stencil_resource),
            render_target_signature,
            depth_stencil_signature,
        });
}

void d3d12_action_recorder::record_draw_instanced(
    UINT vertex_count,
    UINT instance_count,
    UINT start_vertex,
    UINT start_instance) noexcept
{
    std::scoped_lock lock(mutex_);
    append(action_kind::draw_instanced, { vertex_count, instance_count, start_vertex, start_instance });
}

void d3d12_action_recorder::record_draw_indexed_instanced(
    UINT index_count,
    UINT instance_count,
    UINT start_index,
    INT base_vertex,
    UINT start_instance) noexcept
{
    std::scoped_lock lock(mutex_);
    append(
        action_kind::draw_indexed_instanced,
        {
            index_count,
            instance_count,
            start_index,
            static_cast<std::uint64_t>(static_cast<std::int64_t>(base_vertex)),
            start_instance,
        });
}

void d3d12_action_recorder::record_clear_render_target_view(
    D3D12_CPU_DESCRIPTOR_HANDLE render_target,
    UINT rectangle_count) noexcept
{
    ID3D12Resource *resource = nullptr;
    std::uint64_t signature = 0;
    {
        std::scoped_lock lock(descriptor_mutex_);
        resource = descriptor_resource_locked(render_target);
        signature = descriptor_signature_locked(render_target);
    }
    std::scoped_lock lock(mutex_);
    append(action_kind::clear_render_target_view, { resource_id(resource), rectangle_count, signature });
}

void d3d12_action_recorder::record_clear_depth_stencil_view(
    D3D12_CPU_DESCRIPTOR_HANDLE depth_stencil,
    D3D12_CLEAR_FLAGS flags,
    UINT rectangle_count) noexcept
{
    ID3D12Resource *resource = nullptr;
    std::uint64_t signature = 0;
    {
        std::scoped_lock lock(descriptor_mutex_);
        resource = descriptor_resource_locked(depth_stencil);
        signature = descriptor_signature_locked(depth_stencil);
    }
    std::scoped_lock lock(mutex_);
    append(
        action_kind::clear_depth_stencil_view,
        { resource_id(resource), static_cast<std::uint64_t>(flags), rectangle_count, signature });
}

void d3d12_action_recorder::record_dispatch(UINT x, UINT y, UINT z) noexcept
{
    std::scoped_lock lock(mutex_);
    append(action_kind::dispatch, { x, y, z });
}

void d3d12_action_recorder::record_execute_indirect(
    ID3D12CommandSignature *signature, UINT max_count, ID3D12Resource *arguments,
    UINT64 argument_offset, ID3D12Resource *count_buffer, UINT64 count_offset) noexcept
{
    std::scoped_lock lock(mutex_);
    // Signature identity is diagnostic-only; max_count is not the GPU's actual count.
    append(action_kind::execute_indirect,
        { reinterpret_cast<std::uintptr_t>(signature), max_count,
          resource_id(arguments), argument_offset, resource_id(count_buffer), count_offset });
}

void d3d12_action_recorder::record_dispatch_rays(const D3D12_DISPATCH_RAYS_DESC *description) noexcept
{
    std::scoped_lock lock(mutex_);
    if (description == nullptr)
    {
        append(action_kind::dispatch_rays, {});
        return;
    }
    const auto &d = *description;
    // GPU addresses are local diagnostic facts, not portable resource fingerprints.
    append(action_kind::dispatch_rays,
        { d.Width, d.Height, d.Depth,
          d.RayGenerationShaderRecord.StartAddress, d.RayGenerationShaderRecord.SizeInBytes,
          d.MissShaderTable.StartAddress, d.MissShaderTable.SizeInBytes, d.MissShaderTable.StrideInBytes,
          d.HitGroupTable.StartAddress, d.HitGroupTable.SizeInBytes, d.HitGroupTable.StrideInBytes,
          d.CallableShaderTable.StartAddress, d.CallableShaderTable.SizeInBytes, d.CallableShaderTable.StrideInBytes, 1 });
}

void d3d12_action_recorder::record_copy_buffer_region(
    ID3D12Resource *destination,
    UINT64 destination_offset,
    ID3D12Resource *source,
    UINT64 source_offset,
    UINT64 byte_count) noexcept
{
    std::scoped_lock lock(mutex_);
    append(
        action_kind::copy_buffer_region,
        { resource_id(destination), destination_offset, resource_id(source), source_offset, byte_count });
}

void d3d12_action_recorder::record_copy_texture_region(
    const D3D12_TEXTURE_COPY_LOCATION *destination,
    UINT destination_x,
    UINT destination_y,
    UINT destination_z,
    const D3D12_TEXTURE_COPY_LOCATION *source,
    const D3D12_BOX *source_box) noexcept
{
    std::scoped_lock lock(mutex_);
    const std::uint64_t destination_id = destination != nullptr ? resource_id(destination->pResource) : 0;
    const std::uint64_t source_id = source != nullptr ? resource_id(source->pResource) : 0;
    const std::uint64_t destination_type = destination != nullptr ? destination->Type : 0;
    const std::uint64_t source_type = source != nullptr ? source->Type : 0;
    const std::uint64_t source_box_hash = source_box != nullptr ? fnv1a(source_box, sizeof(*source_box)) : 0;
    append(
        action_kind::copy_texture_region,
        { destination_id, source_id, destination_type, source_type,
          destination_x, destination_y, destination_z, source_box_hash });
}

void d3d12_action_recorder::record_copy_resource(
    ID3D12Resource *destination,
    ID3D12Resource *source) noexcept
{
    std::scoped_lock lock(mutex_);
    append(action_kind::copy_resource, { resource_id(destination), resource_id(source) });
}

void d3d12_action_recorder::record_resolve_subresource(
    ID3D12Resource *destination,
    UINT destination_subresource,
    ID3D12Resource *source,
    UINT source_subresource,
    DXGI_FORMAT format) noexcept
{
    std::scoped_lock lock(mutex_);
    append(
        action_kind::resolve_subresource,
        { resource_id(destination), destination_subresource, resource_id(source), source_subresource,
          static_cast<std::uint64_t>(format) });
}

void d3d12_action_recorder::record_resource_barriers(
    UINT count,
    const D3D12_RESOURCE_BARRIER *barriers) noexcept
{
    std::scoped_lock lock(mutex_);
    if (barriers == nullptr)
        return;
    for (UINT index = 0; index < count; ++index)
    {
        const D3D12_RESOURCE_BARRIER &barrier = barriers[index];
        switch (barrier.Type)
        {
        case D3D12_RESOURCE_BARRIER_TYPE_TRANSITION:
            append(
                action_kind::transition_barrier,
                { resource_id(barrier.Transition.pResource), barrier.Transition.Subresource,
                  static_cast<std::uint64_t>(barrier.Transition.StateBefore),
                  static_cast<std::uint64_t>(barrier.Transition.StateAfter),
                  static_cast<std::uint64_t>(barrier.Flags) });
            break;
        case D3D12_RESOURCE_BARRIER_TYPE_ALIASING:
            append(
                action_kind::aliasing_barrier,
                { resource_id(barrier.Aliasing.pResourceBefore), resource_id(barrier.Aliasing.pResourceAfter),
                  static_cast<std::uint64_t>(barrier.Flags) });
            break;
        case D3D12_RESOURCE_BARRIER_TYPE_UAV:
            append(
                action_kind::uav_barrier,
                { resource_id(barrier.UAV.pResource), static_cast<std::uint64_t>(barrier.Flags) });
            break;
        default:
            break;
        }
    }
}

void d3d12_action_recorder::record_clear_unordered_access(
    bool floating_point,
    D3D12_GPU_DESCRIPTOR_HANDLE,
    D3D12_CPU_DESCRIPTOR_HANDLE,
    ID3D12Resource *resource,
    UINT rectangle_count) noexcept
{
    std::scoped_lock lock(mutex_);
    append(
        floating_point ? action_kind::clear_uav_float : action_kind::clear_uav_uint,
        { resource_id(resource), rectangle_count });
}

void d3d12_action_recorder::record_marker(
    std::uint32_t kind,
    UINT metadata,
    const void *data,
    UINT size) noexcept
{
    const std::uint64_t diagnostic_hash = data != nullptr && size > 0 ? fnv1a(data, size) : 0;
    std::scoped_lock lock(mutex_);
    const action_kind action_type = kind == 0
        ? action_kind::set_marker
        : (kind == 1 ? action_kind::begin_event : action_kind::end_event);
    append(action_type, { metadata, size, diagnostic_hash });
}

void d3d12_action_recorder::record_meta_command(
    bool initialize,
    ID3D12MetaCommand *meta_command,
    const void *parameters,
    SIZE_T parameter_size) noexcept
{
    const std::uint64_t diagnostic_parameter_hash =
        parameters != nullptr && parameter_size > 0 ? fnv1a(parameters, parameter_size) : 0;
    std::scoped_lock lock(mutex_);
    append(
        initialize ? action_kind::initialize_meta_command : action_kind::execute_meta_command,
        { meta_command_id(meta_command), parameter_size, diagnostic_parameter_hash });
}

void d3d12_action_recorder::append(
    action_kind kind,
    const std::array<std::uint64_t, 16> &values) noexcept
{
    if (state_.load(std::memory_order_relaxed) != discovery_capture_state::recording &&
        kind != action_kind::resource_definition && kind != action_kind::pipeline_definition)
    {
        return;
    }
    if (sweep_batch_mode_)
    {
        sweep_list_record *record = current_sweep_list_locked();
        if (record == nullptr)
            return;
        if (record->actions.size() >= maximum_actions)
        {
            fail_recording(discovery_capture_failure::action_capacity);
            return;
        }
        try
        {
            record->actions.push_back({ kind, values });
        }
        catch (const std::bad_alloc &)
        {
            fail_recording(discovery_capture_failure::action_capacity);
        }
        return;
    }
    if (action_count_ >= actions_.size())
    {
        fail_recording(discovery_capture_failure::action_capacity);
        return;
    }
    actions_[action_count_].kind = kind;
    actions_[action_count_].values = values;
    ++action_count_;
}

std::uint32_t d3d12_action_recorder::resource_id(ID3D12Resource *resource) noexcept
{
    if (resource == nullptr)
        return 0;
    const D3D12_RESOURCE_DESC description = resource->GetDesc();
    auto emit_definition = [this, resource, &description](std::uint32_t id) noexcept {
        sweep_list_record *record = current_sweep_list_locked();
        if (record != nullptr &&
            std::find(record->defined_resources.begin(), record->defined_resources.end(), id) !=
                record->defined_resources.end())
            return;
        const D3D12_RESOURCE_DESC &desc = description;
        const std::uint32_t capture_identity = generic_sweep_active_
            ? sweep_resource_id(resource, desc) : 0;
        if (state_.load(std::memory_order_relaxed) == discovery_capture_state::failed)
            return;
        if (record != nullptr)
        {
            try
            {
                record->defined_resources.push_back(id);
            }
            catch (const std::bad_alloc &)
            {
                fail_recording(discovery_capture_failure::resource_capacity);
                return;
            }
        }
        append(
            action_kind::resource_definition,
            {
                id,
                static_cast<std::uint64_t>(desc.Dimension),
                desc.Width,
                desc.Height,
                desc.DepthOrArraySize,
                desc.MipLevels,
                static_cast<std::uint64_t>(desc.Format),
                static_cast<std::uint64_t>(desc.Flags),
                desc.Alignment,
                desc.SampleDesc.Count,
                desc.SampleDesc.Quality,
                static_cast<std::uint64_t>(desc.Layout),
                capture_identity,
                fnv1a(&resource, sizeof(resource)),
            });
    };
    for (std::size_t index = 0; index < resource_count_; ++index)
    {
        if (resources_[index].resource == resource &&
            same_resource_desc(resources_[index].description, description))
        {
            if (sweep_batch_mode_)
                emit_definition(resources_[index].id);
            return resources_[index].id;
        }
    }
    if (resource_count_ >= resources_.size())
    {
        fail_recording(discovery_capture_failure::resource_capacity);
        return 0;
    }

    const std::uint32_t id = static_cast<std::uint32_t>(resource_count_ + 1);
    resources_[resource_count_++] = { resource, id, description };
    emit_definition(id);
    return id;
}

std::uint32_t d3d12_action_recorder::sweep_resource_id(
    ID3D12Resource *resource,
    const D3D12_RESOURCE_DESC &description) noexcept
{
    for (std::size_t index = 0; index < sweep_resource_count_; ++index)
    {
        const sweep_resource_entry &entry = sweep_resources_[index];
        if (entry.resource == resource && same_resource_desc(entry.description, description))
            return entry.id;
    }
    if (sweep_resource_count_ >= sweep_resources_.size())
    {
        fail_recording(discovery_capture_failure::resource_capacity);
        return 0;
    }

    const std::uint32_t id = static_cast<std::uint32_t>(sweep_resource_count_ + 1);
    sweep_resources_[sweep_resource_count_++] = { resource, description, id };
    return id;
}

std::uint32_t d3d12_action_recorder::pipeline_id(ID3D12PipelineState *pipeline_state) noexcept
{
    if (pipeline_state == nullptr)
        return 0;
    auto emit_definition = [this](const pipeline_entry &entry) noexcept {
        if (sweep_list_record *record = current_sweep_list_locked(); record != nullptr)
        {
            if (std::find(record->defined_pipelines.begin(), record->defined_pipelines.end(), entry.id) !=
                record->defined_pipelines.end())
                return;
            try
            {
                record->defined_pipelines.push_back(entry.id);
            }
            catch (const std::bad_alloc &)
            {
                fail_recording(discovery_capture_failure::pipeline_capacity);
                return;
            }
        }
        shader_probe_identity diagnostic_identity;
        UINT identity_size = sizeof(diagnostic_identity);
        if (FAILED(entry.pipeline->GetPrivateData(shader_probe_identity_guid,
                &identity_size, &diagnostic_identity)) || identity_size != sizeof(diagnostic_identity))
            diagnostic_identity = {};
        append(
            action_kind::pipeline_definition,
            {
                entry.id,
                entry.cached_blob_hash,
                entry.cached_blob_size,
                entry.has_cached_blob_hash ? 1ULL : 0ULL,
                entry.pipeline_kind,
                entry.root_signature_hash,
                entry.shader_hash,
                entry.structure_hash,
                diagnostic_identity.pixel_shader_hash,
                diagnostic_identity.vertex_shader_hash,
            });
    };
    for (std::size_t index = 0; index < pipeline_count_; ++index)
    {
        if (pipelines_[index].pipeline == pipeline_state)
        {
            if (sweep_batch_mode_)
                emit_definition(pipelines_[index]);
            return pipelines_[index].id;
        }
    }
    if (pipeline_count_ >= pipelines_.size())
    {
        fail_recording(discovery_capture_failure::pipeline_capacity);
        return 0;
    }

    pipeline_entry entry;
    entry.pipeline = pipeline_state;
    entry.id = static_cast<std::uint32_t>(pipeline_count_ + 1);
    ComPtr<ID3DBlob> cached_blob;
    if (SUCCEEDED(pipeline_state->GetCachedBlob(&cached_blob)) && cached_blob != nullptr)
    {
        entry.cached_blob_size = cached_blob->GetBufferSize();
        entry.cached_blob_hash = fnv1a(cached_blob->GetBufferPointer(), cached_blob->GetBufferSize());
        entry.has_cached_blob_hash = true;
    }
    if (const pipeline_feature_entry *feature = pipeline_feature_locked(pipeline_state);
        feature != nullptr)
    {
        entry.pipeline_kind = feature->pipeline_kind;
        entry.root_signature_hash = feature->root_signature_hash;
        entry.shader_hash = feature->shader_hash;
        entry.structure_hash = feature->structure_hash;
    }
    pipelines_[pipeline_count_++] = entry;
    emit_definition(entry);
    return entry.id;
}

std::uint32_t d3d12_action_recorder::meta_command_id(ID3D12MetaCommand *meta_command) noexcept
{
    if (meta_command == nullptr)
        return 0;
    auto emit_definition = [this](const meta_command_entry &entry) noexcept {
        if (sweep_list_record *record = current_sweep_list_locked(); record != nullptr)
        {
            if (std::find(record->defined_meta_commands.begin(),
                          record->defined_meta_commands.end(), entry.id) !=
                record->defined_meta_commands.end())
                return;
            try
            {
                record->defined_meta_commands.push_back(entry.id);
            }
            catch (const std::bad_alloc &)
            {
                fail_recording(discovery_capture_failure::meta_command_capacity);
                return;
            }
        }
        append(action_kind::meta_command_definition,
               { entry.id, entry.debug_name_hash, entry.has_debug_name_hash ? 1ULL : 0ULL });
    };
    for (std::size_t index = 0; index < meta_command_count_; ++index)
    {
        if (meta_commands_[index].meta_command == meta_command)
        {
            if (sweep_batch_mode_)
                emit_definition(meta_commands_[index]);
            return meta_commands_[index].id;
        }
    }
    if (meta_command_count_ >= meta_commands_.size())
    {
        fail_recording(discovery_capture_failure::meta_command_capacity);
        return 0;
    }

    meta_command_entry entry;
    entry.meta_command = meta_command;
    entry.id = static_cast<std::uint32_t>(meta_command_count_ + 1);
    wchar_t debug_name[512] = {};
    UINT debug_name_size = sizeof(debug_name);
    if (SUCCEEDED(meta_command->GetPrivateData(WKPDID_D3DDebugObjectNameW, &debug_name_size, debug_name)) &&
        debug_name_size > sizeof(wchar_t))
    {
        entry.debug_name_hash = fnv1a(debug_name, debug_name_size);
        entry.has_debug_name_hash = true;
    }
    meta_commands_[meta_command_count_++] = entry;
    emit_definition(entry);
    return entry.id;
}

bool d3d12_action_recorder::write_capture(HRESULT close_result) noexcept
{
    if (output_directory_[0] == L'\0' || frame_id_ == 0)
        return false;

    std::array<wchar_t, 32768> path = {};
    const wchar_t *label = label_ == discovery_capture_label::effect_off ? L"OFF" : L"ON";
    const int path_length = generic_sweep_active_
        ? swprintf_s(
              path.data(), path.size(),
              L"%sTwinmeleon.Discovery.%s.Sweep.%llu.List.%u.Repeat.%u.%llu.jsonl",
              output_directory_.data(), label,
              static_cast<unsigned long long>(generic_sweep_id_),
              captured_sweep_ordinal_, captured_sweep_repetition_,
              static_cast<unsigned long long>(GetTickCount64()))
        : swprintf_s(
              path.data(), path.size(), L"%sTwinmeleon.Discovery.%s.%llu.%llu.jsonl",
              output_directory_.data(), label,
              static_cast<unsigned long long>(frame_id_),
              static_cast<unsigned long long>(GetTickCount64()));
    if (path_length <= 0)
        return false;

    const HANDLE file = CreateFileW(
        path.data(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;

    char line[2048] = {};
    const char *label_utf8 = label_ == discovery_capture_label::effect_off ? "off" : "on";
    int length = generic_sweep_active_
        ? sprintf_s(
              line, sizeof(line),
              "{\"schema\":1,\"api\":\"d3d12\",\"capture\":\"%s\",\"frame_id\":%llu,"
              "\"anchor\":\"generic_command_list_ordinal_sweep\","
              "\"sweep_id\":%llu,\"command_list_ordinal\":%u,\"sweep_repetition\":%u,"
              "\"resource_identity_scope\":\"sweep\","
              "\"resource_identity_must_not_enter_preset\":true,"
              "\"descriptor_table_diagnostics\":\"v5=heap_index,v6=heap_size,v7=heap_generation,v14=process_local_gpu_handle,v15=observation_flags\","
              "\"diagnostic_handles_must_not_enter_preset\":true,"
              "\"reusable_matcher_must_ignore_anchor\":true,\"action_count\":%zu}\r\n",
              label_utf8, static_cast<unsigned long long>(frame_id_),
              static_cast<unsigned long long>(generic_sweep_id_),
              captured_sweep_ordinal_, captured_sweep_repetition_,
              action_count_ + descriptor_probe_count_)
        : sprintf_s(
              line, sizeof(line),
              "{\"schema\":1,\"api\":\"d3d12\",\"capture\":\"%s\",\"frame_id\":%llu,"
              "\"anchor\":\"%s\","
              "\"reusable_matcher_must_ignore_anchor\":true,\"action_count\":%zu}\r\n",
              label_utf8, static_cast<unsigned long long>(frame_id_),
              oracle_anchor_ ? "oracle_after_upscaler_before_target_effect" : "generic_command_list_reset",
              action_count_ + descriptor_probe_count_);
    bool ok = length > 0 && write_all(file, line, static_cast<std::size_t>(length));

    for (std::size_t index = 0; ok && index < action_count_; ++index)
    {
        const action &item = actions_[index];
        length = sprintf_s(
            line, sizeof(line),
            "{\"seq\":%zu,\"op\":\"%s\",\"v\":[%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
            "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu]}\r\n",
            index,
            action_name(static_cast<std::uint16_t>(item.kind)),
            static_cast<unsigned long long>(item.values[0]),
            static_cast<unsigned long long>(item.values[1]),
            static_cast<unsigned long long>(item.values[2]),
            static_cast<unsigned long long>(item.values[3]),
            static_cast<unsigned long long>(item.values[4]),
            static_cast<unsigned long long>(item.values[5]),
            static_cast<unsigned long long>(item.values[6]),
            static_cast<unsigned long long>(item.values[7]),
            static_cast<unsigned long long>(item.values[8]),
            static_cast<unsigned long long>(item.values[9]),
            static_cast<unsigned long long>(item.values[10]),
            static_cast<unsigned long long>(item.values[11]),
            static_cast<unsigned long long>(item.values[12]),
            static_cast<unsigned long long>(item.values[13]),
            static_cast<unsigned long long>(item.values[14]),
            static_cast<unsigned long long>(item.values[15]));
        ok = length > 0 && write_all(file, line, static_cast<std::size_t>(length));
    }

    for (std::size_t index = 0; ok && index < descriptor_probe_count_; ++index)
    {
        const descriptor_probe_entry &probe = descriptor_probes_[index];
        length = sprintf_s(
            line, sizeof(line),
            "{\"seq\":%zu,\"op\":\"descriptor_candidate\",\"v\":[%zu,%u,%u,%u,%llu,%u,%u,%u]}\r\n",
            action_count_ + index, probe.parent_seq, probe.root_parameter,
            probe.descriptor_offset, static_cast<unsigned int>(probe.view_kind),
            static_cast<unsigned long long>(probe.resource_identity),
            static_cast<unsigned int>(probe.range_match),
            static_cast<unsigned int>(probe.layout_status),
            probe.source_heap_unknown ? 1U : 0U);
        ok = length > 0 && write_all(file, line, static_cast<std::size_t>(length));
    }

    if (ok)
    {
        std::size_t observed_descriptor_heaps = 0;
        std::size_t observed_descriptors = 0;
        {
            std::scoped_lock descriptor_lock(descriptor_mutex_);
            observed_descriptor_heaps = descriptor_heap_feature_count_;
            observed_descriptors = descriptor_feature_count_;
        }
        length = sprintf_s(
            line, sizeof(line),
            "{\"complete\":true,\"close_hresult\":%u,\"resource_count\":%zu,\"pipeline_count\":%zu,"
            "\"meta_command_count\":%zu,\"observed_root_signatures\":%zu,"
            "\"observed_descriptor_heaps\":%zu,\"observed_descriptors\":%zu,"
            "\"descriptor_candidate_count\":%zu,\"descriptor_candidates_truncated\":%u}\r\n",
            static_cast<unsigned int>(close_result), resource_count_, pipeline_count_, meta_command_count_,
            root_signature_feature_count_, observed_descriptor_heaps, observed_descriptors,
            descriptor_probe_count_, descriptor_probe_overflow_ ? 1U : 0U);
        ok = length > 0 && write_all(file, line, static_cast<std::size_t>(length));
    }
    CloseHandle(file);
    return ok;
}

bool d3d12_action_recorder::write_sweep_list(const sweep_list_record &record) noexcept
{
    std::array<wchar_t, 32768> path = {};
    std::size_t root_count = 0;
    std::size_t resource_count = 0;
    std::size_t pipeline_count = 0;
    std::size_t meta_count = 0;
    const char *label_utf8 = nullptr;
    {
        std::scoped_lock lock(mutex_);
        if (output_directory_[0] == L'\0')
            return false;
        const wchar_t *label = label_ == discovery_capture_label::effect_off ? L"OFF" : L"ON";
        const int path_length = swprintf_s(
            path.data(), path.size(),
            L"%sTwinmeleon.Discovery.%s.Sweep.%llu.List.%u.Repeat.%u.%llu.jsonl",
            output_directory_.data(), label,
            static_cast<unsigned long long>(record.sweep_id), record.list_ordinal,
            record.frame_ordinal, static_cast<unsigned long long>(record.frame_id));
        if (path_length <= 0)
            return false;
        label_utf8 = label_ == discovery_capture_label::effect_off ? "off" : "on";
        root_count = root_signature_feature_count_;
        resource_count = resource_count_;
        pipeline_count = pipeline_count_;
        meta_count = meta_command_count_;
    }

    const HANDLE file = CreateFileW(
        path.data(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;

    char line[2048] = {};
    int length = sprintf_s(
        line, sizeof(line),
        "{\"schema\":1,\"api\":\"d3d12\",\"capture\":\"%s\",\"frame_id\":%llu,"
        "\"anchor\":\"generic_frame_list_batch\",\"sweep_id\":%llu,"
        "\"command_list_ordinal\":%u,\"sweep_repetition\":%u,"
        "\"submission_verified\":true,\"gpu_completion_verified\":false,"
        "\"submission_intervals\":\"execute_command_lists v6=queue_identity,v7=thread_id,v8=begin,v9=end; overlapping intervals are unordered\","
        "\"resource_identity_scope\":\"sweep\","
        "\"resource_identity_must_not_enter_preset\":true,"
        "\"descriptor_table_diagnostics\":\"v5=heap_index,v6=heap_size,v7=heap_generation,v14=process_local_gpu_handle,v15=observation_flags\","
        "\"diagnostic_handles_must_not_enter_preset\":true,"
        "\"reusable_matcher_must_ignore_anchor\":true,\"action_count\":%zu}\r\n",
        label_utf8, static_cast<unsigned long long>(record.frame_id),
        static_cast<unsigned long long>(record.sweep_id), record.list_ordinal,
        record.frame_ordinal, record.actions.size() + record.descriptor_probes.size());
    bool ok = length > 0 && write_all(file, line, static_cast<std::size_t>(length));
    for (std::size_t index = 0; ok && index < record.actions.size(); ++index)
    {
        const action &item = record.actions[index];
        length = sprintf_s(
            line, sizeof(line),
            "{\"seq\":%zu,\"op\":\"%s\",\"v\":[%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
            "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu]}\r\n",
            index, action_name(static_cast<std::uint16_t>(item.kind)),
            static_cast<unsigned long long>(item.values[0]),
            static_cast<unsigned long long>(item.values[1]),
            static_cast<unsigned long long>(item.values[2]),
            static_cast<unsigned long long>(item.values[3]),
            static_cast<unsigned long long>(item.values[4]),
            static_cast<unsigned long long>(item.values[5]),
            static_cast<unsigned long long>(item.values[6]),
            static_cast<unsigned long long>(item.values[7]),
            static_cast<unsigned long long>(item.values[8]),
            static_cast<unsigned long long>(item.values[9]),
            static_cast<unsigned long long>(item.values[10]),
            static_cast<unsigned long long>(item.values[11]),
            static_cast<unsigned long long>(item.values[12]),
            static_cast<unsigned long long>(item.values[13]),
            static_cast<unsigned long long>(item.values[14]),
            static_cast<unsigned long long>(item.values[15]));
        ok = length > 0 && write_all(file, line, static_cast<std::size_t>(length));
    }
    for (std::size_t index = 0; ok && index < record.descriptor_probes.size(); ++index)
    {
        const descriptor_probe_entry &probe = record.descriptor_probes[index];
        length = sprintf_s(
            line, sizeof(line),
            "{\"seq\":%zu,\"op\":\"descriptor_candidate\",\"v\":[%zu,%u,%u,%u,%llu,%u,%u,%u]}\r\n",
            record.actions.size() + index, probe.parent_seq, probe.root_parameter,
            probe.descriptor_offset, static_cast<unsigned int>(probe.view_kind),
            static_cast<unsigned long long>(probe.resource_identity),
            static_cast<unsigned int>(probe.range_match),
            static_cast<unsigned int>(probe.layout_status),
            probe.source_heap_unknown ? 1U : 0U);
        ok = length > 0 && write_all(file, line, static_cast<std::size_t>(length));
    }
    if (ok)
    {
        std::size_t observed_descriptor_heaps = 0;
        std::size_t observed_srvs = 0;
        std::size_t observed_uavs = 0;
        std::uint64_t device_vtable_matches = 0;
        std::uint64_t device_vtable_mismatches = 0;
        std::uint64_t srv_create_calls = 0;
        std::uint64_t uav_create_calls = 0;
        std::uint64_t descriptor_copy_calls = 0;
        {
            std::scoped_lock descriptor_lock(descriptor_mutex_);
            observed_descriptor_heaps = descriptor_heap_feature_count_;
            device_vtable_matches = bound_heap_device_vtable_matches_;
            device_vtable_mismatches = bound_heap_device_vtable_mismatches_;
            srv_create_calls = observed_srv_create_calls_;
            uav_create_calls = observed_uav_create_calls_;
            descriptor_copy_calls = observed_descriptor_copy_calls_;
            for (const descriptor_feature_entry &entry : descriptor_features_)
            {
                if (entry.state != 1)
                    continue;
                if (entry.view_kind == 2) ++observed_srvs;
                if (entry.view_kind == 3) ++observed_uavs;
            }
        }
        std::size_t compute_table_count = 0;
        std::size_t compute_tables_without_heap = 0;
        std::size_t compute_tables_without_observed_view = 0;
        std::size_t compute_tables_without_root_layout = 0;
        for (const action &item : record.actions)
        {
            if (item.kind != action_kind::set_compute_root_descriptor_table)
                continue;
            ++compute_table_count;
            const std::uint64_t flags = item.values[15];
            if ((flags & 1) == 0) ++compute_tables_without_heap;
            if ((flags & 2) == 0) ++compute_tables_without_observed_view;
            if ((flags & 8) == 0) ++compute_tables_without_root_layout;
        }
        length = sprintf_s(
            line, sizeof(line),
            "{\"complete\":true,\"close_hresult\":%u,\"resource_count\":%zu,"
            "\"pipeline_count\":%zu,\"meta_command_count\":%zu,"
            "\"observed_root_signatures\":%zu,\"descriptor_candidate_count\":%zu,"
            "\"descriptor_candidates_truncated\":%u,\"compute_table_count\":%zu,"
            "\"observed_descriptor_heaps\":%zu,\"observed_srvs\":%zu,\"observed_uavs\":%zu,"
            "\"bound_heap_device_vtable_matches\":%llu,\"bound_heap_device_vtable_mismatches\":%llu,"
            "\"observed_srv_create_calls\":%llu,\"observed_uav_create_calls\":%llu,"
            "\"observed_descriptor_copy_calls\":%llu,"
            "\"compute_tables_without_heap\":%zu,"
            "\"compute_tables_without_observed_view\":%zu,"
            "\"compute_tables_without_root_layout\":%zu}\r\n",
            static_cast<unsigned int>(record.close_result), resource_count, pipeline_count,
            meta_count, root_count, record.descriptor_probes.size(),
            record.descriptor_probes_truncated ? 1U : 0U,
            compute_table_count, observed_descriptor_heaps, observed_srvs, observed_uavs,
            static_cast<unsigned long long>(device_vtable_matches),
            static_cast<unsigned long long>(device_vtable_mismatches),
            static_cast<unsigned long long>(srv_create_calls),
            static_cast<unsigned long long>(uav_create_calls),
            static_cast<unsigned long long>(descriptor_copy_calls),
            compute_tables_without_heap,
            compute_tables_without_observed_view, compute_tables_without_root_layout);
        ok = length > 0 && write_all(file, line, static_cast<std::size_t>(length));
    }
    CloseHandle(file);
    return ok;
}

d3d12_action_recorder::sweep_list_record *
d3d12_action_recorder::current_sweep_list_locked() noexcept
{
    if (!sweep_batch_mode_ || sweep_recording_list_on_thread == nullptr)
        return nullptr;
    for (auto &entry : sweep_active_lists_)
    {
        if (entry != nullptr && entry->command_list == sweep_recording_list_on_thread)
            return entry.get();
    }
    return nullptr;
}

const d3d12_action_recorder::sweep_list_record *
d3d12_action_recorder::current_sweep_list_locked() const noexcept
{
    if (!sweep_batch_mode_ || sweep_recording_list_on_thread == nullptr)
        return nullptr;
    for (const auto &entry : sweep_active_lists_)
    {
        if (entry != nullptr && entry->command_list == sweep_recording_list_on_thread)
            return entry.get();
    }
    return nullptr;
}

void d3d12_action_recorder::enqueue_sweep_list_locked(
    std::unique_ptr<sweep_list_record> record) noexcept
{
    {
        std::scoped_lock lock(sweep_writer_mutex_);
        if (sweep_write_count_ == sweep_write_queue_.size())
        {
            fail_recording(discovery_capture_failure::action_capacity);
            return;
        }
        sweep_write_queue_[sweep_write_tail_] = std::move(record);
        sweep_write_tail_ = (sweep_write_tail_ + 1) % sweep_write_queue_.size();
        ++sweep_write_count_;
    }
    sweep_writer_condition_.notify_one();
}

void d3d12_action_recorder::finish_sweep_if_ready_locked() noexcept
{
    if (!sweep_batch_mode_ ||
        state_.load(std::memory_order_relaxed) != discovery_capture_state::recording ||
        !sweep_collecting_done_ ||
        sweep_written_lists_ != sweep_recorded_lists_)
        return;
    for (const auto &entry : sweep_active_lists_)
    {
        if (entry != nullptr)
            return;
    }
    for (const auto &entry : sweep_closed_lists_)
    {
        if (entry != nullptr)
            return;
    }
    // Only submitted lists belong to the executed frame. Reset-only lists
    // are reported as skipped, but do not invalidate the submitted capture.
    if (sweep_submitted_lists_ == 0)
    {
        failure_ = discovery_capture_failure::incomplete_lists;
        state_.store(discovery_capture_state::failed, std::memory_order_release);
    }
    else
    {
        failure_ = discovery_capture_failure::none;
        state_.store(discovery_capture_state::captured, std::memory_order_release);
    }
    sweep_batch_mode_ = false;
    generic_sweep_active_ = false;
}

void d3d12_action_recorder::sweep_writer_loop() noexcept
{
    for (;;)
    {
        std::unique_ptr<sweep_list_record> record;
        {
            std::unique_lock lock(sweep_writer_mutex_);
            sweep_writer_condition_.wait(lock, [this] {
                return sweep_writer_stop_ || sweep_write_count_ != 0;
            });
            if (sweep_write_count_ == 0 && sweep_writer_stop_)
                return;
            record = std::move(sweep_write_queue_[sweep_write_head_]);
            sweep_write_head_ = (sweep_write_head_ + 1) % sweep_write_queue_.size();
            --sweep_write_count_;
        }
        const bool written = record != nullptr && write_sweep_list(*record);
        std::scoped_lock lock(mutex_);
        if (!written)
        {
            failure_ = discovery_capture_failure::output_write;
            state_.store(discovery_capture_state::failed, std::memory_order_release);
            continue;
        }
        ++sweep_written_lists_;
        finish_sweep_if_ready_locked();
    }
}

void d3d12_action_recorder::fail_recording(discovery_capture_failure failure) noexcept
{
    failure_ = failure;
    active_command_list_.store(nullptr, std::memory_order_release);
    active_command_list4_.store(nullptr, std::memory_order_release);
    closed_command_list_ = nullptr;
    submitted_queue_.Reset();
    completion_fence_.Reset();
    completion_value_ = 0;
    state_.store(discovery_capture_state::failed, std::memory_order_release);
}
} // namespace twinmeleon
