#include "d3d12_action_recorder_internal.hpp"
#include "../diagnostics/runtime_cost_probe.hpp"
#include "capture_writeback_policy.hpp"
#include "d3d12_action_hook_state.hpp"

#include <algorithm>

namespace twinmeleon
{

d3d12_action_recorder::runtime_command_restore_state *
d3d12_action_recorder::runtime_restore_state_locked(
    ID3D12GraphicsCommandList *command_list,
    bool create) noexcept
{
    if (command_list == nullptr)
        return nullptr;
    for (runtime_command_restore_state &candidate : runtime_command_states_)
    {
        if (candidate.command_list == command_list)
        {
            candidate.last_used = ++runtime_command_state_generation_;
            if (runtime_command_state_generation_ == 0)
                candidate.last_used = ++runtime_command_state_generation_;
            return &candidate;
        }
    }
    if (!create)
        return nullptr;

    runtime_command_restore_state *state = nullptr;
    for (runtime_command_restore_state &candidate : runtime_command_states_)
    {
        if (candidate.command_list == nullptr)
        {
            state = &candidate;
            break;
        }
    }
    if (state == nullptr)
    {
        state = &*std::min_element(
            runtime_command_states_.begin(),
            runtime_command_states_.end(),
            [](const runtime_command_restore_state &left,
               const runtime_command_restore_state &right) {
                return left.last_used < right.last_used;
            });
    }
    *state = {};
    state->command_list = command_list;
    // ReShade API events expose the unwrapped list, while the installed native
    // trampolines may track its proxy. Cache the alias once, without changing
    // matcher identity or calling proxy methods with a native 'this' pointer.
    static constexpr GUID unwrapped_iid = {0x7f2c9a11,0x3b4e,0x4d6a,
        {0x81,0x2f,0x5e,0x9c,0xd3,0x7a,0x1b,0x42}};
    ID3D12GraphicsCommandList *native=nullptr;
    if(SUCCEEDED(command_list->QueryInterface(unwrapped_iid,reinterpret_cast<void **>(&native))))
    { state->native_command_list=native; native->Release(); }
    else state->native_command_list=command_list;
    state->last_used = ++runtime_command_state_generation_;
    if (runtime_command_state_generation_ == 0)
        state->last_used = ++runtime_command_state_generation_;
    return state;
}

void d3d12_action_recorder::remember_runtime_pipeline_state(
    ID3D12GraphicsCommandList *command_list,
    ID3D12PipelineState *pipeline_state) noexcept
{
    if (command_list == nullptr ||
        runtime_state_.load(std::memory_order_acquire) == d3d12_runtime_match_state::disabled)
    {
        return;
    }
    std::scoped_lock lock(mutex_);
    if (runtime_command_restore_state *state =
            runtime_restore_state_locked(command_list, true);
        state != nullptr)
    {
        state->pipeline_state = pipeline_state;
    }
}

void d3d12_action_recorder::remember_runtime_descriptor_heaps(
    ID3D12GraphicsCommandList *command_list,
    UINT count,
    ID3D12DescriptorHeap *const *descriptor_heaps) noexcept
{
    if (command_list == nullptr || count > 2 || (count != 0 && descriptor_heaps == nullptr) ||
        runtime_state_.load(std::memory_order_acquire) == d3d12_runtime_match_state::disabled)
    {
        return;
    }
    std::scoped_lock lock(mutex_);
    runtime_command_restore_state *state = runtime_restore_state_locked(command_list, true);
    if (state == nullptr)
        return;
    state->descriptor_heaps = {};
    for (UINT index = 0; index < count; ++index)
        state->descriptor_heaps[index] = descriptor_heaps[index];
    state->descriptor_heap_count = count;
    state->graphics_descriptor_table_bound.fill(false);
    for (runtime_compute_root_binding &binding : state->compute_root_bindings)
    {
        if (binding.kind == runtime_compute_root_binding_kind::descriptor_table)
            binding = {};
    }
}

void d3d12_action_recorder::remember_runtime_compute_root_signature(
    ID3D12GraphicsCommandList *command_list,
    ID3D12RootSignature *root_signature) noexcept
{
    if (command_list == nullptr ||
        runtime_state_.load(std::memory_order_acquire) == d3d12_runtime_match_state::disabled)
    {
        return;
    }
    std::scoped_lock lock(mutex_);
    runtime_command_restore_state *state = runtime_restore_state_locked(command_list, true);
    if (state == nullptr)
        return;
    if (state->compute_root_signature.Get() != root_signature)
        state->compute_root_bindings = {};
    state->compute_root_signature = root_signature;
    state->compute_root_state_restorable = root_signature != nullptr;
}

void d3d12_action_recorder::remember_runtime_compute_root_descriptor_table(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor) noexcept
{
    if (command_list == nullptr ||
        runtime_state_.load(std::memory_order_acquire) == d3d12_runtime_match_state::disabled)
    {
        return;
    }
    std::scoped_lock lock(mutex_);
    runtime_command_restore_state *state = runtime_restore_state_locked(command_list, true);
    if (state == nullptr)
        return;
    if (root_parameter_index >= state->compute_root_bindings.size())
    {
        state->compute_root_state_restorable = false;
        return;
    }
    runtime_compute_root_binding &binding = state->compute_root_bindings[root_parameter_index];
    binding = {};
    binding.kind = runtime_compute_root_binding_kind::descriptor_table;
    binding.descriptor_table = base_descriptor;
}

void d3d12_action_recorder::remember_runtime_compute_root_constants(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    UINT value_count,
    const void *values,
    UINT destination_offset) noexcept
{
    if (command_list == nullptr ||
        runtime_state_.load(std::memory_order_acquire) == d3d12_runtime_match_state::disabled)
    {
        return;
    }
    std::scoped_lock lock(mutex_);
    runtime_command_restore_state *state = runtime_restore_state_locked(command_list, true);
    if (state == nullptr)
        return;
    if (root_parameter_index >= state->compute_root_bindings.size() ||
        (value_count != 0 && values == nullptr) ||
        destination_offset > maximum_runtime_root_constants ||
        value_count > maximum_runtime_root_constants - destination_offset)
    {
        state->compute_root_state_restorable = false;
        return;
    }
    if (value_count == 0)
        return;
    runtime_compute_root_binding &binding = state->compute_root_bindings[root_parameter_index];
    if (binding.kind != runtime_compute_root_binding_kind::constants)
    {
        binding = {};
        binding.kind = runtime_compute_root_binding_kind::constants;
    }
    const UINT *source = static_cast<const UINT *>(values);
    for (UINT index = 0; index < value_count; ++index)
    {
        const UINT destination = destination_offset + index;
        binding.constants[destination] = source[index];
        binding.constant_mask |= std::uint64_t { 1 } << destination;
    }
}

void d3d12_action_recorder::remember_runtime_compute_root_view(
    ID3D12GraphicsCommandList *command_list,
    std::uint32_t kind,
    UINT root_parameter_index,
    D3D12_GPU_VIRTUAL_ADDRESS address) noexcept
{
    if (command_list == nullptr ||
        runtime_state_.load(std::memory_order_acquire) == d3d12_runtime_match_state::disabled)
    {
        return;
    }
    std::scoped_lock lock(mutex_);
    runtime_command_restore_state *state = runtime_restore_state_locked(command_list, true);
    if (state == nullptr)
        return;
    if (root_parameter_index >= state->compute_root_bindings.size() || kind > 2)
    {
        state->compute_root_state_restorable = false;
        return;
    }
    runtime_compute_root_binding &binding = state->compute_root_bindings[root_parameter_index];
    binding = {};
    binding.kind = kind == 0
        ? runtime_compute_root_binding_kind::constant_buffer_view
        : (kind == 1
            ? runtime_compute_root_binding_kind::shader_resource_view
            : runtime_compute_root_binding_kind::unordered_access_view);
    binding.view_address = address;
}

void d3d12_action_recorder::remember_runtime_graphics_descriptor_table(
    ID3D12GraphicsCommandList *command_list,
    UINT root_parameter_index,
    D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor) noexcept
{
    if (command_list == nullptr ||
        root_parameter_index >= maximum_runtime_root_parameters ||
        runtime_state_.load(std::memory_order_acquire) == d3d12_runtime_match_state::disabled)
    {
        return;
    }
    std::scoped_lock lock(mutex_);
    if (runtime_command_restore_state *state =
            runtime_restore_state_locked(command_list, true);
        state != nullptr)
    {
        state->graphics_descriptor_tables[root_parameter_index] = base_descriptor;
        state->graphics_descriptor_table_bound[root_parameter_index] = true;
    }
}

void d3d12_action_recorder::clear_runtime_graphics_descriptor_tables(
    ID3D12GraphicsCommandList *command_list) noexcept
{
    if (command_list == nullptr ||
        runtime_state_.load(std::memory_order_acquire) == d3d12_runtime_match_state::disabled)
    {
        return;
    }
    std::scoped_lock lock(mutex_);
    if (runtime_command_restore_state *state =
            runtime_restore_state_locked(command_list, true);
        state != nullptr)
    {
        state->graphics_descriptor_table_bound.fill(false);
    }
}

bool d3d12_action_recorder::runtime_restore_state_complete_locked(
    ID3D12GraphicsCommandList *command_list) noexcept
{
    const runtime_command_restore_state *state =
        runtime_restore_state_locked(command_list, false);
    if (state == nullptr || state->pipeline_state == nullptr ||
        state->descriptor_heap_count > state->descriptor_heaps.size() ||
        state->compute_root_signature == nullptr ||
        !state->compute_root_state_restorable)
    {
        return false;
    }
    for (UINT index = 0; index < state->descriptor_heap_count; ++index)
    {
        if (state->descriptor_heaps[index] == nullptr)
            return false;
    }
    const bool has_descriptor_table = std::any_of(
        state->graphics_descriptor_table_bound.begin(),
        state->graphics_descriptor_table_bound.end(),
        [](bool bound) { return bound; });
    return !has_descriptor_table || state->descriptor_heap_count != 0;
}

void d3d12_action_recorder::restore_runtime_command_state_locked(
    ID3D12GraphicsCommandList *command_list) noexcept
{
    runtime_command_restore_state *state = runtime_restore_state_locked(command_list, false);
    if (state == nullptr)
        return;
    std::array<ID3D12DescriptorHeap *, 2> heaps = {};
    for (UINT index = 0; index < state->descriptor_heap_count; ++index)
        heaps[index] = state->descriptor_heaps[index].Get();
    original_set_descriptor_heaps(
        command_list,
        state->descriptor_heap_count,
        state->descriptor_heap_count == 0 ? nullptr : heaps.data());
    original_set_compute_root_signature(command_list, state->compute_root_signature.Get());
    for (UINT index = 0; index < state->compute_root_bindings.size(); ++index)
    {
        const runtime_compute_root_binding &binding = state->compute_root_bindings[index];
        switch (binding.kind)
        {
        case runtime_compute_root_binding_kind::descriptor_table:
            original_set_compute_root_descriptor_table(
                command_list, index, binding.descriptor_table);
            break;
        case runtime_compute_root_binding_kind::constants:
            for (UINT constant = 0; constant < binding.constants.size(); ++constant)
            {
                if ((binding.constant_mask & (std::uint64_t { 1 } << constant)) != 0)
                {
                    original_set_compute_root_constant(
                        command_list, index, binding.constants[constant], constant);
                }
            }
            break;
        case runtime_compute_root_binding_kind::constant_buffer_view:
            original_set_compute_root_cbv(command_list, index, binding.view_address);
            break;
        case runtime_compute_root_binding_kind::shader_resource_view:
            original_set_compute_root_srv(command_list, index, binding.view_address);
            break;
        case runtime_compute_root_binding_kind::unordered_access_view:
            original_set_compute_root_uav(command_list, index, binding.view_address);
            break;
        case runtime_compute_root_binding_kind::none:
            break;
        }
    }
    for (UINT index = 0; index < state->graphics_descriptor_table_bound.size(); ++index)
    {
        if (state->graphics_descriptor_table_bound[index])
        {
            original_set_graphics_root_descriptor_table(
                command_list, index, state->graphics_descriptor_tables[index]);
        }
    }
    original_set_pipeline_state(command_list, state->pipeline_state.Get());
}

void d3d12_action_recorder::clear_runtime_command_state_locked(
    ID3D12GraphicsCommandList *command_list) noexcept
{
    for (runtime_command_restore_state &state : runtime_command_states_)
    {
        if (command_list == nullptr || state.command_list == command_list)
            state = {};
    }
    if (command_list == nullptr)
        runtime_command_state_generation_ = 0;
}


bool d3d12_action_recorder::ensure_runtime_surface(
    ID3D12Resource *source,
    HANDLE shared_handle,
    ComPtr<ID3D12Resource> &target,
    D3D12_RESOURCE_DESC &target_desc) noexcept
{
    runtime_capture_failure_stage_ = d3d12_runtime_capture_failure_stage::none;
    runtime_capture_failure_hresult_ = S_OK;
    runtime_capture_failure_desc_ = {};
    runtime_capture_failure_target_desc_ = {};
    if (source == nullptr)
    {
        runtime_capture_failure_stage_ = d3d12_runtime_capture_failure_stage::missing_source;
        runtime_capture_failure_hresult_ = E_POINTER;
        return false;
    }
    ComPtr<ID3D12Device> device;
    const HRESULT device_result = source->GetDevice(IID_PPV_ARGS(&device));
    if (FAILED(device_result) || device == nullptr)
    {
        runtime_capture_failure_stage_ = d3d12_runtime_capture_failure_stage::source_device;
        runtime_capture_failure_hresult_ = FAILED(device_result) ? device_result : E_NOINTERFACE;
        return false;
    }

    const D3D12_RESOURCE_DESC desc = source->GetDesc();
    runtime_capture_failure_desc_ = desc;
    if (!valid_runtime_capture_source_desc(desc))
    {
        runtime_capture_failure_desc_ = desc;
        runtime_capture_failure_stage_ =
            d3d12_runtime_capture_failure_stage::invalid_source_description;
        runtime_capture_failure_hresult_ = E_INVALIDARG;
        return false;
    }
    if (runtime_device_.Get() == device.Get() && target != nullptr &&
        copy_compatible_resource_desc(target_desc, desc))
    {
        return true;
    }

    if (runtime_device_ != nullptr && runtime_device_.Get() != device.Get())
    {
        runtime_capture_failure_stage_ = d3d12_runtime_capture_failure_stage::device_mismatch;
        runtime_capture_failure_hresult_ = E_FAIL;
        return false;
    }
    target.Reset();
    HRESULT result = E_FAIL;
    if (shared_handle != nullptr)
    {
        result = device->OpenSharedHandle(shared_handle, IID_PPV_ARGS(&target));
    }
    else
    {
        const D3D12_HEAP_PROPERTIES heap = {
            D3D12_HEAP_TYPE_DEFAULT,
            D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
            D3D12_MEMORY_POOL_UNKNOWN,
            1,
            1,
        };
        result = device->CreateCommittedResource(
            &heap,
            D3D12_HEAP_FLAG_NONE,
            &desc,
            D3D12_RESOURCE_STATE_COMMON,
            nullptr,
            IID_PPV_ARGS(&target));
    }
    if (target != nullptr)
        runtime_capture_failure_target_desc_ = target->GetDesc();
    if (FAILED(result) || target == nullptr ||
        !copy_compatible_resource_desc(runtime_capture_failure_target_desc_, desc))
    {
        runtime_capture_failure_stage_ = FAILED(result) || target == nullptr
            ? d3d12_runtime_capture_failure_stage::target_creation
            : d3d12_runtime_capture_failure_stage::target_description_mismatch;
        runtime_capture_failure_hresult_ = FAILED(result) ? result : E_FAIL;
        target.Reset();
        return false;
    }

    runtime_device_ = device;
    target_desc = target->GetDesc();
    return true;
}

bool d3d12_action_recorder::copy_runtime_surface(
    ID3D12GraphicsCommandList *command_list,
    ID3D12Resource *destination,
    ID3D12Resource *source,
    D3D12_RESOURCE_STATES source_state) noexcept
{
    if (command_list == nullptr || destination == nullptr || source == nullptr ||
        original_resource_barrier == nullptr || original_copy_resource == nullptr ||
        original_copy_texture_region == nullptr)
    {
        runtime_capture_failure_stage_ =
            d3d12_runtime_capture_failure_stage::missing_copy_commands;
        runtime_capture_failure_hresult_ = E_POINTER;
        return false;
    }

    std::array<D3D12_RESOURCE_BARRIER, 2> before = {};
    UINT before_count = 0;
    if constexpr (!diagnostic_bypass_copy_source_barriers)
    {
        if (source_state != D3D12_RESOURCE_STATE_COPY_SOURCE)
        {
            D3D12_RESOURCE_BARRIER &barrier = before[before_count++];
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = source;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = source_state;
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        }
    }
    {
        D3D12_RESOURCE_BARRIER &barrier = before[before_count++];
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = destination;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
    }
    original_resource_barrier(command_list, before_count, before.data());
    if constexpr (diagnostic_use_copy_texture_region)
    {
        D3D12_TEXTURE_COPY_LOCATION destination_location = {};
        destination_location.pResource = destination;
        destination_location.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        destination_location.SubresourceIndex = 0;
        D3D12_TEXTURE_COPY_LOCATION source_location = {};
        source_location.pResource = source;
        source_location.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        source_location.SubresourceIndex = 0;
        original_copy_texture_region(
            command_list,
            &destination_location,
            0,
            0,
            0,
            &source_location,
            nullptr);
    }
    else
    {
        original_copy_resource(command_list, destination, source);
    }

    std::array<D3D12_RESOURCE_BARRIER, 2> after = {};
    UINT after_count = 0;
    {
        D3D12_RESOURCE_BARRIER &barrier = after[after_count++];
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = destination;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
    }
    if constexpr (!diagnostic_bypass_copy_source_barriers)
    {
        if (source_state != D3D12_RESOURCE_STATE_COPY_SOURCE)
        {
            D3D12_RESOURCE_BARRIER &barrier = after[after_count++];
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = source;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            barrier.Transition.StateAfter = source_state;
        }
    }
    original_resource_barrier(command_list, after_count, after.data());
    return true;
}

void d3d12_action_recorder::reset_runtime_match_locked(bool release_surfaces) noexcept
{
    runtime_command_list_.store(nullptr, std::memory_order_release);
    runtime_a_source_.Reset();
    runtime_b_source_.Reset();
    clear_runtime_relation_roles_locked();
    runtime_a_source_state_ = D3D12_RESOURCE_STATE_COMMON;
    runtime_b_source_state_ = D3D12_RESOURCE_STATE_COMMON;
    runtime_candidate_lookback_sequence_ = 0;
    runtime_matcher_.reset();
    runtime_submitted_queue_.Reset();
    runtime_completion_fence_.Reset();
    runtime_completion_value_ = 0;
    runtime_last_acquired_pair_ = runtime_completed_pairs_;
    runtime_pending_composition_ = {};
    runtime_completed_composition_ = {};
    clear_runtime_lookback_locked();
    clear_runtime_command_state_locked();
    reset_runtime_occurrence_binding_locked();
    if (release_surfaces)
    {
        runtime_last_matched_queue_.Reset();
        runtime_closed_composition_lists_.fill(nullptr);
        runtime_a_shared_handle_ = nullptr;
        runtime_b_shared_handle_ = nullptr;
        runtime_a_resource_.Reset();
        runtime_a_output_resource_.Reset();
        runtime_b_resource_.Reset();
        runtime_device_.Reset();
        runtime_compositor_.reset();
        runtime_a_surface_desc_ = {};
        runtime_a_output_surface_desc_ = {};
        runtime_b_surface_desc_ = {};
    }
    runtime_state_.store(
        runtime_preset_.loaded()
            ? d3d12_runtime_match_state::seeking
            : (runtime_bundle_selector_.active()
                ? d3d12_runtime_match_state::selecting_bundle
                : d3d12_runtime_match_state::disabled),
        std::memory_order_release);
}

void d3d12_action_recorder::reset_runtime_occurrence_binding_locked(bool preserve_selection) noexcept
{
    if (preserve_selection)
        runtime_occurrences_.restart_scope();
    else
        runtime_occurrences_.reset();
    runtime_occurrence_pending_probe_ = {};
    runtime_occurrence_pending_probe_active_ = false;
    runtime_occurrence_current_ordinal_ = UINT32_MAX;
    runtime_occurrence_command_list_.store(nullptr, std::memory_order_release);
}

void d3d12_action_recorder::abandon_runtime_match_locked() noexcept
{
    ++runtime_transient_recoveries_;
    if (runtime_transient_recoveries_ == 0)
        ++runtime_transient_recoveries_;
    reset_runtime_match_locked(false);
}

void d3d12_action_recorder::fail_runtime_match_locked() noexcept
{
    runtime_command_list_.store(nullptr, std::memory_order_release);
    runtime_a_source_.Reset();
    runtime_b_source_.Reset();
    clear_runtime_relation_roles_locked();
    runtime_candidate_lookback_sequence_ = 0;
    runtime_submitted_queue_.Reset();
    runtime_completion_fence_.Reset();
    runtime_completion_value_ = 0;
    runtime_matcher_.reset();
    runtime_state_.store(d3d12_runtime_match_state::failed, std::memory_order_release);
}


void d3d12_action_recorder::finish_runtime_action_after(
    ID3D12GraphicsCommandList *command_list,
    d3d12_runtime_observation observation) noexcept
{
    if (observation == d3d12_runtime_observation::none)
        return;
    runtime_cost_probe cost(runtime_cost_stage::boundary_submit);
    std::scoped_lock lock(mutex_);
    d3d12_runtime_barrier_batch_probe barrier_batch_probe = {};
    if (runtime_pending_barrier_batch_probe_.command_list == command_list)
        barrier_batch_probe = runtime_pending_barrier_batch_probe_.value;
    runtime_pending_barrier_batch_probe_ = {};
    if (runtime_observation_has(
            observation, d3d12_runtime_observation::capture_a_after_call))
    {
        runtime_capture_failure_action_ =
            static_cast<std::uint32_t>(runtime_preset_.capture_a_index());
        const d3d12_runtime_match_state state =
            runtime_state_.load(std::memory_order_relaxed);
        const bool invalid_state = state != d3d12_runtime_match_state::matching &&
            state != d3d12_runtime_match_state::matched_waiting_for_close;
        const bool command_list_changed =
            runtime_command_list_.load(std::memory_order_relaxed) != command_list;
        const bool source_missing = runtime_a_source_ == nullptr;
        if (invalid_state || command_list_changed || source_missing)
        {
            runtime_callback_failure_barrier_batch_probe_ = barrier_batch_probe;
            runtime_callback_state_failure_mask_ =
                (invalid_state ? 1U : 0U) |
                (command_list_changed ? 2U : 0U) |
                (source_missing ? 4U : 0U);
            runtime_capture_failure_stage_ = d3d12_runtime_capture_failure_stage::callback_state;
            runtime_capture_failure_hresult_ = E_UNEXPECTED;
            abandon_runtime_match_locked();
            return;
        }
        if (!ensure_runtime_surface(
                runtime_a_source_.Get(),
                nullptr,
                runtime_a_resource_,
                runtime_a_surface_desc_))
        {
            fail_runtime_match_locked();
            return;
        }
        if constexpr (!diagnostic_bypass_runtime_copies)
        {
            if (!copy_runtime_surface(
                    command_list,
                    runtime_a_resource_.Get(),
                    runtime_a_source_.Get(),
                    runtime_a_source_state_))
            {
                fail_runtime_match_locked();
                return;
            }
        }
    }
    if (!runtime_observation_has(
            observation, d3d12_runtime_observation::capture_b_after_call))
    {
        return;
    }
    runtime_capture_failure_action_ =
        static_cast<std::uint32_t>(runtime_preset_.capture_b_index());
    if (runtime_state_.load(std::memory_order_relaxed) !=
            d3d12_runtime_match_state::matched_waiting_for_close ||
        runtime_command_list_.load(std::memory_order_relaxed) != command_list ||
        runtime_b_source_ == nullptr)
    {
        runtime_callback_failure_barrier_batch_probe_ = barrier_batch_probe;
        runtime_capture_failure_stage_ = d3d12_runtime_capture_failure_stage::callback_state;
        runtime_capture_failure_hresult_ = E_UNEXPECTED;
        abandon_runtime_match_locked();
        return;
    }
    if constexpr (!diagnostic_bypass_runtime_compositor)
    {
        if (!runtime_restore_state_complete_locked(command_list))
        {
            runtime_capture_failure_stage_ =
                d3d12_runtime_capture_failure_stage::boundary_composition;
            runtime_capture_failure_hresult_ = E_UNEXPECTED;
            fail_runtime_match_locked();
            return;
        }
    }
    if constexpr (diagnostic_bypass_runtime_compositor)
    {
        runtime_pending_composition_.mode = display_mode::full_b;
        runtime_pending_composition_.wipe_position =
            runtime_wipe_position_.load(std::memory_order_acquire);
        runtime_pending_composition_.show_divider = false;
        runtime_pending_composition_.writeback_enabled = false;
        return;
    }

    if (
        !ensure_runtime_surface(
            runtime_b_source_.Get(),
            runtime_b_shared_handle_,
            runtime_b_resource_,
            runtime_b_surface_desc_) ||
        !ensure_runtime_surface(
            runtime_b_source_.Get(),
            runtime_a_shared_handle_,
            runtime_a_output_resource_,
            runtime_a_output_surface_desc_) ||
        !copy_runtime_surface(
            command_list,
            runtime_b_resource_.Get(),
            runtime_b_source_.Get(),
            runtime_b_source_state_))
    {
        fail_runtime_match_locked();
        return;
    }

    d3d12_boundary_settings settings = {
        runtime_composition_mode_.load(std::memory_order_acquire),
        runtime_wipe_position_.load(std::memory_order_acquire),
        false, // Overlay belongs to final Present, not the downstream effect input.
        runtime_jitter_automatic_.load(std::memory_order_acquire),
        jitter_enabled() && runtime_jitter_enabled_.load(std::memory_order_acquire),
        runtime_jitter_flip_x_.load(std::memory_order_acquire),
        runtime_jitter_flip_y_.load(std::memory_order_acquire),
    };
    settings.crop_position = runtime_crop_position_.load(std::memory_order_acquire);
    const d3d12_boundary_command_api commands = {
        original_resource_barrier,
        original_set_pipeline_state,
        original_set_descriptor_heaps,
        original_set_compute_root_signature,
        original_set_compute_root_descriptor_table,
        original_set_compute_root_constants,
        original_dispatch,
        original_copy_buffer_region,
    };
    const scoped_device_observation_suppression suppress_own_device_objects;
    d3d12_boundary_settings normalized_a_settings = settings;
    normalized_a_settings.mode = display_mode::full_a;
    normalized_a_settings.show_divider = false;
    normalized_a_settings.use_constant_source = true;
    const temporal_jitter_compensation_mode jitter_mode =
        !settings.alignment_enabled ? temporal_jitter_compensation_mode::zero :
        (settings.automatic_alignment ? temporal_jitter_compensation_mode::automatic :
        (settings.flip_alignment_x ? (settings.flip_alignment_y ?
            temporal_jitter_compensation_mode::flip_xy : temporal_jitter_compensation_mode::flip_x) :
            (settings.flip_alignment_y ? temporal_jitter_compensation_mode::flip_y :
                temporal_jitter_compensation_mode::no_flip)));
    normalized_a_settings.constant_alignment_result = runtime_jitter_source_.evaluate_pair(
        command_list, generic_dxgi_present_calls_, runtime_a_resource_.Get(), jitter_mode,
        d3d12_jitter_commands());
    const bool normalized = runtime_compositor_.compose_to(
            command_list,
            runtime_a_resource_.Get(),
            runtime_b_resource_.Get(),
            D3D12_RESOURCE_STATE_COMMON,
            runtime_a_output_resource_.Get(),
            D3D12_RESOURCE_STATE_COMMON,
            normalized_a_settings,
            commands);
    // Discovery must observe the game's effect output, not our Full A/Wipe
    // replacement. The existing capture state also covers pending GPU/file work;
    // success, failure and cancellation restore the requested setting naturally.
    const auto capture_state = state_.load(std::memory_order_acquire);
    const bool writeback_enabled = capture_writeback_enabled(
        runtime_writeback_enabled_.load(std::memory_order_acquire),
        capture_state == discovery_capture_state::armed,
        capture_state == discovery_capture_state::recording);
    // A has already been resampled and aligned exactly once above. Both the
    // downstream player writeback and the shared audience surface consume it.
    // Do not estimate again against B or apply a second offset.
    d3d12_boundary_settings writeback_settings = settings;
    writeback_settings.alignment_enabled = false;
    writeback_settings.animate_layout=true;
    const bool composed = normalized && (!writeback_enabled || runtime_compositor_.compose_to(
        command_list,
        runtime_a_output_resource_.Get(),
        runtime_b_resource_.Get(),
        D3D12_RESOURCE_STATE_COMMON,
        runtime_b_source_.Get(),
        runtime_b_source_state_,
        writeback_settings,
        commands));
    restore_runtime_command_state_locked(command_list);
    if (!normalized)
    {
        runtime_capture_failure_stage_ = runtime_compositor_.last_failure_reason() ==
                d3d12_boundary_failure_reason::descriptor_capacity_exhausted
            ? d3d12_runtime_capture_failure_stage::descriptor_capacity_exhausted
            : d3d12_runtime_capture_failure_stage::output_normalization;
        runtime_capture_failure_hresult_ = E_FAIL;
        fail_runtime_match_locked();
        return;
    }
    if (!composed)
    {
        runtime_capture_failure_stage_ = runtime_compositor_.last_failure_reason() ==
                d3d12_boundary_failure_reason::descriptor_capacity_exhausted
            ? d3d12_runtime_capture_failure_stage::descriptor_capacity_exhausted
            : d3d12_runtime_capture_failure_stage::boundary_composition;
        runtime_capture_failure_hresult_ = E_FAIL;
        fail_runtime_match_locked();
        return;
    }
    runtime_pending_composition_.mode = writeback_enabled ? settings.mode : display_mode::full_b;
    runtime_pending_composition_.animation=writeback_enabled?runtime_compositor_.completed_layout():layout_animation_frame{};
    runtime_pending_composition_.wipe_position = settings.wipe_position;
    runtime_pending_composition_.crop_position = settings.crop_position;
    runtime_pending_composition_.show_divider =
        writeback_enabled && runtime_show_divider_.load(std::memory_order_acquire);
    runtime_pending_composition_.writeback_enabled = writeback_enabled;
}
} // namespace twinmeleon
