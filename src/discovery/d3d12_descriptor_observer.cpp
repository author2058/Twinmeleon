#include "d3d12_action_recorder_internal.hpp"
#include "d3d12_root_signature_metadata.hpp"
#include "../diagnostics/runtime_cost_probe.hpp"

#include <algorithm>

namespace twinmeleon
{

bool d3d12_action_recorder::diagnostic_descriptor_table(D3D12_GPU_DESCRIPTOR_HANDLE table,
    D3D12_CPU_DESCRIPTOR_HANDLE &cpu, UINT &remaining, UINT &increment,
    D3D12_DESCRIPTOR_HEAP_TYPE &type) const noexcept
{
    std::scoped_lock lock(descriptor_mutex_);
    UINT index = 0;
    const auto *heap = descriptor_heap_for_gpu_locked(table, index);
    if (!heap) return false;
    cpu.ptr = heap->cpu_start + static_cast<SIZE_T>(index) * heap->increment;
    remaining = heap->descriptor_count - index;
    increment = heap->increment;
    type = heap->type;
    return true;
}

d3d12_root_signature_layout d3d12_action_recorder::diagnostic_root_layout(ID3D12RootSignature *root) const noexcept
{
    std::scoped_lock lock(mutex_);
    const auto *entry = root_signature_feature_locked(root);
    return d3d12_root_signature_metadata::ResolveTables(root,
        entry ? entry->layout : d3d12_root_signature_layout{});
}

std::pair<std::size_t,std::size_t> d3d12_action_recorder::diagnostic_root_catalog_size() const noexcept
{
    std::scoped_lock lock(mutex_);
    return {root_signature_feature_count_,root_signature_features_.size()};
}

ID3D12Resource *d3d12_action_recorder::diagnostic_shader_resource(
    D3D12_GPU_DESCRIPTOR_HANDLE table, std::uint32_t offset,
    D3D12_CPU_DESCRIPTOR_HANDLE &observed_cpu) const noexcept
{
    std::scoped_lock lock(descriptor_mutex_);
    observed_cpu = {};
    std::uint32_t index = 0;
    const auto *heap = descriptor_heap_for_gpu_locked(table, index);
    if (heap == nullptr || index >= heap->descriptor_count || offset >= heap->descriptor_count - index)
        return nullptr;
    observed_cpu.ptr = heap->cpu_start + static_cast<std::size_t>(index + offset) * heap->increment;
    const auto *entry = descriptor_feature_for_cpu_locked(observed_cpu);
    return entry != nullptr && entry->view_kind == 2 ? entry->resource : nullptr;
}

void d3d12_action_recorder::observe_root_signature_created(
    ID3D12RootSignature *root_signature,
    const void *serialized_blob,
    SIZE_T blob_length) noexcept
{
    if (root_signature == nullptr)
        return;
    const std::uint64_t blob_hash = serialized_blob != nullptr && blob_length > 0
        ? fnv1a(serialized_blob, blob_length)
        : 0;
    d3d12_root_signature_layout layout;
    if (serialized_blob != nullptr && blob_length > 0)
    {
        ComPtr<ID3D12VersionedRootSignatureDeserializer> deserializer;
        if (FAILED(D3D12CreateVersionedRootSignatureDeserializer(
                serialized_blob, blob_length, IID_PPV_ARGS(&deserializer))))
        {
            layout = d3d12_root_signature_layout::with_status(
                d3d12_root_signature_layout::status::deserialize_failed);
        }
        else if (const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *description =
                     deserializer->GetUnconvertedRootSignatureDesc(); description != nullptr)
        {
            if (description->Version == D3D_ROOT_SIGNATURE_VERSION_1_0)
                layout = d3d12_root_signature_layout::from_parameters(
                    description->Desc_1_0.pParameters, description->Desc_1_0.NumParameters);
            else if (description->Version == D3D_ROOT_SIGNATURE_VERSION_1_1)
                layout = d3d12_root_signature_layout::from_parameters(
                    description->Desc_1_1.pParameters, description->Desc_1_1.NumParameters);
            else
                layout = d3d12_root_signature_layout::with_status(
                    d3d12_root_signature_layout::status::unsupported_version);
        }
        else
        {
            layout = d3d12_root_signature_layout::with_status(
                d3d12_root_signature_layout::status::deserialize_failed);
        }
    }
    std::scoped_lock lock(mutex_);
    for (std::size_t index = 0; index < root_signature_feature_count_; ++index)
    {
        if (root_signature_features_[index].root_signature == root_signature)
        {
            root_signature_features_[index].blob_hash = blob_hash;
            root_signature_features_[index].blob_size = blob_length;
            root_signature_features_[index].layout = layout;
            return;
        }
    }
    if (root_signature_feature_count_ < root_signature_features_.size())
    {
        root_signature_features_[root_signature_feature_count_++] = {
            root_signature, blob_hash, blob_length, layout,
        };
    }
}

const d3d12_action_recorder::root_signature_feature_entry *
d3d12_action_recorder::root_signature_feature_locked(
    ID3D12RootSignature *root_signature) const noexcept
{
    for (std::size_t index = 0; index < root_signature_feature_count_; ++index)
    {
        if (root_signature_features_[index].root_signature == root_signature)
            return &root_signature_features_[index];
    }
    return nullptr;
}

void d3d12_action_recorder::observe_compute_pipeline_created(
    ID3D12PipelineState *pipeline_state,
    const D3D12_COMPUTE_PIPELINE_STATE_DESC &description) noexcept
{
    if (pipeline_state == nullptr)
        return;
    std::scoped_lock lock(mutex_);
    const root_signature_feature_entry *root =
        root_signature_feature_locked(description.pRootSignature);
    const pipeline_feature_entry value = {
        pipeline_state,
        1,
        root != nullptr ? root->blob_hash : 0,
        shader_bytecode_hash(description.CS),
        compute_pipeline_structure_hash(description),
    };
    for (std::size_t index = 0; index < pipeline_feature_count_; ++index)
    {
        if (pipeline_features_[index].pipeline == pipeline_state)
        {
            pipeline_features_[index] = value;
            return;
        }
    }
    if (pipeline_feature_count_ < pipeline_features_.size())
        pipeline_features_[pipeline_feature_count_++] = value;
}

void d3d12_action_recorder::observe_graphics_pipeline_created(
    ID3D12PipelineState *pipeline_state,
    const D3D12_GRAPHICS_PIPELINE_STATE_DESC &description) noexcept
{
    if (pipeline_state == nullptr)
        return;
    std::scoped_lock lock(mutex_);
    const root_signature_feature_entry *root =
        root_signature_feature_locked(description.pRootSignature);
    const pipeline_feature_entry value = {
        pipeline_state,
        2,
        root != nullptr ? root->blob_hash : 0,
        graphics_shader_hash(description),
        graphics_pipeline_structure_hash(description),
    };
    for (std::size_t index = 0; index < pipeline_feature_count_; ++index)
    {
        if (pipeline_features_[index].pipeline == pipeline_state)
        {
            pipeline_features_[index] = value;
            return;
        }
    }
    if (pipeline_feature_count_ < pipeline_features_.size())
        pipeline_features_[pipeline_feature_count_++] = value;
}

const d3d12_action_recorder::pipeline_feature_entry *
d3d12_action_recorder::pipeline_feature_locked(
    ID3D12PipelineState *pipeline_state) const noexcept
{
    for (std::size_t index = 0; index < pipeline_feature_count_; ++index)
    {
        if (pipeline_features_[index].pipeline == pipeline_state)
            return &pipeline_features_[index];
    }
    return nullptr;
}

void d3d12_action_recorder::observe_descriptor_heap_created(
    ID3D12Device *device,
    ID3D12DescriptorHeap *descriptor_heap,
    bool newly_created) noexcept
{
    if (device == nullptr || descriptor_heap == nullptr)
        return;
    const D3D12_DESCRIPTOR_HEAP_DESC desc = descriptor_heap->GetDesc();
    descriptor_heap_feature_entry value;
    value.heap = descriptor_heap;
    value.type = desc.Type;
    value.descriptor_count = desc.NumDescriptors;
    value.increment = device->GetDescriptorHandleIncrementSize(desc.Type);
    value.flags = static_cast<std::uint32_t>(desc.Flags);
    value.node_mask = desc.NodeMask;
    value.cpu_start = descriptor_heap->GetCPUDescriptorHandleForHeapStart().ptr;
    if ((desc.Flags & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE) != 0)
        value.gpu_start = descriptor_heap->GetGPUDescriptorHandleForHeapStart().ptr;

    descriptor_table_probe::lock lock(descriptor_mutex_);
    for (std::size_t index = 0; index < descriptor_heap_feature_count_; ++index)
    {
        const descriptor_heap_feature_entry &known = descriptor_heap_features_[index];
        const std::size_t known_span =
            static_cast<std::size_t>(known.increment) * known.descriptor_count;
        const std::size_t value_span =
            static_cast<std::size_t>(value.increment) * value.descriptor_count;
        const bool cpu_ranges_overlap = known_span != 0 && value_span != 0 &&
            known.cpu_start < value.cpu_start + value_span &&
            value.cpu_start < known.cpu_start + known_span;
        if (known.heap == descriptor_heap || cpu_ranges_overlap)
        {
            // Binding an already-observed heap must not invalidate all descriptors
            // in that heap by advancing its generation.
            if (!newly_created && known.heap == descriptor_heap &&
                known.cpu_start == value.cpu_start && known.gpu_start == value.gpu_start &&
                known.descriptor_count == value.descriptor_count &&
                known.increment == value.increment && known.flags == value.flags)
                return;
            value.generation = known.generation + 1;
            if (value.generation == 0)
                value.generation = 1;
            descriptor_heap_features_[index] = value;
            return;
        }
    }
    if (descriptor_heap_feature_count_ < descriptor_heap_features_.size())
        descriptor_heap_features_[descriptor_heap_feature_count_++] = value;
}

void d3d12_action_recorder::observe_descriptor_heaps_bound(
    UINT count,
    ID3D12DescriptorHeap *const *descriptor_heaps) noexcept
{
    if (descriptor_heaps == nullptr)
        return;
    for (UINT index = 0; index < count; ++index)
    {
        ID3D12DescriptorHeap *heap = descriptor_heaps[index];
        if (heap == nullptr)
            continue;
        {
    descriptor_table_probe::lock lock(descriptor_mutex_);
            const auto known = std::find_if(descriptor_heap_features_.begin(),
                descriptor_heap_features_.begin() + descriptor_heap_feature_count_,
                [heap](const descriptor_heap_feature_entry &entry) { return entry.heap == heap; });
            if (known != descriptor_heap_features_.begin() + descriptor_heap_feature_count_)
                continue;
        }
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        if (SUCCEEDED(heap->GetDevice(IID_PPV_ARGS(&device))) && device != nullptr)
        {
            {
                std::scoped_lock lock(descriptor_mutex_);
                if (*reinterpret_cast<void ***>(device.Get()) == hooked_device_vtable_)
                    ++bound_heap_device_vtable_matches_;
                else
                    ++bound_heap_device_vtable_mismatches_;
            }
            observe_descriptor_heap_created(device.Get(), heap, false);
        }
    }
}

const d3d12_action_recorder::descriptor_heap_feature_entry *
d3d12_action_recorder::descriptor_heap_for_cpu_locked(
    D3D12_CPU_DESCRIPTOR_HANDLE handle,
    std::uint32_t &index) const noexcept
{
    descriptor_table_probe probe_stats(2);
    for (std::size_t heap_index = 0; heap_index < descriptor_heap_feature_count_; ++heap_index)
    {
        probe_stats.steps = heap_index + 1;
        const descriptor_heap_feature_entry &heap = descriptor_heap_features_[heap_index];
        if (heap.increment == 0 || handle.ptr < heap.cpu_start)
            continue;
        const std::size_t delta = handle.ptr - heap.cpu_start;
        if (delta % heap.increment != 0)
            continue;
        const std::size_t candidate = delta / heap.increment;
        if (candidate >= heap.descriptor_count)
            continue;
        index = static_cast<std::uint32_t>(candidate);
        return &heap;
    }
    probe_stats.outcome = 1;
    return nullptr;
}

d3d12_action_recorder::descriptor_heap_feature_entry *
d3d12_action_recorder::descriptor_heap_for_cpu_locked(
    D3D12_CPU_DESCRIPTOR_HANDLE handle,
    std::uint32_t &index) noexcept
{
    descriptor_table_probe probe_stats(2);
    for (std::size_t heap_index = 0; heap_index < descriptor_heap_feature_count_; ++heap_index)
    {
        probe_stats.steps = heap_index + 1;
        descriptor_heap_feature_entry &heap = descriptor_heap_features_[heap_index];
        if (heap.increment == 0 || handle.ptr < heap.cpu_start)
            continue;
        const std::size_t delta = handle.ptr - heap.cpu_start;
        if (delta % heap.increment != 0)
            continue;
        const std::size_t candidate = delta / heap.increment;
        if (candidate >= heap.descriptor_count)
            continue;
        index = static_cast<std::uint32_t>(candidate);
        return &heap;
    }
    probe_stats.outcome = 1;
    return nullptr;
}

const d3d12_action_recorder::descriptor_heap_feature_entry *
d3d12_action_recorder::descriptor_heap_for_gpu_locked(
    D3D12_GPU_DESCRIPTOR_HANDLE handle,
    std::uint32_t &index) const noexcept
{
    descriptor_table_probe probe_stats(3);
    for (std::size_t heap_index = 0; heap_index < descriptor_heap_feature_count_; ++heap_index)
    {
        probe_stats.steps = heap_index + 1;
        const descriptor_heap_feature_entry &heap = descriptor_heap_features_[heap_index];
        if (heap.increment == 0 || heap.gpu_start == 0 || handle.ptr < heap.gpu_start)
            continue;
        const std::uint64_t delta = handle.ptr - heap.gpu_start;
        if (delta % heap.increment != 0)
            continue;
        const std::uint64_t candidate = delta / heap.increment;
        if (candidate >= heap.descriptor_count)
            continue;
        index = static_cast<std::uint32_t>(candidate);
        return &heap;
    }
    probe_stats.outcome = 1;
    return nullptr;
}

const d3d12_action_recorder::descriptor_feature_entry *
d3d12_action_recorder::descriptor_feature_for_cpu_locked(
    D3D12_CPU_DESCRIPTOR_HANDLE handle) const noexcept
{
    runtime_cost_probe cost(runtime_cost_stage::descriptor_lookup, true);
    descriptor_table_probe probe_stats(0);
    std::uint32_t descriptor_index = 0;
    const descriptor_heap_feature_entry *heap =
        descriptor_heap_for_cpu_locked(handle, descriptor_index);
    const auto descriptor_feature_bucket_count = descriptor_features_.size();
    std::size_t hash = handle.ptr;
    hash ^= hash >> 33;
    hash *= static_cast<std::size_t>(0xff51afd7ed558ccdULL);
    hash ^= hash >> 33;
    std::size_t bucket = hash & (descriptor_feature_bucket_count - 1);
    for (std::size_t probe = 0; probe < descriptor_feature_bucket_count; ++probe)
    {
        probe_stats.steps = probe + 1;
        const descriptor_feature_entry &entry = descriptor_features_[bucket];
        if (entry.state == 0)
        {
            probe_stats.outcome = 1;
            return nullptr;
        }
        if (entry.state == 1 && entry.cpu_handle == handle.ptr)
        {
            if (heap != nullptr)
            {
                probe_stats.outcome = ((entry.heap == heap->heap && entry.heap_generation == heap->generation) ||
                    (entry.heap == nullptr && entry.source_heap_unknown)) ? 0 : 2;
                return ((entry.heap == heap->heap && entry.heap_generation == heap->generation) ||
                    (entry.heap == nullptr && entry.source_heap_unknown)) ? &entry : nullptr;
            }
            probe_stats.outcome = 3;
            return entry.heap == nullptr ? &entry : nullptr;
        }
        bucket = (bucket + 1) & (descriptor_feature_bucket_count - 1);
    }
    probe_stats.outcome = 4;
    return nullptr;
}

std::uint64_t d3d12_action_recorder::descriptor_signature_locked(
    D3D12_CPU_DESCRIPTOR_HANDLE handle) const noexcept
{
    const descriptor_feature_entry *entry = descriptor_feature_for_cpu_locked(handle);
    return entry != nullptr ? entry->signature : 0;
}

ID3D12Resource *d3d12_action_recorder::descriptor_resource_locked(
    D3D12_CPU_DESCRIPTOR_HANDLE handle) const noexcept
{
    const descriptor_feature_entry *entry = descriptor_feature_for_cpu_locked(handle);
    return entry != nullptr ? entry->resource : nullptr;
}

std::uint8_t d3d12_action_recorder::descriptor_kind_locked(
    D3D12_CPU_DESCRIPTOR_HANDLE handle) const noexcept
{
    const descriptor_feature_entry *entry = descriptor_feature_for_cpu_locked(handle);
    return entry != nullptr ? entry->view_kind : 0;
}

void d3d12_action_recorder::set_descriptor_signature_locked(
    D3D12_CPU_DESCRIPTOR_HANDLE destination,
    std::uint64_t signature,
    ID3D12Resource *resource,
    std::uint8_t view_kind,
    bool source_heap_unknown) noexcept
{
    runtime_cost_probe cost(runtime_cost_stage::descriptor_write, true);
    descriptor_table_probe probe_stats(1);
    if (probe_stats.sampled)
        descriptor_table_probe::occupancy(descriptor_feature_count_, 0, descriptor_heap_feature_count_, descriptor_features_.size());
    std::uint32_t descriptor_index = 0;
    descriptor_heap_feature_entry *heap =
        descriptor_heap_for_cpu_locked(destination, descriptor_index);
    source_heap_unknown = source_heap_unknown || heap == nullptr;

    auto contribution = [](std::uint32_t index, std::uint64_t value) noexcept {
        const std::uint64_t fields[] = { index, value };
        return fnv1a(fields, sizeof(fields));
    };

    const auto descriptor_feature_bucket_count = descriptor_features_.size();
    std::size_t hash = destination.ptr;
    hash ^= hash >> 33;
    hash *= static_cast<std::size_t>(0xff51afd7ed558ccdULL);
    hash ^= hash >> 33;
    std::size_t bucket = hash & (descriptor_feature_bucket_count - 1);
    for (std::size_t probe = 0; probe < descriptor_feature_bucket_count; ++probe)
    {
        probe_stats.steps = probe + 1;
        descriptor_feature_entry &entry = descriptor_features_[bucket];
        if (entry.state == 1 && entry.cpu_handle == destination.ptr)
        {
            const bool current_generation =
                heap != nullptr && entry.heap == heap->heap &&
                entry.heap_generation == heap->generation;
            if (current_generation && heap != nullptr)
                heap->content_hash ^= contribution(descriptor_index, entry.signature);
            if (signature == 0)
            {
                descriptor_features_.erase(bucket);
                probe_stats.outcome = 6;
                if (descriptor_feature_count_ > 0)
                    --descriptor_feature_count_;
                if (current_generation && heap != nullptr && heap->populated_count > 0)
                    --heap->populated_count;
            }
            else
            {
                entry.signature = signature;
                entry.resource = resource;
                entry.heap = heap != nullptr ? heap->heap : nullptr;
                entry.heap_generation = heap != nullptr ? heap->generation : 0;
                entry.view_kind = view_kind;
                entry.source_heap_unknown = source_heap_unknown;
                if (heap != nullptr)
                {
                    heap->content_hash ^= contribution(descriptor_index, signature);
                    if (!current_generation)
                        ++heap->populated_count;
                }
            }
            return;
        }
        if (entry.state == 0)
        {
            if (signature == 0)
            {
                probe_stats.outcome = 7;
                return;
            }
            if (descriptor_feature_count_ >= descriptor_feature_bucket_count / 2)
            {
                descriptor_features_.grow();
                set_descriptor_signature_locked(destination, signature, resource, view_kind, source_heap_unknown);
                return;
            }
            const std::size_t insertion = bucket;
            probe_stats.outcome = 1;
            descriptor_features_[insertion] = {
                destination.ptr, signature, resource, heap != nullptr ? heap->heap : nullptr,
                heap != nullptr ? heap->generation : 0, view_kind, 1, source_heap_unknown };
            ++descriptor_feature_count_;
            if (heap != nullptr)
            {
                heap->content_hash ^= contribution(descriptor_index, signature);
                ++heap->populated_count;
            }
            return;
        }
        bucket = (bucket + 1) & (descriptor_feature_bucket_count - 1);
    }

    // Half-load growth guarantees an empty slot.
    std::terminate();
}

void d3d12_action_recorder::observe_constant_buffer_view_created(
    const D3D12_CONSTANT_BUFFER_VIEW_DESC *description,
    D3D12_CPU_DESCRIPTOR_HANDLE destination) noexcept
{
    const auto signature=descriptor_content_signature(1, nullptr, nullptr, description);
    descriptor_table_probe::lock lock(descriptor_mutex_);
    set_descriptor_signature_locked(destination, signature, nullptr, 1);
}

void d3d12_action_recorder::observe_shader_resource_view_created(
    ID3D12Resource *resource,
    const D3D12_SHADER_RESOURCE_VIEW_DESC *description,
    D3D12_CPU_DESCRIPTOR_HANDLE destination) noexcept
{
    const auto signature=descriptor_content_signature(2, resource, nullptr, description);
    descriptor_table_probe::lock lock(descriptor_mutex_);
    ++observed_srv_create_calls_;
    set_descriptor_signature_locked(destination, signature, resource, 2);
}

void d3d12_action_recorder::observe_unordered_access_view_created(
    ID3D12Resource *resource,
    ID3D12Resource *counter_resource,
    const D3D12_UNORDERED_ACCESS_VIEW_DESC *description,
    D3D12_CPU_DESCRIPTOR_HANDLE destination) noexcept
{
    const auto signature=descriptor_content_signature(3, resource, counter_resource, description);
    descriptor_table_probe::lock lock(descriptor_mutex_);
    ++observed_uav_create_calls_;
    set_descriptor_signature_locked(destination, signature, resource, 3);
}

void d3d12_action_recorder::observe_render_target_view_created(
    ID3D12Resource *resource,
    const D3D12_RENDER_TARGET_VIEW_DESC *description,
    D3D12_CPU_DESCRIPTOR_HANDLE destination) noexcept
{
    const auto signature=descriptor_content_signature(4, resource, nullptr, description);
    descriptor_table_probe::lock lock(descriptor_mutex_);
    set_descriptor_signature_locked(destination, signature, resource, 4);
}

void d3d12_action_recorder::observe_depth_stencil_view_created(
    ID3D12Resource *resource,
    const D3D12_DEPTH_STENCIL_VIEW_DESC *description,
    D3D12_CPU_DESCRIPTOR_HANDLE destination) noexcept
{
    const auto signature=descriptor_content_signature(5, resource, nullptr, description);
    descriptor_table_probe::lock lock(descriptor_mutex_);
    set_descriptor_signature_locked(destination, signature, resource, 5);
}

void d3d12_action_recorder::observe_descriptors_copied_simple(
    ID3D12Device *device,
    UINT descriptor_count,
    D3D12_CPU_DESCRIPTOR_HANDLE destination_start,
    D3D12_CPU_DESCRIPTOR_HANDLE source_start,
    D3D12_DESCRIPTOR_HEAP_TYPE type) noexcept
{
    if (device == nullptr || descriptor_count == 0)
        return;
    const UINT increment = device->GetDescriptorHandleIncrementSize(type);
    if (increment == 0)
        return;
    descriptor_table_probe::lock lock(descriptor_mutex_);
    ++observed_descriptor_copy_calls_;
    for (UINT offset = 0; offset < descriptor_count; ++offset)
    {
        const D3D12_CPU_DESCRIPTOR_HANDLE source = {
            source_start.ptr + static_cast<std::size_t>(offset) * increment,
        };
        const descriptor_feature_entry *source_entry = descriptor_feature_for_cpu_locked(source);
        const std::uint64_t signature = source_entry != nullptr ? source_entry->signature : 0;
        ID3D12Resource *resource = source_entry != nullptr ? source_entry->resource : nullptr;
        const std::uint8_t view_kind = source_entry != nullptr ? source_entry->view_kind : 0;
        const bool source_heap_unknown = source_entry != nullptr && source_entry->source_heap_unknown;
        const D3D12_CPU_DESCRIPTOR_HANDLE destination = {
            destination_start.ptr + static_cast<std::size_t>(offset) * increment,
        };
        set_descriptor_signature_locked(
            destination, signature, resource, view_kind, source_heap_unknown);
    }
}

void d3d12_action_recorder::observe_descriptors_copied(
    ID3D12Device *device,
    UINT destination_range_count,
    const D3D12_CPU_DESCRIPTOR_HANDLE *destination_range_starts,
    const UINT *destination_range_sizes,
    UINT source_range_count,
    const D3D12_CPU_DESCRIPTOR_HANDLE *source_range_starts,
    const UINT *source_range_sizes,
    D3D12_DESCRIPTOR_HEAP_TYPE type) noexcept
{
    if (device == nullptr || destination_range_count == 0 || source_range_count == 0 ||
        destination_range_starts == nullptr || source_range_starts == nullptr)
    {
        return;
    }
    const UINT increment = device->GetDescriptorHandleIncrementSize(type);
    if (increment == 0)
        return;

    descriptor_table_probe::lock lock(descriptor_mutex_);
    ++observed_descriptor_copy_calls_;
    UINT destination_range = 0;
    UINT source_range = 0;
    UINT destination_offset = 0;
    UINT source_offset = 0;
    while (destination_range < destination_range_count && source_range < source_range_count)
    {
        const UINT destination_size = destination_range_sizes != nullptr
            ? destination_range_sizes[destination_range]
            : 1;
        const UINT source_size = source_range_sizes != nullptr ? source_range_sizes[source_range] : 1;
        if (destination_offset >= destination_size)
        {
            ++destination_range;
            destination_offset = 0;
            continue;
        }
        if (source_offset >= source_size)
        {
            ++source_range;
            source_offset = 0;
            continue;
        }
        const D3D12_CPU_DESCRIPTOR_HANDLE source = {
            source_range_starts[source_range].ptr + static_cast<std::size_t>(source_offset) * increment,
        };
        const descriptor_feature_entry *source_entry = descriptor_feature_for_cpu_locked(source);
        const std::uint64_t signature = source_entry != nullptr ? source_entry->signature : 0;
        ID3D12Resource *resource = source_entry != nullptr ? source_entry->resource : nullptr;
        const std::uint8_t view_kind = source_entry != nullptr ? source_entry->view_kind : 0;
        const bool source_heap_unknown = source_entry != nullptr && source_entry->source_heap_unknown;
        const D3D12_CPU_DESCRIPTOR_HANDLE destination = {
            destination_range_starts[destination_range].ptr +
                static_cast<std::size_t>(destination_offset) * increment,
        };
        set_descriptor_signature_locked(
            destination, signature, resource, view_kind, source_heap_unknown);
        ++destination_offset;
        ++source_offset;
    }
}

std::array<std::uint64_t, 16> d3d12_action_recorder::descriptor_heap_features_locked(
    UINT count,
    ID3D12DescriptorHeap *const *descriptor_heaps) const noexcept
{
    std::array<std::uint64_t, 16> result = {};
    result[0] = count;
    result[1] = descriptor_heap_summary(count, descriptor_heaps);
    std::uint64_t content_hash = 14695981039346656037ULL;
    std::uint64_t populated_count = 0;
    if (descriptor_heaps != nullptr)
    {
        for (UINT heap_index = 0; heap_index < count; ++heap_index)
        {
            for (std::size_t known_index = 0; known_index < descriptor_heap_feature_count_; ++known_index)
            {
                const descriptor_heap_feature_entry &known = descriptor_heap_features_[known_index];
                if (known.heap != descriptor_heaps[heap_index])
                    continue;
                mix_value(content_hash, known.content_hash);
                populated_count += known.populated_count;
                break;
            }
        }
    }
    result[2] = content_hash;
    result[3] = populated_count;
    return result;
}

std::array<std::uint64_t, 16> d3d12_action_recorder::descriptor_table_features_locked(
    UINT root_parameter_index,
    D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor) const noexcept
{
    std::array<std::uint64_t, 16> result = {};
    result[0] = root_parameter_index;
    std::uint32_t base_index = 0;
    const descriptor_heap_feature_entry *heap =
        descriptor_heap_for_gpu_locked(base_descriptor, base_index);
    if (heap == nullptr)
        return result;
    const std::uint64_t heap_fields[] = {
        static_cast<std::uint64_t>(heap->type),
        heap->descriptor_count,
        heap->flags,
        heap->node_mask,
    };
    result[1] = fnv1a(heap_fields, sizeof(heap_fields));
    const D3D12_CPU_DESCRIPTOR_HANDLE base_cpu = {
        heap->cpu_start + static_cast<std::size_t>(base_index) * heap->increment,
    };
    result[2] = descriptor_signature_locked(base_cpu);
    std::uint64_t window_hash = 14695981039346656037ULL;
    std::uint64_t populated = 0;
    constexpr std::uint32_t window_size = 64;
    for (std::uint32_t offset = 0;
         offset < window_size && base_index + offset < heap->descriptor_count;
         ++offset)
    {
        const D3D12_CPU_DESCRIPTOR_HANDLE current = {
            base_cpu.ptr + static_cast<std::size_t>(offset) * heap->increment,
        };
        const std::uint64_t signature = descriptor_signature_locked(current);
        if (signature == 0)
            continue;
        const std::uint64_t fields[] = { offset, signature };
        mix_hash(window_hash, fields, sizeof(fields));
        ++populated;
    }
    result[3] = window_hash;
    result[4] = populated;
    return result;
}



} // namespace twinmeleon
