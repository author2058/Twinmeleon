#include "d3d11_action_probe.hpp"
#include "d3d11_action_serialization.hpp"
#include "d3d11_shader_identity.hpp"
#include "win32_file_write.hpp"
#include "d3d11_native_entry_hooks.hpp"
#include "d3d11_sdk_evaluation_diagnostic.hpp"

#include <wrl/client.h>
#include <d3d11_4.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <climits>
#include <cstdio>
#include <cwchar>
#include <utility>

namespace twinmeleon
{
namespace
{
using Microsoft::WRL::ComPtr;
using d3d11_native_diagnostic::original_entry;

std::atomic<d3d11_action_probe *> active_probe = nullptr;
thread_local bool suppress_probe_observation = false;
std::atomic<std::uint64_t> observer_hook_entries = 0;
std::atomic<std::uint64_t> observer_hook_accepted = 0;
std::atomic<std::uint64_t> observer_hook_context_rejected = 0;
std::atomic<std::uint64_t> observer_hook_suppressed = 0;
std::atomic<std::uint64_t> capture_hook_entries = 0;
std::atomic<std::uint64_t> capture_hook_accepted = 0;
std::atomic<std::uint64_t> capture_hook_rejected = 0;
std::atomic<std::uint64_t> capture_hook_suppressed = 0;

using draw_indexed_fn = void(STDMETHODCALLTYPE *)(ID3D11DeviceContext *, UINT, UINT, INT);
using draw_fn = void(STDMETHODCALLTYPE *)(ID3D11DeviceContext *, UINT, UINT);
using draw_indexed_instanced_fn = void(STDMETHODCALLTYPE *)(
    ID3D11DeviceContext *, UINT, UINT, UINT, INT, UINT);
using draw_instanced_fn = void(STDMETHODCALLTYPE *)(ID3D11DeviceContext *, UINT, UINT, UINT, UINT);
using draw_indirect_fn = void(STDMETHODCALLTYPE *)(ID3D11DeviceContext *, ID3D11Buffer *, UINT);
using dispatch_fn = void(STDMETHODCALLTYPE *)(ID3D11DeviceContext *, UINT, UINT, UINT);
using dispatch_indirect_fn = void(STDMETHODCALLTYPE *)(ID3D11DeviceContext *, ID3D11Buffer *, UINT);
using copy_subresource_region_fn = void(STDMETHODCALLTYPE *)(
    ID3D11DeviceContext *, ID3D11Resource *, UINT, UINT, UINT, UINT,
    ID3D11Resource *, UINT, const D3D11_BOX *);
using copy_resource_fn = void(STDMETHODCALLTYPE *)(ID3D11DeviceContext *, ID3D11Resource *, ID3D11Resource *);
using update_subresource_fn = void(STDMETHODCALLTYPE *)(
    ID3D11DeviceContext *, ID3D11Resource *, UINT, const D3D11_BOX *, const void *, UINT, UINT);
using copy_structure_count_fn = void(STDMETHODCALLTYPE *)(
    ID3D11DeviceContext *, ID3D11Buffer *, UINT, ID3D11UnorderedAccessView *);
using clear_uav_uint_fn = void(STDMETHODCALLTYPE *)(
    ID3D11DeviceContext *, ID3D11UnorderedAccessView *, const UINT[4]);
using clear_uav_float_fn = void(STDMETHODCALLTYPE *)(
    ID3D11DeviceContext *, ID3D11UnorderedAccessView *, const FLOAT[4]);
using resolve_subresource_fn = void(STDMETHODCALLTYPE *)(
    ID3D11DeviceContext *, ID3D11Resource *, UINT, ID3D11Resource *, UINT, DXGI_FORMAT);
using execute_command_list_fn = void(STDMETHODCALLTYPE *)(ID3D11DeviceContext *, ID3D11CommandList *, BOOL);
using set_shader_resources_fn = void(STDMETHODCALLTYPE *)(
    ID3D11DeviceContext *, UINT, UINT, ID3D11ShaderResourceView *const *);
using set_uavs_fn = void(STDMETHODCALLTYPE *)(
    ID3D11DeviceContext *, UINT, UINT, ID3D11UnorderedAccessView *const *, const UINT *);
using set_compute_shader_fn = void(STDMETHODCALLTYPE *)(
    ID3D11DeviceContext *, ID3D11ComputeShader *, ID3D11ClassInstance *const *, UINT);
using set_constant_buffers_fn = void(STDMETHODCALLTYPE *)(
    ID3D11DeviceContext *, UINT, UINT, ID3D11Buffer *const *);
using set_render_targets_fn = void(STDMETHODCALLTYPE *)(
    ID3D11DeviceContext *, UINT, ID3D11RenderTargetView *const *, ID3D11DepthStencilView *);
using set_render_targets_and_uavs_fn = void(STDMETHODCALLTYPE *)(
    ID3D11DeviceContext *, UINT, ID3D11RenderTargetView *const *, ID3D11DepthStencilView *,
    UINT, UINT, ID3D11UnorderedAccessView *const *, const UINT *);

draw_indexed_fn original_draw_indexed = nullptr;
draw_fn original_draw = nullptr;
draw_indexed_instanced_fn original_draw_indexed_instanced = nullptr;
draw_instanced_fn original_draw_instanced = nullptr;
draw_indirect_fn original_draw_indexed_instanced_indirect = nullptr;
draw_indirect_fn original_draw_instanced_indirect = nullptr;
dispatch_fn original_dispatch = nullptr;
dispatch_indirect_fn original_dispatch_indirect = nullptr;
copy_subresource_region_fn original_copy_subresource_region = nullptr;
copy_resource_fn original_copy_resource = nullptr;
update_subresource_fn original_update_subresource = nullptr;
copy_structure_count_fn original_copy_structure_count = nullptr;
clear_uav_uint_fn original_clear_uav_uint = nullptr;
clear_uav_float_fn original_clear_uav_float = nullptr;
resolve_subresource_fn original_resolve_subresource = nullptr;
execute_command_list_fn original_execute_command_list = nullptr;
set_shader_resources_fn original_cs_set_shader_resources = nullptr;
set_uavs_fn original_cs_set_unordered_access_views = nullptr;
set_compute_shader_fn original_cs_set_shader = nullptr;
set_constant_buffers_fn original_cs_set_constant_buffers = nullptr;
set_shader_resources_fn original_ps_set_shader_resources = nullptr;
set_render_targets_fn original_om_set_render_targets = nullptr;
set_render_targets_and_uavs_fn original_om_set_render_targets_and_uavs = nullptr;
using context_state_fn = void(STDMETHODCALLTYPE *)(ID3D11DeviceContext *);
using swap_state_fn = void(STDMETHODCALLTYPE *)(ID3D11DeviceContext1 *,
    ID3DDeviceContextState *, ID3DDeviceContextState **);
using multithread_protected_fn = BOOL(STDMETHODCALLTYPE *)(ID3D11Multithread *, BOOL);
context_state_fn original_clear_state = nullptr, original_flush = nullptr;
swap_state_fn original_swap_state = nullptr;
multithread_protected_fn original_multithread_protected = nullptr;

void refresh_after_context_state_change()
{
    if (auto probe = active_probe.load(std::memory_order_acquire); probe != nullptr)
    {
        std::string error;
        if (!probe->refresh_native_diagnostic(error))
            OutputDebugStringA(error.c_str());
    }
}

void STDMETHODCALLTYPE hook_clear_state(ID3D11DeviceContext *context)
{
    original_entry(original_clear_state)(context);
    refresh_after_context_state_change();
}

void STDMETHODCALLTYPE hook_flush(ID3D11DeviceContext *context)
{
    original_entry(original_flush)(context);
    refresh_after_context_state_change();
}

void STDMETHODCALLTYPE hook_swap_state(ID3D11DeviceContext1 *context,
    ID3DDeviceContextState *state, ID3DDeviceContextState **previous)
{
    original_entry(original_swap_state)(context, state, previous);
    refresh_after_context_state_change();
}

BOOL STDMETHODCALLTYPE hook_multithread_protected(ID3D11Multithread *context, BOOL value)
{
    const BOOL previous = original_entry(original_multithread_protected)(context, value);
    refresh_after_context_state_change();
    return previous;
}

std::uint64_t shader_fingerprint(ID3D11DeviceChild *shader) noexcept
{
    if (shader == nullptr)
        return 0;
    std::uint64_t fingerprint = 0;
    UINT bytes = sizeof(fingerprint);
    if (FAILED(shader->GetPrivateData(d3d11_shader_identity_guid,
            &bytes, &fingerprint)) || bytes != sizeof(fingerprint))
        return 0;
    return fingerprint;
}

template <typename Function>
bool patch_vtable_slot(void **vtable, std::size_t index, void *replacement, Function &original) noexcept
{
    void **slot = vtable + index;
    DWORD old_protection = 0;
    if (!VirtualProtect(slot, sizeof(void *), PAGE_READWRITE, &old_protection))
        return false;

    void *current = *slot;
    bool compatible = current == replacement;
    if (current != replacement)
    {
        if (original != nullptr && current != reinterpret_cast<void *>(original))
        {
            compatible = false;
        }
        else
        {
            if (original == nullptr)
                original = reinterpret_cast<Function>(current);
            InterlockedExchangePointer(slot, replacement);
            compatible = true;
        }
    }

    DWORD ignored = 0;
    const bool restored = VirtualProtect(slot, sizeof(void *), old_protection, &ignored) != FALSE;
    FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void *));
    return compatible && restored;
}

d3d11_action_probe *probe_for(ID3D11DeviceContext *context) noexcept
{
    capture_hook_entries.fetch_add(1, std::memory_order_relaxed);
    if (suppress_probe_observation)
    {
        capture_hook_suppressed.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    d3d11_action_probe *probe = active_probe.load(std::memory_order_acquire);
    if (probe == nullptr || !probe->is_recording(context))
    {
        capture_hook_rejected.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    capture_hook_accepted.fetch_add(1, std::memory_order_relaxed);
    return probe;
}

d3d11_action_probe *observer_for(ID3D11DeviceContext *context) noexcept
{
    observer_hook_entries.fetch_add(1, std::memory_order_relaxed);
    if (suppress_probe_observation)
    {
        observer_hook_suppressed.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    d3d11_action_probe *probe = active_probe.load(std::memory_order_acquire);
    if (probe == nullptr || !probe->observes(context))
    {
        observer_hook_context_rejected.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    observer_hook_accepted.fetch_add(1, std::memory_order_relaxed);
    return probe;
}

void STDMETHODCALLTYPE hook_draw_indexed(
    ID3D11DeviceContext *context, UINT index_count, UINT start_index, INT base_vertex)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
        probe->record_draw_indexed(index_count, start_index, base_vertex);
    original_entry(original_draw_indexed)(context, index_count, start_index, base_vertex);
}

void STDMETHODCALLTYPE hook_draw(ID3D11DeviceContext *context, UINT vertex_count, UINT start_vertex)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
        probe->record_draw(vertex_count, start_vertex);
    original_entry(original_draw)(context, vertex_count, start_vertex);
}

void STDMETHODCALLTYPE hook_draw_indexed_instanced(
    ID3D11DeviceContext *context, UINT index_count_per_instance, UINT instance_count,
    UINT start_index, INT base_vertex, UINT start_instance)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
    {
        probe->record_draw_indexed_instanced(
            index_count_per_instance, instance_count, start_index, base_vertex, start_instance);
    }
    original_entry(original_draw_indexed_instanced)(
        context, index_count_per_instance, instance_count, start_index, base_vertex, start_instance);
}

void STDMETHODCALLTYPE hook_draw_instanced(
    ID3D11DeviceContext *context, UINT vertex_count_per_instance, UINT instance_count,
    UINT start_vertex, UINT start_instance)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
    {
        probe->record_draw_instanced(
            vertex_count_per_instance, instance_count, start_vertex, start_instance);
    }
    original_entry(original_draw_instanced)(context, vertex_count_per_instance, instance_count, start_vertex, start_instance);
}

void STDMETHODCALLTYPE hook_draw_indexed_instanced_indirect(
    ID3D11DeviceContext *context, ID3D11Buffer *arguments, UINT offset)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
        probe->record_draw_indexed_instanced_indirect(arguments, offset);
    original_entry(original_draw_indexed_instanced_indirect)(context, arguments, offset);
}

void STDMETHODCALLTYPE hook_draw_instanced_indirect(
    ID3D11DeviceContext *context, ID3D11Buffer *arguments, UINT offset)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
        probe->record_draw_instanced_indirect(arguments, offset);
    original_entry(original_draw_instanced_indirect)(context, arguments, offset);
}

void STDMETHODCALLTYPE hook_dispatch(ID3D11DeviceContext *context, UINT x, UINT y, UINT z)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
        probe->record_dispatch(x, y, z);
    original_entry(original_dispatch)(context, x, y, z);
}

void STDMETHODCALLTYPE hook_dispatch_indirect(
    ID3D11DeviceContext *context, ID3D11Buffer *arguments, UINT offset)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
        probe->record_dispatch_indirect(arguments, offset);
    original_entry(original_dispatch_indirect)(context, arguments, offset);
}

void STDMETHODCALLTYPE hook_copy_subresource_region(
    ID3D11DeviceContext *context, ID3D11Resource *destination, UINT destination_subresource,
    UINT destination_x, UINT destination_y, UINT destination_z, ID3D11Resource *source,
    UINT source_subresource, const D3D11_BOX *source_box)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
    {
        probe->record_copy_subresource_region(
            destination, destination_subresource, destination_x, destination_y, destination_z,
            source, source_subresource, source_box);
    }
    original_entry(original_copy_subresource_region)(
        context, destination, destination_subresource, destination_x, destination_y, destination_z,
        source, source_subresource, source_box);
}

void STDMETHODCALLTYPE hook_copy_resource(
    ID3D11DeviceContext *context, ID3D11Resource *destination, ID3D11Resource *source)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
        probe->record_copy_resource(destination, source);
    original_entry(original_copy_resource)(context, destination, source);
}

void STDMETHODCALLTYPE hook_update_subresource(
    ID3D11DeviceContext *context, ID3D11Resource *destination, UINT destination_subresource,
    const D3D11_BOX *destination_box, const void *source_data, UINT source_row_pitch,
    UINT source_depth_pitch)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
    {
        probe->record_update_subresource(
            destination, destination_subresource, destination_box, source_row_pitch, source_depth_pitch);
    }
    original_entry(original_update_subresource)(
        context, destination, destination_subresource, destination_box, source_data,
        source_row_pitch, source_depth_pitch);
}

void STDMETHODCALLTYPE hook_copy_structure_count(
    ID3D11DeviceContext *context, ID3D11Buffer *destination, UINT destination_offset,
    ID3D11UnorderedAccessView *source)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
        probe->record_copy_structure_count(destination, destination_offset, source);
    original_entry(original_copy_structure_count)(context, destination, destination_offset, source);
}

void STDMETHODCALLTYPE hook_clear_uav_uint(
    ID3D11DeviceContext *context, ID3D11UnorderedAccessView *view, const UINT values[4])
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
        probe->record_clear_uav_uint(view, values);
    original_entry(original_clear_uav_uint)(context, view, values);
}

void STDMETHODCALLTYPE hook_clear_uav_float(
    ID3D11DeviceContext *context, ID3D11UnorderedAccessView *view, const FLOAT values[4])
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
        probe->record_clear_uav_float(view, values);
    original_entry(original_clear_uav_float)(context, view, values);
}

void STDMETHODCALLTYPE hook_resolve_subresource(
    ID3D11DeviceContext *context, ID3D11Resource *destination, UINT destination_subresource,
    ID3D11Resource *source, UINT source_subresource, DXGI_FORMAT format)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
    {
        probe->record_resolve_subresource(
            destination, destination_subresource, source, source_subresource, format);
    }
    original_entry(original_resolve_subresource)(
        context, destination, destination_subresource, source, source_subresource, format);
}

void STDMETHODCALLTYPE hook_execute_command_list(
    ID3D11DeviceContext *context, ID3D11CommandList *command_list, BOOL restore_state)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
        probe->record_execute_command_list(command_list, restore_state);
    original_entry(original_execute_command_list)(context, command_list, restore_state);
}

void STDMETHODCALLTYPE hook_cs_set_shader_resources(
    ID3D11DeviceContext *context, UINT start_slot, UINT count,
    ID3D11ShaderResourceView *const *views)
{
    d3d11_action_probe *probe = observer_for(context);
    d3d11_action_probe::runtime_callback_dispatch dispatch;
    if (probe != nullptr)
        dispatch = probe->record_cs_set_shader_resources(start_slot, count, views);
    original_entry(original_cs_set_shader_resources)(context, start_slot, count, views);
    if (probe != nullptr)
        probe->finish_runtime_action_after(dispatch);
}

void STDMETHODCALLTYPE hook_cs_set_unordered_access_views(
    ID3D11DeviceContext *context, UINT start_slot, UINT count,
    ID3D11UnorderedAccessView *const *views, const UINT *initial_counts)
{
    d3d11_action_probe *probe = observer_for(context);
    d3d11_action_probe::runtime_callback_dispatch dispatch;
    if (probe != nullptr)
        dispatch = probe->record_cs_set_unordered_access_views(start_slot, count, views, initial_counts);
    original_entry(original_cs_set_unordered_access_views)(context, start_slot, count, views, initial_counts);
    if (probe != nullptr)
        probe->finish_runtime_action_after(dispatch);
}

void STDMETHODCALLTYPE hook_cs_set_shader(
    ID3D11DeviceContext *context, ID3D11ComputeShader *shader,
    ID3D11ClassInstance *const *class_instances, UINT class_instance_count)
{
    d3d11_action_probe *probe = observer_for(context);
    d3d11_action_probe::runtime_callback_dispatch dispatch;
    if (probe != nullptr)
        dispatch = probe->record_cs_set_shader(shader, class_instance_count);
    original_entry(original_cs_set_shader)(context, shader, class_instances, class_instance_count);
    if (probe != nullptr)
        probe->finish_runtime_action_after(dispatch);
}

void STDMETHODCALLTYPE hook_cs_set_constant_buffers(
    ID3D11DeviceContext *context, UINT start_slot, UINT count, ID3D11Buffer *const *buffers)
{
    d3d11_action_probe *probe = observer_for(context);
    d3d11_action_probe::runtime_callback_dispatch dispatch;
    if (probe != nullptr)
        dispatch = probe->record_cs_set_constant_buffers(start_slot, count, buffers);
    original_entry(original_cs_set_constant_buffers)(context, start_slot, count, buffers);
    if (probe != nullptr)
        probe->finish_runtime_action_after(dispatch);
}

void STDMETHODCALLTYPE hook_ps_set_shader_resources(
    ID3D11DeviceContext *context, UINT start_slot, UINT count,
    ID3D11ShaderResourceView *const *views)
{
    d3d11_action_probe *probe = observer_for(context);
    d3d11_action_probe::runtime_callback_dispatch dispatch;
    if (probe != nullptr)
        dispatch = probe->record_ps_set_shader_resources(start_slot, count, views);
    original_entry(original_ps_set_shader_resources)(context, start_slot, count, views);
    if (probe != nullptr)
        probe->finish_runtime_action_after(dispatch);
}

void STDMETHODCALLTYPE hook_om_set_render_targets(
    ID3D11DeviceContext *context, UINT render_target_count,
    ID3D11RenderTargetView *const *render_targets, ID3D11DepthStencilView *depth_stencil)
{
    d3d11_action_probe *probe = observer_for(context);
    d3d11_action_probe::runtime_callback_dispatch dispatch;
    if (probe != nullptr)
        dispatch = probe->record_om_set_render_targets(render_target_count, render_targets, depth_stencil);
    original_entry(original_om_set_render_targets)(context, render_target_count, render_targets, depth_stencil);
    if (probe != nullptr)
        probe->finish_runtime_action_after(dispatch);
}

void STDMETHODCALLTYPE hook_om_set_render_targets_and_uavs(
    ID3D11DeviceContext *context, UINT render_target_count,
    ID3D11RenderTargetView *const *render_targets, ID3D11DepthStencilView *depth_stencil,
    UINT uav_start_slot, UINT uav_count, ID3D11UnorderedAccessView *const *uavs,
    const UINT *initial_counts)
{
    if (d3d11_action_probe *probe = probe_for(context); probe != nullptr)
    {
        probe->record_om_set_render_targets_and_uavs(
            render_target_count, render_targets, depth_stencil, uav_start_slot,
            uav_count, uavs, initial_counts);
    }
    original_entry(original_om_set_render_targets_and_uavs)(
        context, render_target_count, render_targets, depth_stencil, uav_start_slot,
        uav_count, uavs, initial_counts);
}

} // namespace

d3d11_action_probe::d3d11_action_probe()
{
    actions_.reserve(maximum_actions);
    resources_.reserve(maximum_resources);
    objects_.reserve(maximum_objects);
    troubleshoot_decisions_.reserve(maximum_troubleshoot_decisions);
}

d3d11_action_probe::~d3d11_action_probe()
{
    d3d11_action_probe *expected = this;
    if (active_probe.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel) &&
        native_function_source_)
    {
        std::scoped_lock lock(d3d11_native_diagnostic::installation_mutex);
        std::string error;
        stop_d3d11_sdk_evaluation_diagnostic(this);
        if (!d3d11_native_diagnostic::stop(error))
            OutputDebugStringA(error.c_str());
    }
}

void d3d11_action_probe::set_output_directory(const wchar_t *directory) noexcept
{
    std::scoped_lock lock(mutex_);
    output_directory_.fill(L'\0');
    if (directory != nullptr)
        wcsncpy_s(output_directory_.data(), output_directory_.size(), directory, _TRUNCATE);
}

void d3d11_action_probe::set_external_event_drop_counter(
    const std::atomic<std::uint64_t> *counter) noexcept
{
    std::scoped_lock lock(mutex_);
    external_event_drop_counter_ = counter;
}

void d3d11_action_probe::set_runtime_pair_callback(
    d3d11_runtime_pair_callback callback, void *context) noexcept
{
    std::scoped_lock lock(mutex_);
    runtime_callback_ = callback;
    runtime_callback_context_ = context;
}

void d3d11_action_probe::set_runtime_a_callback(
    void (*callback)(void *, ID3D11DeviceContext *, d3d11_a_checkpoint) noexcept, void *owner) noexcept
{
    std::scoped_lock lock(mutex_);
    runtime_a_callback_ = callback;
    runtime_a_callback_owner_ = owner;
}

d3d11_runtime_preset_load_result d3d11_action_probe::load_runtime_preset(
    const wchar_t *path,
    const runtime_preset_environment *environment) noexcept
{
    d3d11_runtime_preset pending_preset;
    const d3d11_runtime_preset_load_result result = pending_preset.load(path, environment);
    if (!result.loaded || (result.requires_environment_gate && environment == nullptr))
        return result;

    std::scoped_lock lock(mutex_);
    activate_runtime_preset_locked(std::move(pending_preset));
    return result;
}

d3d11_runtime_preset_load_result d3d11_action_probe::load_runtime_preset_content(
    std::string_view content,
    const runtime_preset_environment *environment) noexcept
{
    d3d11_runtime_preset pending_preset;
    const auto result = pending_preset.load_content(content, environment);
    if (!result.loaded || (result.requires_environment_gate && environment == nullptr))
        return result;

    std::scoped_lock lock(mutex_);
    activate_runtime_preset_locked(std::move(pending_preset));
    return result;
}

void d3d11_action_probe::activate_runtime_preset_locked(
    d3d11_runtime_preset &&preset) noexcept
{
    runtime_preset_ = std::move(preset);
    runtime_state_ = d3d11_runtime_match_state::seeking;
    runtime_matcher_.reset_statistics();
    runtime_first_kind_observations_ = 0;
    runtime_first_value_rejections_ = 0;
    runtime_first_relation_rejections_ = 0;
    runtime_provisional_replacements_ = 0;
    runtime_completed_pairs_ = 0;
    runtime_last_pair_ = {};
    runtime_occurrence_selections_ = 0;
    runtime_occurrence_resets_ = 0;
    runtime_occurrences_.reset();
    runtime_frame_max_next_token_ = 0;
    runtime_last_frame_next_token_ = 0;
    runtime_last_frame_max_next_token_ = 0;
    runtime_last_first_values_.fill(0);
    runtime_last_first_value_count_ = 0;
    runtime_last_first_resource_described_ = false;
    reset_runtime_candidate_locked();
}

d3d11_runtime_match_status d3d11_action_probe::runtime_status() const noexcept
{
    std::scoped_lock lock(mutex_);
    d3d11_runtime_match_status result;
    result.state = runtime_state_;
    result.first_kind_observations = runtime_first_kind_observations_;
    result.first_value_rejections = runtime_first_value_rejections_;
    result.first_relation_rejections = runtime_first_relation_rejections_;
    result.last_first_values = runtime_last_first_values_;
    result.last_first_value_count = runtime_last_first_value_count_;
    result.last_first_resource_described = runtime_last_first_resource_described_;
    result.candidate_starts = runtime_matcher_.candidate_starts();
    result.candidate_rejections = runtime_matcher_.candidate_rejections();
    result.provisional_replacements = runtime_provisional_replacements_;
    result.cluster_binding_replacements = runtime_matcher_.binding_replacements();
    result.complete_matches = runtime_completed_pairs_;
    result.last_pair = runtime_last_pair_;
    result.probe_complete_matches = runtime_matcher_.completed_candidates();
    result.occurrence_selections = runtime_occurrence_selections_;
    result.occurrence_resets = runtime_occurrence_resets_;
    result.occurrences = runtime_occurrences_.snapshot();
    result.last_rejected_action = runtime_matcher_.last_rejected_token();
    result.last_frame_next_token = runtime_last_frame_next_token_;
    result.last_frame_max_next_token = runtime_last_frame_max_next_token_;
    return result;
}

bool d3d11_action_probe::select_runtime_occurrence(std::uint32_t index) noexcept
{
    std::scoped_lock lock(mutex_);
    if (!runtime_preset_.loaded() || !runtime_occurrences_.select(index))
        return false;
    reset_runtime_candidate_locked();
    return true;
}

bool d3d11_action_probe::install(ID3D11DeviceContext *context) noexcept
{
    if (context == nullptr)
        return false;

    std::scoped_lock lock(mutex_);
    void **vtable = *reinterpret_cast<void ***>(context);
    if (vtable == nullptr)
        return false;
    if (hooked_vtable_ != nullptr)
        return hooked_vtable_ == vtable;

    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    if (device == nullptr)
        return false;

    active_probe.store(this, std::memory_order_release);
    bool ok = true;
    ok &= patch_vtable_slot(vtable, 8, reinterpret_cast<void *>(&hook_ps_set_shader_resources), original_ps_set_shader_resources);
    ok &= patch_vtable_slot(vtable, 12, reinterpret_cast<void *>(&hook_draw_indexed), original_draw_indexed);
    ok &= patch_vtable_slot(vtable, 13, reinterpret_cast<void *>(&hook_draw), original_draw);
    ok &= patch_vtable_slot(vtable, 20, reinterpret_cast<void *>(&hook_draw_indexed_instanced), original_draw_indexed_instanced);
    ok &= patch_vtable_slot(vtable, 21, reinterpret_cast<void *>(&hook_draw_instanced), original_draw_instanced);
    ok &= patch_vtable_slot(vtable, 33, reinterpret_cast<void *>(&hook_om_set_render_targets), original_om_set_render_targets);
    ok &= patch_vtable_slot(vtable, 34, reinterpret_cast<void *>(&hook_om_set_render_targets_and_uavs), original_om_set_render_targets_and_uavs);
    ok &= patch_vtable_slot(vtable, 39, reinterpret_cast<void *>(&hook_draw_indexed_instanced_indirect), original_draw_indexed_instanced_indirect);
    ok &= patch_vtable_slot(vtable, 40, reinterpret_cast<void *>(&hook_draw_instanced_indirect), original_draw_instanced_indirect);
    ok &= patch_vtable_slot(vtable, 41, reinterpret_cast<void *>(&hook_dispatch), original_dispatch);
    ok &= patch_vtable_slot(vtable, 42, reinterpret_cast<void *>(&hook_dispatch_indirect), original_dispatch_indirect);
    ok &= patch_vtable_slot(vtable, 46, reinterpret_cast<void *>(&hook_copy_subresource_region), original_copy_subresource_region);
    ok &= patch_vtable_slot(vtable, 47, reinterpret_cast<void *>(&hook_copy_resource), original_copy_resource);
    ok &= patch_vtable_slot(vtable, 48, reinterpret_cast<void *>(&hook_update_subresource), original_update_subresource);
    ok &= patch_vtable_slot(vtable, 49, reinterpret_cast<void *>(&hook_copy_structure_count), original_copy_structure_count);
    ok &= patch_vtable_slot(vtable, 51, reinterpret_cast<void *>(&hook_clear_uav_uint), original_clear_uav_uint);
    ok &= patch_vtable_slot(vtable, 52, reinterpret_cast<void *>(&hook_clear_uav_float), original_clear_uav_float);
    ok &= patch_vtable_slot(vtable, 57, reinterpret_cast<void *>(&hook_resolve_subresource), original_resolve_subresource);
    ok &= patch_vtable_slot(vtable, 58, reinterpret_cast<void *>(&hook_execute_command_list), original_execute_command_list);
    ok &= patch_vtable_slot(vtable, 67, reinterpret_cast<void *>(&hook_cs_set_shader_resources), original_cs_set_shader_resources);
    ok &= patch_vtable_slot(vtable, 68, reinterpret_cast<void *>(&hook_cs_set_unordered_access_views), original_cs_set_unordered_access_views);
    ok &= patch_vtable_slot(vtable, 69, reinterpret_cast<void *>(&hook_cs_set_shader), original_cs_set_shader);
    ok &= patch_vtable_slot(vtable, 71, reinterpret_cast<void *>(&hook_cs_set_constant_buffers), original_cs_set_constant_buffers);
    if (!ok)
        return false;

    context_ = context;
    device_ = std::move(device);
    hooked_vtable_ = vtable;
    return true;
}

bool d3d11_action_probe::install_native_diagnostic(ID3D11DeviceContext *context, std::string &error)
{
    if (!attach_event_source(context))
    {
        error = "Native D3D11 diagnostic context attachment failed.";
        return false;
    }
    native_function_source_ = true;
    active_probe.store(this, std::memory_order_release);
    if (!refresh_native_diagnostic(error))
        return false;
    wchar_t sdk_diagnostic[2] = {};
    if (GetEnvironmentVariableW(L"TWMN_DIAG_D3D11_SDK_EVALUATION", sdk_diagnostic, 2) == 1 &&
        sdk_diagnostic[0] == L'1')
        return start_d3d11_sdk_evaluation_diagnostic(this, output_directory_.data(), error);
    return true;
}

bool d3d11_action_probe::refresh_native_diagnostic(std::string &error)
{
    if (!native_function_source_)
        return true;
    std::scoped_lock lock(mutex_, d3d11_native_diagnostic::installation_mutex);
    if (!d3d11_native_diagnostic::begin(error))
        return false;
    void **table = *reinterpret_cast<void ***>(context_);
    bool changed = false;
#define TWMN_NATIVE_ROUTE(index, name) \
    if (!d3d11_native_diagnostic::entry_route<&hook_##name>::contains(table[index])) \
    { \
        if (!d3d11_native_diagnostic::entry_route<&hook_##name>::install(table[index], original_##name, error)) \
        { coverage_incomplete_ = true; return false; } \
        changed = true; \
    }
#include "d3d11_native_entry_routes.inl"
#undef TWMN_NATIVE_ROUTE
    // Observe transitions themselves, not only later ReShade callbacks. An SDK
    // can use a temporary context-state implementation and restore it before
    // the next public ReShade event; that temporary profile must not be missed.
    ComPtr<ID3D11DeviceContext1> context1;
    ComPtr<ID3D11Multithread> multithread;
    const auto install_transition = [&](void *target, auto callback, auto &original) {
        using route = d3d11_native_diagnostic::entry_route<decltype(callback)::value>;
        if (route::contains(target))
            return true;
        changed = true;
        return route::install(target, original, error);
    };
    if (SUCCEEDED(context_->QueryInterface(IID_PPV_ARGS(&context1))) &&
        !install_transition((*reinterpret_cast<void ***>(context1.Get()))[131],
            std::integral_constant<decltype(&hook_swap_state), &hook_swap_state>{}, original_swap_state))
    { coverage_incomplete_ = true; return false; }
    if (SUCCEEDED(context_->QueryInterface(IID_PPV_ARGS(&multithread))) &&
        !install_transition((*reinterpret_cast<void ***>(multithread.Get()))[5],
            std::integral_constant<decltype(&hook_multithread_protected), &hook_multithread_protected>{},
            original_multithread_protected))
    { coverage_incomplete_ = true; return false; }
    return !changed || d3d11_native_diagnostic::apply(error);
}

bool d3d11_action_probe::attach_event_source(ID3D11DeviceContext *context) noexcept
{
    if (context == nullptr)
        return false;
    std::scoped_lock lock(mutex_);
    if (context_ != nullptr && context_ != context)
        return false;
    ComPtr<ID3D11Device> device;
    context->GetDevice(&device);
    if (device == nullptr)
        return false;
    context_ = context;
    device_ = std::move(device);
    event_source_attached_ = true;
    return true;
}

bool d3d11_action_probe::request_capture(d3d11_probe_label label,
    std::uint64_t sweep_id, std::uint32_t sweep_frame) noexcept
{
    std::scoped_lock lock(mutex_);
    if (context_ == nullptr || (!event_source_attached_ && hooked_vtable_ == nullptr) ||
        effect_capture_busy(state_))
        return false;
    reset_capture_locked(label);
    sweep_id_ = sweep_id;
    sweep_frame_ = sweep_frame;
    external_event_drops_at_start_ = external_event_drop_counter_ != nullptr
        ? external_event_drop_counter_->load(std::memory_order_relaxed) : 0;
    state_ = d3d11_probe_state::recording;
    snapshot_initial_bindings_locked();
    if (overflowed_)
    {
        state_ = d3d11_probe_state::failed;
        return false;
    }
    return true;
}

void d3d11_action_probe::observe_present_before(
    std::uint64_t frame_id, ID3D11DeviceContext *present_context,
    ID3D11Texture2D *back_buffer) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ == d3d11_probe_state::recording)
    {
        frame_id_ = frame_id;
        const std::uint64_t present_resource = resource_id_locked(back_buffer);
        append_locked(action_kind::present_target, &present_resource, 1);
        troubleshoot_health_end_ = health_locked(present_context);
        observer_events_dropped_ = external_event_drop_counter_ != nullptr
            ? external_event_drop_counter_->load(std::memory_order_relaxed) -
                external_event_drops_at_start_ : 0;
        const bool written = write_capture_locked();
        state_ = written && !overflowed_ && !coverage_incomplete_ &&
            observer_events_dropped_ == 0
            ? d3d11_probe_state::captured : d3d11_probe_state::failed;
    }
    runtime_last_frame_next_token_ = runtime_matcher_.next_token();
    runtime_last_frame_max_next_token_ = runtime_frame_max_next_token_;
    runtime_frame_max_next_token_ = 0;
    // D3D11 supplies an immediate-context frame boundary. The same resolver
    // receives a closed-list boundary from D3D12; ranking itself is identical.
    const auto resolution = runtime_occurrences_.finish_scope(
        present_context == context_, runtime_preset_.scores_live_occurrences());
    if (resolution == runtime_occurrence_scope_result::selected)
        ++runtime_occurrence_selections_;
    else if (resolution == runtime_occurrence_scope_result::rediscover_short_scope ||
             resolution == runtime_occurrence_scope_result::rediscover_full_scope)
        ++runtime_occurrence_resets_;
    runtime_occurrences_.begin_scope();
    reset_runtime_candidate_locked();
}

d3d11_probe_status d3d11_action_probe::status() const noexcept
{
    std::scoped_lock lock(mutex_);
    d3d11_probe_status result;
    result.installed = context_ != nullptr &&
        (hooked_vtable_ != nullptr || event_source_attached_);
    result.state = state_;
    result.label = label_;
    result.frame_id = frame_id_;
    result.action_count = actions_.size();
    result.decision_count = troubleshoot_decisions_.size();
    result.overflowed = overflowed_;
    result.coverage_incomplete = coverage_incomplete_;
    result.observer_events_dropped = observer_events_dropped_;
    result.sweep_id = sweep_id_;
    result.sweep_frame = sweep_frame_;
    return result;
}

d3d11_probe_health d3d11_action_probe::health(
    ID3D11DeviceContext *present_context) const noexcept
{
    std::scoped_lock lock(mutex_);
    return health_locked(present_context);
}

d3d11_probe_health d3d11_action_probe::health_locked(
    ID3D11DeviceContext *present_context) const noexcept
{
    d3d11_probe_health result;
    result.installed = context_ != nullptr &&
        (hooked_vtable_ != nullptr || event_source_attached_);
    result.same_context = context_ != nullptr && context_ == present_context;
    result.probe_context = reinterpret_cast<std::uintptr_t>(context_);
    result.present_context = reinterpret_cast<std::uintptr_t>(present_context);
    result.probe_vtable = reinterpret_cast<std::uintptr_t>(hooked_vtable_);
    void **present_vtable = present_context != nullptr
        ? *reinterpret_cast<void ***>(present_context)
        : nullptr;
    result.present_vtable = reinterpret_cast<std::uintptr_t>(present_vtable);
    result.same_vtable = hooked_vtable_ != nullptr && hooked_vtable_ == present_vtable;
    result.hooks_intact = hooked_vtable_ != nullptr &&
        hooked_vtable_[8] == reinterpret_cast<void *>(&hook_ps_set_shader_resources) &&
        hooked_vtable_[33] == reinterpret_cast<void *>(&hook_om_set_render_targets) &&
        hooked_vtable_[67] == reinterpret_cast<void *>(&hook_cs_set_shader_resources) &&
        hooked_vtable_[68] == reinterpret_cast<void *>(&hook_cs_set_unordered_access_views) &&
        hooked_vtable_[69] == reinterpret_cast<void *>(&hook_cs_set_shader) &&
        hooked_vtable_[71] == reinterpret_cast<void *>(&hook_cs_set_constant_buffers);
    if (native_function_source_ && present_vtable != nullptr)
    {
        result.hooks_intact = true;
#define TWMN_NATIVE_ROUTE(index, name) \
        result.hooks_intact &= d3d11_native_diagnostic::entry_route<&hook_##name>::contains(present_vtable[index]);
#include "d3d11_native_entry_routes.inl"
#undef TWMN_NATIVE_ROUTE
    }
    result.suppressed_on_caller_thread = suppress_probe_observation;
    result.hook_entries = observer_hook_entries.load(std::memory_order_relaxed);
    result.hook_accepted = observer_hook_accepted.load(std::memory_order_relaxed);
    result.hook_context_rejected = observer_hook_context_rejected.load(std::memory_order_relaxed);
    result.hook_suppressed = observer_hook_suppressed.load(std::memory_order_relaxed);
    result.capture_hook_entries = capture_hook_entries.load(std::memory_order_relaxed);
    result.capture_hook_accepted = capture_hook_accepted.load(std::memory_order_relaxed);
    result.capture_hook_rejected = capture_hook_rejected.load(std::memory_order_relaxed);
    result.capture_hook_suppressed = capture_hook_suppressed.load(std::memory_order_relaxed);
    return result;
}

std::array<d3d11_native_hook_slot, 9> d3d11_action_probe::native_hook_slots(
    ID3D11DeviceContext *context) const noexcept
{
    std::scoped_lock lock(mutex_);
    const auto slot = [](std::uint32_t index, auto replacement, auto original) {
        return d3d11_native_hook_slot{index, 0, 0,
            reinterpret_cast<std::uintptr_t>(replacement),
            reinterpret_cast<std::uintptr_t>(original)};
    };
    std::array result = {
        slot(8, &hook_ps_set_shader_resources, original_ps_set_shader_resources),
        slot(12, &hook_draw_indexed, original_draw_indexed),
        slot(33, &hook_om_set_render_targets, original_om_set_render_targets),
        slot(41, &hook_dispatch, original_dispatch),
        slot(47, &hook_copy_resource, original_copy_resource),
        slot(67, &hook_cs_set_shader_resources, original_cs_set_shader_resources),
        slot(68, &hook_cs_set_unordered_access_views, original_cs_set_unordered_access_views),
        slot(69, &hook_cs_set_shader, original_cs_set_shader),
        slot(71, &hook_cs_set_constant_buffers, original_cs_set_constant_buffers)};
    if (context != nullptr)
    {
        void **vtable = *reinterpret_cast<void ***>(context);
        for (auto &entry : result)
        {
            entry.address = reinterpret_cast<std::uintptr_t>(vtable + entry.index);
            entry.current = reinterpret_cast<std::uintptr_t>(vtable[entry.index]);
        }
    }
    return result;
}

bool d3d11_action_probe::is_recording(ID3D11DeviceContext *context) const noexcept
{
    std::scoped_lock lock(mutex_);
    return state_ == d3d11_probe_state::recording && context_ == context;
}

bool d3d11_action_probe::observes(ID3D11DeviceContext *context) const noexcept
{
    std::scoped_lock lock(mutex_);
    return context_ == context && (hooked_vtable_ != nullptr || native_function_source_);
}

const char *d3d11_action_probe::action_name(action_kind kind) noexcept
{
    static constexpr const char *names[] = {
        "resource_definition",
        "initial_binding_snapshot",
        "draw_indexed",
        "draw",
        "draw_indexed_instanced",
        "draw_instanced",
        "draw_auto_or_zero",
        "draw_indexed_instanced_indirect",
        "draw_instanced_indirect",
        "dispatch",
        "dispatch_indirect",
        "copy_subresource_region",
        "copy_resource",
        "copy_buffer_region",
        "update_subresource",
        "update_buffer_region",
        "copy_structure_count",
        "clear_uav_uint",
        "clear_uav_float",
        "clear_rtv",
        "clear_dsv",
        "generate_mips",
        "resource_destroy",
        "mapped_write",
        "resolve_subresource",
        "execute_command_list",
        "cs_set_shader_resources",
        "cs_set_unordered_access_views",
        "cs_set_shader",
        "cs_set_constant_buffers",
        "ps_set_shader_resources",
        "ps_set_shader",
        "graphics_shader_stage",
        "graphics_shader_stage_resources",
        "shader_stage_constant_buffers",
        "stream_output_buffers",
        "ia_vertex_buffers",
        "ia_index_buffer",
        "sampler_bindings",
        "graphics_fixed_state",
        "om_set_render_targets",
        "om_set_unordered_access_views",
        "om_set_render_targets_and_uavs",
        "present_target",
    };
    const std::size_t index = static_cast<std::size_t>(kind);
    return index < sizeof(names) / sizeof(names[0]) ? names[index] : "unknown";
}

const char *d3d11_action_probe::runtime_action_name(d3d11_runtime_action_kind kind) noexcept
{
    static constexpr const char *names[] = {
        "shader_resource",
        "cs_shader_resource",
        "cs_unordered_access",
        "cs_shader",
        "cs_constant_buffer",
        "ps_shader_resource",
        "ps_shader",
        "om_render_targets",
    };
    const std::size_t index = static_cast<std::size_t>(kind);
    return index < sizeof(names) / sizeof(names[0]) ? names[index] : "unknown";
}

const char *d3d11_action_probe::troubleshoot_outcome_name(troubleshoot_outcome outcome) noexcept
{
    static constexpr const char *names[] = {
        "seeking_miss",
        "candidate_started",
        "candidate_start_failed",
        "token_advanced",
        "cluster_completed",
        "cluster_search_miss",
        "cluster_attempt_rejected",
        "cluster_attempt_restarted",
        "candidate_completed",
        "candidate_rejected",
        "candidate_restarted",
        "candidate_restart_failed",
        "bind_failed",
        "capture_failed",
        "invalid_configuration",
    };
    const std::size_t index = static_cast<std::size_t>(outcome);
    return index < sizeof(names) / sizeof(names[0]) ? names[index] : "unknown";
}

void d3d11_action_probe::reset_runtime_candidate_locked() noexcept
{
    runtime_matcher_.reset();
    runtime_a_source_.Reset();
    runtime_candidate_first_resource_.Reset();
    runtime_occurrence_pending_ = {};
    runtime_cluster_probe_snapshot_ = {};
    runtime_first_preferred_score_ = {};
    runtime_a_desc_ = {};
    runtime_output_desc_ = {};
    runtime_state_ = runtime_preset_.loaded()
        ? d3d11_runtime_match_state::seeking
        : d3d11_runtime_match_state::disabled;
}

bool d3d11_action_probe::describe_srv_texture(
    ID3D11ShaderResourceView *view, ComPtr<ID3D11Texture2D> &texture,
    D3D11_TEXTURE2D_DESC &desc) const noexcept
{
    texture.Reset();
    desc = {};
    if (view == nullptr)
        return false;
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    if (resource == nullptr || FAILED(resource.As(&texture)))
        return false;
    texture->GetDesc(&desc);
    return desc.Width != 0 && desc.Height != 0 && desc.MipLevels == 1 &&
        desc.ArraySize == 1 && desc.SampleDesc.Count == 1;
}

bool d3d11_action_probe::describe_uav_texture(
    ID3D11UnorderedAccessView *view, ComPtr<ID3D11Texture2D> &texture,
    D3D11_TEXTURE2D_DESC &desc) const noexcept
{
    texture.Reset();
    desc = {};
    if (view == nullptr)
        return false;
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    if (resource == nullptr || FAILED(resource.As(&texture)))
        return false;
    texture->GetDesc(&desc);
    return desc.Width != 0 && desc.Height != 0 && desc.MipLevels == 1 &&
        desc.ArraySize == 1 && desc.SampleDesc.Count == 1;
}

bool d3d11_action_probe::describe_rtv_texture(
    ID3D11RenderTargetView *view, ComPtr<ID3D11Texture2D> &texture,
    D3D11_TEXTURE2D_DESC &desc) const noexcept
{
    texture.Reset();
    desc = {};
    if (view == nullptr)
        return false;
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    if (resource == nullptr || FAILED(resource.As(&texture)))
        return false;
    texture->GetDesc(&desc);
    return desc.Width != 0 && desc.Height != 0 && desc.MipLevels == 1 &&
        desc.ArraySize == 1 && desc.SampleDesc.Count == 1;
}

bool d3d11_action_probe::snapshot_runtime_a_locked() noexcept
{
    if (device_ == nullptr || context_ == nullptr || runtime_a_source_ == nullptr ||
        (hooked_vtable_ != nullptr && original_copy_resource == nullptr))
        return false;

    bool recreate = runtime_a_texture_ == nullptr || runtime_a_view_ == nullptr;
    if (!recreate)
    {
        D3D11_TEXTURE2D_DESC current = {};
        runtime_a_texture_->GetDesc(&current);
        recreate = current.Width != runtime_a_desc_.Width ||
            current.Height != runtime_a_desc_.Height ||
            current.Format != runtime_a_desc_.Format ||
            current.MipLevels != runtime_a_desc_.MipLevels ||
            current.ArraySize != runtime_a_desc_.ArraySize ||
            current.SampleDesc.Count != runtime_a_desc_.SampleDesc.Count;
    }
    if (recreate)
    {
        runtime_a_view_.Reset();
        runtime_a_texture_.Reset();
        D3D11_TEXTURE2D_DESC snapshot_desc = runtime_a_desc_;
        snapshot_desc.Usage = D3D11_USAGE_DEFAULT;
        snapshot_desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        snapshot_desc.CPUAccessFlags = 0;
        snapshot_desc.MiscFlags = 0;
        if (FAILED(device_->CreateTexture2D(&snapshot_desc, nullptr, &runtime_a_texture_)) ||
            FAILED(device_->CreateShaderResourceView(runtime_a_texture_.Get(), nullptr, &runtime_a_view_)))
        {
            runtime_a_view_.Reset();
            runtime_a_texture_.Reset();
            return false;
        }
    }

    if (hooked_vtable_ != nullptr)
        original_copy_resource(context_, runtime_a_texture_.Get(), runtime_a_source_.Get());
    else
        context_->CopyResource(runtime_a_texture_.Get(), runtime_a_source_.Get());
    if (runtime_a_callback_ != nullptr && !runtime_occurrences_.discovering())
    {
        const bool previous_suppression = suppress_probe_observation;
        suppress_probe_observation = true;
        runtime_a_callback_(runtime_a_callback_owner_, context_, d3d11_a_checkpoint::image_captured);
        suppress_probe_observation = previous_suppression;
    }
    return true;
}

bool d3d11_action_probe::runtime_relation_matches_locked(
    d3d11_runtime_resource_relation relation,
    const D3D11_TEXTURE2D_DESC *resource_desc) const noexcept
{
    if (relation == d3d11_runtime_resource_relation::any)
        return true;
    if (resource_desc == nullptr)
        return false;
    if (relation == d3d11_runtime_resource_relation::same_dimensions_as_a)
    {
        return runtime_a_source_ != nullptr &&
            resource_desc->Width == runtime_a_desc_.Width &&
            resource_desc->Height == runtime_a_desc_.Height;
    }
    if (relation == d3d11_runtime_resource_relation::larger_than_a)
    {
        return runtime_a_source_ != nullptr &&
            resource_desc->Width > runtime_a_desc_.Width &&
            resource_desc->Height > runtime_a_desc_.Height;
    }
    if (relation == d3d11_runtime_resource_relation::same_dimensions_as_output)
    {
        return runtime_output_desc_.Width != 0 &&
            resource_desc->Width == runtime_output_desc_.Width &&
            resource_desc->Height == runtime_output_desc_.Height;
    }
    return false;
}

d3d11_action_probe::runtime_callback_dispatch d3d11_action_probe::observe_runtime_action_locked(
    d3d11_runtime_action_kind kind,
    const std::uint64_t *values,
    std::size_t value_count,
    ID3D11ShaderResourceView *srv,
    ID3D11Resource *resource,
    const D3D11_TEXTURE2D_DESC *resource_desc) noexcept
{
    runtime_callback_dispatch dispatch;
    if (runtime_state_ == d3d11_runtime_match_state::disabled ||
        !runtime_preset_.loaded() || values == nullptr)
    {
        return dispatch;
    }

    const bool record_troubleshoot = state_ == d3d11_probe_state::recording &&
        label_ == d3d11_probe_label::troubleshoot;
    troubleshoot_decision decision;
    if (record_troubleshoot)
    {
        decision.sequence = ++troubleshoot_sequence_;
        decision.source_action_index = actions_.empty() ? SIZE_MAX : actions_.size() - 1;
        decision.kind = kind;
        decision.value_count = std::min(value_count, decision.values.size());
        std::copy_n(values, decision.value_count, decision.values.begin());
        decision.state_before = runtime_state_;
        decision.expected_token_before = runtime_state_ == d3d11_runtime_match_state::seeking
            ? 0
            : runtime_matcher_.next_token();

        const d3d11_runtime_token *expected = runtime_preset_.token(decision.expected_token_before);
        if (expected != nullptr)
        {
            decision.expected_is_cluster_start =
                runtime_preset_.is_cluster_start(decision.expected_token_before);
            decision.expected_values_match = runtime_preset_.matches(
                decision.expected_token_before, kind, { values, value_count });
            decision.expected_relation_match = runtime_relation_matches_locked(
                expected->relation, resource_desc);
        }
        const d3d11_runtime_token *first = runtime_preset_.token(0);
        if (first != nullptr)
        {
            decision.first_values_match = runtime_preset_.matches(0, kind, { values, value_count });
            decision.first_relation_match = runtime_relation_matches_locked(first->relation, resource_desc);
        }
    }

    const auto record_decision = [&](troubleshoot_outcome outcome) noexcept {
        if (!record_troubleshoot)
            return;
        decision.outcome = outcome;
        decision.state_after = runtime_state_;
        decision.expected_token_after = runtime_matcher_.next_token();
        decision.starts_after = runtime_matcher_.candidate_starts();
        decision.rejections_after = runtime_matcher_.candidate_rejections();
        decision.complete_after = runtime_matcher_.completed_candidates();
        if (troubleshoot_decisions_.size() >= maximum_troubleshoot_decisions)
        {
            overflowed_ = true;
            return;
        }
        troubleshoot_decisions_.push_back(decision);
    };

    const d3d11_runtime_token *first_token = runtime_preset_.token(0);
    if (first_token != nullptr && runtime_preset_.kind_matches(0, kind))
    {
        ++runtime_first_kind_observations_;
        runtime_last_first_values_.fill(0);
        runtime_last_first_value_count_ = std::min(value_count, runtime_last_first_values_.size());
        std::copy_n(values, runtime_last_first_value_count_, runtime_last_first_values_.begin());
        runtime_last_first_resource_described_ = resource_desc != nullptr;
        if (!runtime_preset_.matches(0, kind, { values, value_count }))
            ++runtime_first_value_rejections_;
        else if (first_token->relation_mode == runtime_condition_mode::required &&
            !runtime_relation_matches_locked(first_token->relation, resource_desc))
            ++runtime_first_relation_rejections_;
    }

    runtime_candidate_score matched_score;
    const auto token_matches = [&](std::size_t index) noexcept {
        const d3d11_runtime_token *token = runtime_preset_.token(index);
        runtime_candidate_score score;
        if (token == nullptr || !runtime_preset_.matches(index, kind, { values, value_count }, &score))
            return false;
        const bool related = runtime_relation_matches_locked(token->relation, resource_desc);
        if ((token->relation_mode == runtime_condition_mode::required && !related) ||
            !runtime_preset_.preferred_score_passes(index, score, related))
            return false;
        matched_score = runtime_preset_.include_relation_score(index, score, related);
        return true;
    };
    const auto bind_role = [&](std::size_t index) noexcept -> bool {
        const d3d11_runtime_token *token = runtime_preset_.token(index);
        if (token == nullptr || token->bind_role == d3d11_runtime_resource_role::none)
            return true;
        if (resource == nullptr || resource_desc == nullptr)
            return false;
        if (token->bind_role == d3d11_runtime_resource_role::capture_a)
        {
            ComPtr<ID3D11Texture2D> texture;
            if (FAILED(resource->QueryInterface(IID_PPV_ARGS(&texture))))
                return false;
            runtime_a_source_ = std::move(texture);
            runtime_a_desc_ = *resource_desc;
            if (runtime_a_callback_ != nullptr && !runtime_occurrences_.discovering() &&
                runtime_occurrences_.captures_candidate(runtime_occurrence_pending_.ordinal,
                    runtime_preset_.scores_live_occurrences()))
            {
                const bool previous_suppression = suppress_probe_observation;
                suppress_probe_observation = true;
                runtime_a_callback_(runtime_a_callback_owner_, context_, d3d11_a_checkpoint::input_bound);
                suppress_probe_observation = previous_suppression;
            }
        }
        else if (token->bind_role == d3d11_runtime_resource_role::output_extent)
        {
            runtime_output_desc_ = *resource_desc;
        }
        else if (token->bind_role == d3d11_runtime_resource_role::capture_b)
        {
            if (srv == nullptr)
                return false;
        }
        return true;
    };
    const auto finish_match = [&](std::size_t index) noexcept -> bool {
        {
            if (index == runtime_preset_.capture_a_index())
            {
                if (runtime_a_source_ == nullptr || runtime_a_desc_.Width == 0 ||
                    runtime_a_desc_.Height == 0)
                    return false;
                auto &probe = runtime_occurrence_pending_;
                probe.a_resource = reinterpret_cast<std::uintptr_t>(runtime_a_source_.Get());
                probe.a_width = runtime_a_desc_.Width;
                probe.a_height = runtime_a_desc_.Height;
                probe.a_format = runtime_a_desc_.Format;
                probe.a_flags = runtime_a_desc_.BindFlags;
            }
            if (index == runtime_preset_.capture_b_index())
            {
                if (srv == nullptr || resource == nullptr || resource_desc == nullptr)
                    return false;
                auto &probe = runtime_occurrence_pending_;
                probe.b_resource = reinterpret_cast<std::uintptr_t>(resource);
                probe.b_width = resource_desc->Width;
                probe.b_height = resource_desc->Height;
                probe.b_format = resource_desc->Format;
                probe.b_flags = resource_desc->BindFlags;
            }
        }
        const bool live_score = runtime_preset_.scores_live_occurrences();
        if (!runtime_occurrences_.captures_candidate(runtime_occurrence_pending_.ordinal, live_score))
            return true;
        if (index == runtime_preset_.capture_a_index() && !snapshot_runtime_a_locked())
            return false;
        if (index != runtime_preset_.capture_b_index())
            return true;
        if (!runtime_occurrences_.accepts_completed(runtime_occurrence_pending_.ordinal,
                runtime_occurrence_score(runtime_occurrence_pending_.preferred_score,
                    runtime_occurrence_pending_.preferred_maximum), live_score))
            return true; // Ranked below the resolved candidate, not a GPU failure.
        if (runtime_a_view_ == nullptr || srv == nullptr || resource == nullptr || resource_desc == nullptr)
            return false;

        dispatch.a_view = runtime_a_view_;
        dispatch.b_view = srv;
        dispatch.b_resource = resource;
        dispatch.callback = runtime_callback_;
        dispatch.owner = this;
        dispatch.context = runtime_callback_context_;
        dispatch.candidate.context = context_;
        dispatch.candidate.a = dispatch.a_view.Get();
        dispatch.candidate.b = dispatch.b_view.Get();
        dispatch.candidate.b_resource = dispatch.b_resource.Get();
        dispatch.candidate.a_width = runtime_a_desc_.Width;
        dispatch.candidate.a_height = runtime_a_desc_.Height;
        dispatch.candidate.a_format = runtime_a_desc_.Format;
        dispatch.candidate.b_width = resource_desc->Width;
        dispatch.candidate.b_height = resource_desc->Height;
        dispatch.candidate.b_format = resource_desc->Format;
        return true;
    };
    const auto clear_candidate_resources = [&]() noexcept {
        runtime_a_source_.Reset();
        runtime_candidate_first_resource_.Reset();
        runtime_a_desc_ = {};
        runtime_output_desc_ = {};
        runtime_cluster_a_source_snapshot_.Reset();
        runtime_cluster_a_desc_snapshot_ = {};
        runtime_cluster_output_desc_snapshot_ = {};
        runtime_occurrence_pending_ = {};
        runtime_cluster_probe_snapshot_ = {};
        runtime_first_preferred_score_ = {};
    };
    // A new first-token identity may challenge an unfinished occurrence.
    // Prefer actual field evidence when present; unscored authored presets
    // retain progress ranking. Replacement/commit policy is shared with DX12.
    // Never rewind a committed A snapshot or a consumed resource identity.
    if (runtime_state_ == d3d11_runtime_match_state::matching &&
        runtime_candidate_first_resource_ != nullptr && resource != nullptr &&
        resource != runtime_candidate_first_resource_.Get() &&
        first_token != nullptr &&
        first_token->relation == d3d11_runtime_resource_relation::any &&
        token_matches(0))
    {
        const std::size_t next_token = runtime_matcher_.next_token();
        const bool identity_replaceable = runtime_candidate_identity_replaceable(
            next_token, [&](std::size_t index) noexcept {
                const auto *token = runtime_preset_.token(index);
                return token != nullptr &&
                    token->bind_role != d3d11_runtime_resource_role::none;
            });
        const runtime_candidate_competition competition = {
            runtime_candidate_phase::provisional, runtime_candidate_phase::provisional,
            matched_score.maximum != 0 ? runtime_candidate_tie::keep_earlier : runtime_candidate_tie::take_later,
            next_token <= runtime_preset_.capture_a_index(), identity_replaceable};
        if (runtime_replace_unfinished_candidate(runtime_matcher_,
                matched_score.maximum != 0 ? matched_score :
                    runtime_candidate_progress_score(1, runtime_preset_.action_count()),
                matched_score.maximum != 0 ? runtime_first_preferred_score_ :
                    runtime_candidate_progress_score(next_token, runtime_preset_.action_count()),
                competition, clear_candidate_resources))
            ++runtime_provisional_replacements_;
    }
    const runtime_cluster_result result = runtime_matcher_.observe(
        runtime_preset_.action_count(),
        [&](std::size_t index) noexcept { return runtime_preset_.is_cluster_start(index); },
        token_matches,
        [&]() noexcept {
            clear_candidate_resources();
            runtime_occurrence_pending_.ordinal = runtime_occurrences_.begin_candidate();
            return runtime_occurrences_.observes_start();
        },
        [&](std::size_t) noexcept {
            runtime_cluster_a_source_snapshot_ = runtime_a_source_;
            runtime_cluster_a_desc_snapshot_ = runtime_a_desc_;
            runtime_cluster_output_desc_snapshot_ = runtime_output_desc_;
            runtime_cluster_probe_snapshot_ = runtime_occurrence_pending_;
        },
        [&](std::size_t index) noexcept {
            if (!bind_role(index))
                return runtime_token_acceptance::bind_failed;
            if (index == 0)
            {
                runtime_candidate_first_resource_ = resource;
                runtime_first_preferred_score_ = matched_score;
            }
            runtime_occurrence_pending_.preferred_score += matched_score.score;
            runtime_occurrence_pending_.preferred_maximum += matched_score.maximum;
            if (!finish_match(index))
                return runtime_token_acceptance::capture_failed;
            return runtime_token_acceptance::accepted;
        },
        [&](std::size_t) noexcept {
            runtime_a_source_ = runtime_cluster_a_source_snapshot_;
            runtime_a_desc_ = runtime_cluster_a_desc_snapshot_;
            runtime_output_desc_ = runtime_cluster_output_desc_snapshot_;
            runtime_occurrence_pending_ = runtime_cluster_probe_snapshot_;
        },
        clear_candidate_resources,
        [&]() noexcept { return matched_score; },
        [&](std::size_t index) noexcept {
            // DX11 output_extent is metadata, and A is copied into private
            // scratch before the feature. Replacing this unconsumed binding
            // can recopy A; no B callback or published pair exists yet.
            const auto *token = runtime_preset_.token(index);
            return runtime_preset_.scores_live_occurrences() && token != nullptr &&
                token->bind_role == d3d11_runtime_resource_role::output_extent &&
                index < runtime_preset_.capture_b_index();
        });

    runtime_frame_max_next_token_ = std::max(runtime_frame_max_next_token_,
        runtime_matcher_.next_token());

    runtime_state_ = runtime_matcher_.state() == runtime_cluster_state::seeking_candidate
        ? d3d11_runtime_match_state::seeking
        : d3d11_runtime_match_state::matching;
    if (result.outcome == runtime_cluster_outcome::candidate_completed)
    {
        if (runtime_occurrences_.discovering())
        {
            runtime_occurrence_pending_.completed = true;
            runtime_occurrences_.record_completed(runtime_occurrence_pending_);
        }
        if (record_troubleshoot && dispatch.callback != nullptr)
        {
            dispatch.troubleshoot_sequence = decision.sequence;
        }
        clear_candidate_resources();
    }

    troubleshoot_outcome recorded_outcome = troubleshoot_outcome::invalid_configuration;
    switch (result.outcome)
    {
    case runtime_cluster_outcome::seeking_miss:
        recorded_outcome = troubleshoot_outcome::seeking_miss;
        break;
    case runtime_cluster_outcome::candidate_started:
        recorded_outcome = troubleshoot_outcome::candidate_started;
        break;
    case runtime_cluster_outcome::candidate_start_failed:
        recorded_outcome = troubleshoot_outcome::candidate_start_failed;
        break;
    case runtime_cluster_outcome::token_advanced:
        recorded_outcome = troubleshoot_outcome::token_advanced;
        break;
    case runtime_cluster_outcome::cluster_completed:
        recorded_outcome = troubleshoot_outcome::cluster_completed;
        break;
    case runtime_cluster_outcome::cluster_search_miss:
        recorded_outcome = troubleshoot_outcome::cluster_search_miss;
        break;
    case runtime_cluster_outcome::cluster_attempt_rejected:
        recorded_outcome = troubleshoot_outcome::cluster_attempt_rejected;
        break;
    case runtime_cluster_outcome::cluster_attempt_restarted:
        recorded_outcome = troubleshoot_outcome::cluster_attempt_restarted;
        break;
    case runtime_cluster_outcome::candidate_completed:
        recorded_outcome = troubleshoot_outcome::candidate_completed;
        break;
    case runtime_cluster_outcome::candidate_rejected:
        recorded_outcome = troubleshoot_outcome::candidate_rejected;
        break;
    case runtime_cluster_outcome::candidate_restarted:
        recorded_outcome = troubleshoot_outcome::candidate_restarted;
        break;
    case runtime_cluster_outcome::candidate_restart_failed:
        recorded_outcome = troubleshoot_outcome::candidate_restart_failed;
        break;
    case runtime_cluster_outcome::bind_failed:
        recorded_outcome = troubleshoot_outcome::bind_failed;
        break;
    case runtime_cluster_outcome::capture_failed:
        recorded_outcome = troubleshoot_outcome::capture_failed;
        break;
    case runtime_cluster_outcome::invalid_configuration:
        recorded_outcome = troubleshoot_outcome::invalid_configuration;
        break;
    }
    record_decision(recorded_outcome);
    return dispatch;
}

void d3d11_action_probe::dispatch_runtime_callback(runtime_callback_dispatch &dispatch) noexcept
{
    if (dispatch.callback == nullptr)
        return;
    suppress_probe_observation = true;
    const bool succeeded = dispatch.callback(dispatch.context, dispatch.candidate);
    suppress_probe_observation = false;
    if (dispatch.owner != nullptr)
        dispatch.owner->record_runtime_callback_result(dispatch.troubleshoot_sequence, succeeded,
            dispatch.candidate);
}

void d3d11_action_probe::record_runtime_callback_result(
    std::uint64_t sequence, bool succeeded, const d3d11_runtime_pair_candidate &pair) noexcept
{
    std::scoped_lock lock(mutex_);
    if (succeeded)
    {
        ++runtime_completed_pairs_;
        runtime_last_pair_ = {pair.a_width, pair.a_height, static_cast<std::uint32_t>(pair.a_format),
            pair.b_width, pair.b_height, static_cast<std::uint32_t>(pair.b_format)};
        runtime_occurrences_.completed();
    }
    if (sequence == 0)
        return;
    for (auto entry = troubleshoot_decisions_.rbegin(); entry != troubleshoot_decisions_.rend(); ++entry)
    {
        if (entry->sequence != sequence)
            continue;
        entry->callback_invoked = true;
        entry->callback_succeeded = succeeded;
        return;
    }
}

void d3d11_action_probe::append_locked(
    action_kind kind, const std::uint64_t *values, std::size_t value_count) noexcept
{
    if (state_ != d3d11_probe_state::recording)
        return;
    // ReShade observes submissions, while D3D11 predication can suppress
    // draws and resource operations on the GPU. Do not present those submitted
    // read/write edges as an executed resource chain.
    const bool content_operation =
        kind == action_kind::draw || kind == action_kind::draw_indexed ||
        kind == action_kind::draw_instanced || kind == action_kind::draw_indexed_instanced ||
        kind == action_kind::draw_instanced_indirect ||
        kind == action_kind::draw_indexed_instanced_indirect ||
        kind == action_kind::draw_auto_or_zero || kind == action_kind::dispatch ||
        kind == action_kind::dispatch_indirect || kind == action_kind::copy_resource ||
        kind == action_kind::copy_subresource_region ||
        kind == action_kind::copy_buffer_region || kind == action_kind::copy_structure_count ||
        kind == action_kind::update_subresource ||
        kind == action_kind::update_buffer_region || kind == action_kind::clear_rtv ||
        kind == action_kind::clear_dsv || kind == action_kind::clear_uav_uint ||
        kind == action_kind::clear_uav_float || kind == action_kind::generate_mips ||
        kind == action_kind::resolve_subresource;
    if (content_operation)
    {
        ID3D11Predicate *predicate = nullptr;
        BOOL predicate_value = FALSE;
        context_->GetPredication(&predicate, &predicate_value);
        if (predicate != nullptr)
        {
            coverage_incomplete_ = true;
            predicate->Release();
        }
    }
    if (actions_.size() >= maximum_actions || value_count > action{}.values.size())
    {
        overflowed_ = true;
        return;
    }
    action item;
    item.kind = kind;
    item.value_count = static_cast<std::uint8_t>(value_count);
    if (values != nullptr && value_count != 0)
        std::copy_n(values, value_count, item.values.begin());
    actions_.push_back(item);
}

void d3d11_action_probe::snapshot_initial_bindings_locked() noexcept
{
    // Present does not reset D3D11 context state. A trace that begins there
    // must include inherited bindings before its first draw or dispatch.
    append_locked(action_kind::initial_binding_snapshot, nullptr, 0);
    constexpr UINT srv_slots = D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;
    std::array<ID3D11ShaderResourceView *, srv_slots> srvs = {};
    const auto append_srvs = [&](action_kind kind, std::uint32_t stage = 0) {
        for (UINT offset = 0; offset < srv_slots;)
        {
            while (offset < srv_slots && srvs[offset] == nullptr)
                ++offset;
            if (offset == srv_slots)
                break;
            UINT chunk = 0;
            while (offset + chunk < srv_slots && chunk < 14 &&
                srvs[offset + chunk] != nullptr)
                ++chunk;
            const std::size_t header = stage == 0 ? 3 : 4;
            std::array<std::uint64_t, 32> values = {};
            if (stage != 0) values[0] = stage;
            values[header - 3] = offset;
            values[header - 2] = chunk;
            values[header - 1] = chunk;
            for (UINT index = 0; index < chunk; ++index)
            {
                std::uint64_t hash = 0;
                values[header + index * 2] = srv_resource_id_locked(srvs[offset + index], hash);
                values[header + index * 2 + 1] = hash;
            }
            append_locked(kind, values.data(), header + chunk * 2);
            offset += chunk;
        }
        for (auto *view : srvs)
            if (view != nullptr) view->Release();
        srvs.fill(nullptr);
    };
    context_->CSGetShaderResources(0, srv_slots, srvs.data());
    append_srvs(action_kind::cs_set_shader_resources);
    context_->PSGetShaderResources(0, srv_slots, srvs.data());
    append_srvs(action_kind::ps_set_shader_resources);
    context_->VSGetShaderResources(0, srv_slots, srvs.data());
    append_srvs(action_kind::graphics_shader_stage_resources, 1);
    context_->HSGetShaderResources(0, srv_slots, srvs.data());
    append_srvs(action_kind::graphics_shader_stage_resources, 2);
    context_->DSGetShaderResources(0, srv_slots, srvs.data());
    append_srvs(action_kind::graphics_shader_stage_resources, 4);
    context_->GSGetShaderResources(0, srv_slots, srvs.data());
    append_srvs(action_kind::graphics_shader_stage_resources, 8);

    constexpr UINT cb_slots = D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT;
    std::array<ID3D11Buffer *, cb_slots> buffers = {};
    const auto append_cbs = [&](std::uint32_t stage) {
        std::array<std::uint64_t, 32> values = {stage, 0, cb_slots, cb_slots};
        for (UINT index = 0; index < cb_slots; ++index)
        {
            values[4 + index] = resource_id_locked(buffers[index]);
            if (buffers[index] != nullptr) buffers[index]->Release();
        }
        append_locked(action_kind::shader_stage_constant_buffers,
            values.data(), 4 + cb_slots);
        buffers.fill(nullptr);
    };
    context_->CSGetConstantBuffers(0, cb_slots, buffers.data());
    append_cbs(32);
    context_->VSGetConstantBuffers(0, cb_slots, buffers.data());
    append_cbs(1);
    context_->HSGetConstantBuffers(0, cb_slots, buffers.data());
    append_cbs(2);
    context_->DSGetConstantBuffers(0, cb_slots, buffers.data());
    append_cbs(4);
    context_->GSGetConstantBuffers(0, cb_slots, buffers.data());
    append_cbs(8);
    context_->PSGetConstantBuffers(0, cb_slots, buffers.data());
    append_cbs(16);

    constexpr UINT sampler_slots = D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT;
    std::array<ID3D11SamplerState *, sampler_slots> samplers = {};
    const auto append_samplers = [&](std::uint32_t stage) {
        std::array<std::uint64_t, 32> values = {stage, sampler_slots};
        for (UINT index = 0; index < sampler_slots; ++index)
        {
            if (samplers[index] == nullptr)
                continue;
            D3D11_SAMPLER_DESC desc = {};
            samplers[index]->GetDesc(&desc);
            values[2 + index] = fnv1a(&desc, sizeof(desc));
            samplers[index]->Release();
        }
        append_locked(action_kind::sampler_bindings,
            values.data(), 2 + sampler_slots);
        samplers.fill(nullptr);
    };
    context_->CSGetSamplers(0, sampler_slots, samplers.data());
    append_samplers(32);
    context_->VSGetSamplers(0, sampler_slots, samplers.data());
    append_samplers(1);
    context_->HSGetSamplers(0, sampler_slots, samplers.data());
    append_samplers(2);
    context_->DSGetSamplers(0, sampler_slots, samplers.data());
    append_samplers(4);
    context_->GSGetSamplers(0, sampler_slots, samplers.data());
    append_samplers(8);
    context_->PSGetSamplers(0, sampler_slots, samplers.data());
    append_samplers(16);

    std::array<ID3D11UnorderedAccessView *, D3D11_PS_CS_UAV_REGISTER_COUNT> cs_uavs = {};
    context_->CSGetUnorderedAccessViews(0, static_cast<UINT>(cs_uavs.size()), cs_uavs.data());
    std::array<std::uint64_t, 32> uav_values = {0, cs_uavs.size(), cs_uavs.size()};
    for (UINT index = 0; index < cs_uavs.size(); ++index)
    {
        std::uint64_t hash = 0;
        uav_values[3 + index * 3] = uav_resource_id_locked(cs_uavs[index], hash);
        uav_values[4 + index * 3] = hash;
        uav_values[5 + index * 3] = UINT_MAX;
        if (cs_uavs[index] != nullptr) cs_uavs[index]->Release();
    }
    append_locked(action_kind::cs_set_unordered_access_views,
        uav_values.data(), 3 + cs_uavs.size() * 3);

    std::array<ID3D11RenderTargetView *, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> rtvs = {};
    std::array<ID3D11UnorderedAccessView *, D3D11_PS_CS_UAV_REGISTER_COUNT> om_uavs = {};
    ID3D11DepthStencilView *dsv = nullptr;
    context_->OMGetRenderTargetsAndUnorderedAccessViews(
        static_cast<UINT>(rtvs.size()), rtvs.data(), &dsv,
        0, static_cast<UINT>(om_uavs.size()), om_uavs.data());
    std::array<std::uint64_t, 32> rtv_values = {rtvs.size(), rtvs.size()};
    for (UINT index = 0; index < rtvs.size(); ++index)
    {
        std::uint64_t hash = 0;
        rtv_values[2 + index * 2] = rtv_resource_id_locked(rtvs[index], hash);
        rtv_values[3 + index * 2] = hash;
        if (rtvs[index] != nullptr) rtvs[index]->Release();
    }
    std::uint64_t depth_hash = 0;
    rtv_values[2 + rtvs.size() * 2] = dsv_resource_id_locked(dsv, depth_hash);
    rtv_values[3 + rtvs.size() * 2] = depth_hash;
    if (dsv != nullptr)
    {
        D3D11_DEPTH_STENCIL_VIEW_DESC desc = {};
        dsv->GetDesc(&desc);
        rtv_values[4 + rtvs.size() * 2] = desc.Flags;
    }
    if (dsv != nullptr) dsv->Release();
    append_locked(action_kind::om_set_render_targets,
        rtv_values.data(), 5 + rtvs.size() * 2);

    uav_values = {0, om_uavs.size(), om_uavs.size()};
    for (UINT index = 0; index < om_uavs.size(); ++index)
    {
        std::uint64_t hash = 0;
        uav_values[3 + index * 3] = uav_resource_id_locked(om_uavs[index], hash);
        uav_values[4 + index * 3] = hash;
        uav_values[5 + index * 3] = UINT_MAX;
        if (om_uavs[index] != nullptr) om_uavs[index]->Release();
    }
    append_locked(action_kind::om_set_unordered_access_views,
        uav_values.data(), 3 + om_uavs.size() * 3);

    std::array<ID3D11Buffer *, D3D11_SO_BUFFER_SLOT_COUNT> stream_outputs = {};
    context_->SOGetTargets(static_cast<UINT>(stream_outputs.size()), stream_outputs.data());
    std::array<std::uint64_t, 32> so_values = {stream_outputs.size()};
    for (UINT index = 0; index < stream_outputs.size(); ++index)
    {
        so_values[1 + index] = resource_id_locked(stream_outputs[index]);
        if (stream_outputs[index] != nullptr) stream_outputs[index]->Release();
    }
    append_locked(action_kind::stream_output_buffers,
        so_values.data(), 1 + stream_outputs.size());

    constexpr UINT vertex_slots = D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;
    std::array<ID3D11Buffer *, vertex_slots> vertex_buffers = {};
    std::array<UINT, vertex_slots> vertex_strides = {};
    std::array<UINT, vertex_slots> vertex_offsets = {};
    context_->IAGetVertexBuffers(0, vertex_slots, vertex_buffers.data(),
        vertex_strides.data(), vertex_offsets.data());
    for (UINT start = 0; start < vertex_slots; start += 9)
    {
        const UINT count = std::min<UINT>(9, vertex_slots - start);
        std::array<std::uint64_t, 32> values = {start, count};
        for (UINT index = 0; index < count; ++index)
        {
            const UINT slot = start + index;
            values[2 + index * 3] = resource_id_locked(vertex_buffers[slot]);
            values[3 + index * 3] = vertex_strides[slot];
            values[4 + index * 3] = vertex_offsets[slot];
            if (vertex_buffers[slot] != nullptr) vertex_buffers[slot]->Release();
        }
        append_locked(action_kind::ia_vertex_buffers, values.data(), 2 + count * 3);
    }
    ID3D11Buffer *index_buffer = nullptr;
    DXGI_FORMAT index_format = DXGI_FORMAT_UNKNOWN;
    UINT index_offset = 0;
    context_->IAGetIndexBuffer(&index_buffer, &index_format, &index_offset);
    const std::uint64_t index_values[] = {
        resource_id_locked(index_buffer), static_cast<std::uint64_t>(index_format), index_offset,
    };
    append_locked(action_kind::ia_index_buffer, index_values, std::size(index_values));
    if (index_buffer != nullptr) index_buffer->Release();

    std::array<ID3D11ClassInstance *, 256> class_instances = {};
    UINT class_count = static_cast<UINT>(class_instances.size());
    const auto release_classes = [&] {
        if (class_count != 0)
            coverage_incomplete_ = true; // Dynamic shader linkage is not yet identified.
        for (UINT index = 0; index < std::min<UINT>(class_count, 256); ++index)
            if (class_instances[index] != nullptr) class_instances[index]->Release();
        class_instances.fill(nullptr);
        class_count = static_cast<UINT>(class_instances.size());
    };
    ID3D11ComputeShader *cs = nullptr;
    context_->CSGetShader(&cs, class_instances.data(), &class_count);
    release_classes();
    const std::uint64_t cs_values[] = {object_id_locked(cs), 0, shader_fingerprint(cs)};
    append_locked(action_kind::cs_set_shader, cs_values, std::size(cs_values));
    if (cs != nullptr) cs->Release();
    ID3D11PixelShader *ps = nullptr;
    context_->PSGetShader(&ps, class_instances.data(), &class_count);
    release_classes();
    const std::uint64_t ps_values[] = {object_id_locked(ps), shader_fingerprint(ps)};
    append_locked(action_kind::ps_set_shader, ps_values, std::size(ps_values));
    if (ps != nullptr) ps->Release();
    const auto append_shader = [&](std::uint32_t stage, ID3D11DeviceChild *shader) {
        const std::uint64_t values[] = {
            stage, object_id_locked(shader), shader_fingerprint(shader),
        };
        append_locked(action_kind::graphics_shader_stage, values, std::size(values));
        if (shader != nullptr) shader->Release();
    };
    ID3D11VertexShader *vs = nullptr;
    context_->VSGetShader(&vs, class_instances.data(), &class_count);
    release_classes();
    append_shader(1, vs);
    ID3D11HullShader *hs = nullptr;
    context_->HSGetShader(&hs, class_instances.data(), &class_count);
    release_classes();
    append_shader(2, hs);
    ID3D11DomainShader *ds = nullptr;
    context_->DSGetShader(&ds, class_instances.data(), &class_count);
    release_classes();
    append_shader(4, ds);
    ID3D11GeometryShader *gs = nullptr;
    context_->GSGetShader(&gs, class_instances.data(), &class_count);
    release_classes();
    append_shader(8, gs);

    ID3D11BlendState *blend = nullptr;
    FLOAT blend_factor[4] = {};
    UINT sample_mask = 0;
    context_->OMGetBlendState(&blend, blend_factor, &sample_mask);
    D3D11_BLEND_DESC blend_desc = {};
    if (blend != nullptr) blend->GetDesc(&blend_desc);
    ID3D11RasterizerState *rasterizer = nullptr;
    context_->RSGetState(&rasterizer);
    D3D11_RASTERIZER_DESC raster_desc = {};
    if (rasterizer != nullptr) rasterizer->GetDesc(&raster_desc);
    ID3D11DepthStencilState *depth_state = nullptr;
    UINT stencil_ref = 0;
    context_->OMGetDepthStencilState(&depth_state, &stencil_ref);
    D3D11_DEPTH_STENCIL_DESC depth_desc = {};
    if (depth_state != nullptr) depth_state->GetDesc(&depth_desc);
    ID3D11InputLayout *input_layout = nullptr;
    context_->IAGetInputLayout(&input_layout);
    D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    context_->IAGetPrimitiveTopology(&topology);
    std::array<D3D11_VIEWPORT, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE> viewports = {};
    UINT viewport_count = static_cast<UINT>(viewports.size());
    context_->RSGetViewports(&viewport_count, viewports.data());
    std::array<D3D11_RECT, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE> scissors = {};
    UINT scissor_count = static_cast<UINT>(scissors.size());
    context_->RSGetScissorRects(&scissor_count, scissors.data());
    const std::uint64_t fixed[] = {
        blend != nullptr ? fnv1a(&blend_desc, sizeof(blend_desc)) : 0,
        rasterizer != nullptr ? fnv1a(&raster_desc, sizeof(raster_desc)) : 0,
        depth_state != nullptr ? fnv1a(&depth_desc, sizeof(depth_desc)) : 0,
        input_layout != nullptr ? shader_fingerprint(input_layout) : 0,
        fnv1a(blend_factor, sizeof(blend_factor)), sample_mask, stencil_ref,
        static_cast<std::uint64_t>(topology),
        viewport_count, fnv1a(viewports.data(), viewport_count * sizeof(D3D11_VIEWPORT)),
        scissor_count, fnv1a(scissors.data(), scissor_count * sizeof(D3D11_RECT)),
    };
    append_locked(action_kind::graphics_fixed_state, fixed, std::size(fixed));
    if (blend != nullptr) blend->Release();
    if (rasterizer != nullptr) rasterizer->Release();
    if (depth_state != nullptr) depth_state->Release();
    if (input_layout != nullptr) input_layout->Release();
}

std::uint32_t d3d11_action_probe::resource_id_locked(ID3D11Resource *resource) noexcept
{
    if (resource == nullptr)
        return 0;
    for (const resource_entry &entry : resources_)
    {
        if (entry.resource == resource)
            return entry.id;
    }
    if (resources_.size() >= maximum_resources)
    {
        overflowed_ = true;
        return 0;
    }

    const std::uint32_t id = static_cast<std::uint32_t>(resources_.size() + 1);
    resources_.push_back({ resource, id });
    std::array<std::uint64_t, 16> values = {};
    values[0] = id;
    D3D11_RESOURCE_DIMENSION dimension = D3D11_RESOURCE_DIMENSION_UNKNOWN;
    resource->GetType(&dimension);
    values[1] = static_cast<std::uint64_t>(dimension);
    std::size_t count = 2;
    if (dimension == D3D11_RESOURCE_DIMENSION_BUFFER)
    {
        ComPtr<ID3D11Buffer> buffer;
        if (SUCCEEDED(resource->QueryInterface(IID_PPV_ARGS(buffer.GetAddressOf()))))
        {
            D3D11_BUFFER_DESC desc = {};
            buffer->GetDesc(&desc);
            values[2] = desc.ByteWidth;
            values[3] = desc.Usage;
            values[4] = desc.BindFlags;
            values[5] = desc.CPUAccessFlags;
            values[6] = desc.MiscFlags;
            values[7] = desc.StructureByteStride;
            count = 8;
        }
    }
    else if (dimension == D3D11_RESOURCE_DIMENSION_TEXTURE1D)
    {
        ComPtr<ID3D11Texture1D> texture;
        if (SUCCEEDED(resource->QueryInterface(IID_PPV_ARGS(texture.GetAddressOf()))))
        {
            D3D11_TEXTURE1D_DESC desc = {};
            texture->GetDesc(&desc);
            values[2] = desc.Width;
            values[3] = 1;
            values[4] = desc.MipLevels;
            values[5] = desc.ArraySize;
            values[6] = desc.Format;
            values[7] = desc.Usage;
            values[8] = desc.BindFlags;
            values[9] = desc.CPUAccessFlags;
            values[10] = desc.MiscFlags;
            count = 11;
        }
    }
    else if (dimension == D3D11_RESOURCE_DIMENSION_TEXTURE2D)
    {
        ComPtr<ID3D11Texture2D> texture;
        if (SUCCEEDED(resource->QueryInterface(IID_PPV_ARGS(texture.GetAddressOf()))))
        {
            D3D11_TEXTURE2D_DESC desc = {};
            texture->GetDesc(&desc);
            values[2] = desc.Width;
            values[3] = desc.Height;
            values[4] = desc.MipLevels;
            values[5] = desc.ArraySize;
            values[6] = desc.Format;
            values[7] = desc.SampleDesc.Count;
            values[8] = desc.SampleDesc.Quality;
            values[9] = desc.Usage;
            values[10] = desc.BindFlags;
            values[11] = desc.CPUAccessFlags;
            values[12] = desc.MiscFlags;
            count = 13;
        }
    }
    else if (dimension == D3D11_RESOURCE_DIMENSION_TEXTURE3D)
    {
        ComPtr<ID3D11Texture3D> texture;
        if (SUCCEEDED(resource->QueryInterface(IID_PPV_ARGS(texture.GetAddressOf()))))
        {
            D3D11_TEXTURE3D_DESC desc = {};
            texture->GetDesc(&desc);
            values[2] = desc.Width;
            values[3] = desc.Height;
            values[4] = desc.MipLevels;
            values[5] = desc.Depth;
            values[6] = desc.Format;
            values[7] = desc.Usage;
            values[8] = desc.BindFlags;
            values[9] = desc.CPUAccessFlags;
            values[10] = desc.MiscFlags;
            count = 11;
        }
    }
    append_locked(action_kind::resource_definition, values.data(), count);
    return id;
}

std::uint32_t d3d11_action_probe::object_id_locked(const void *object) noexcept
{
    if (object == nullptr)
        return 0;
    for (const object_entry &entry : objects_)
    {
        if (entry.object == object)
            return entry.id;
    }
    if (objects_.size() >= maximum_objects)
    {
        overflowed_ = true;
        return 0;
    }
    const std::uint32_t id = static_cast<std::uint32_t>(objects_.size() + 1);
    objects_.push_back({ object, id });
    return id;
}

std::uint32_t d3d11_action_probe::srv_resource_id_locked(
    ID3D11ShaderResourceView *view, std::uint64_t &view_hash) noexcept
{
    view_hash = 0;
    if (view == nullptr)
        return 0;
    D3D11_SHADER_RESOURCE_VIEW_DESC desc = {};
    view->GetDesc(&desc);
    view_hash = fnv1a(&desc, sizeof(desc));
    ComPtr<ID3D11Resource> resource;
    view->GetResource(resource.GetAddressOf());
    return resource_id_locked(resource.Get());
}

std::uint32_t d3d11_action_probe::uav_resource_id_locked(
    ID3D11UnorderedAccessView *view, std::uint64_t &view_hash) noexcept
{
    view_hash = 0;
    if (view == nullptr)
        return 0;
    D3D11_UNORDERED_ACCESS_VIEW_DESC desc = {};
    view->GetDesc(&desc);
    view_hash = fnv1a(&desc, sizeof(desc));
    ComPtr<ID3D11Resource> resource;
    view->GetResource(resource.GetAddressOf());
    return resource_id_locked(resource.Get());
}

std::uint32_t d3d11_action_probe::rtv_resource_id_locked(
    ID3D11RenderTargetView *view, std::uint64_t &view_hash) noexcept
{
    view_hash = 0;
    if (view == nullptr)
        return 0;
    D3D11_RENDER_TARGET_VIEW_DESC desc = {};
    view->GetDesc(&desc);
    view_hash = fnv1a(&desc, sizeof(desc));
    ComPtr<ID3D11Resource> resource;
    view->GetResource(resource.GetAddressOf());
    return resource_id_locked(resource.Get());
}

std::uint32_t d3d11_action_probe::dsv_resource_id_locked(
    ID3D11DepthStencilView *view, std::uint64_t &view_hash) noexcept
{
    view_hash = 0;
    if (view == nullptr)
        return 0;
    D3D11_DEPTH_STENCIL_VIEW_DESC desc = {};
    view->GetDesc(&desc);
    view_hash = fnv1a(&desc, sizeof(desc));
    ComPtr<ID3D11Resource> resource;
    view->GetResource(resource.GetAddressOf());
    return resource_id_locked(resource.Get());
}

void d3d11_action_probe::record_draw_indexed(
    UINT index_count, UINT start_index, INT base_vertex) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ == d3d11_probe_state::recording)
        snapshot_initial_bindings_locked();
    const std::uint64_t values[] = {
        index_count, start_index, static_cast<std::uint64_t>(static_cast<std::int64_t>(base_vertex)),
    };
    append_locked(action_kind::draw_indexed, values, std::size(values));
}

void d3d11_action_probe::record_draw(UINT vertex_count, UINT start_vertex) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ == d3d11_probe_state::recording)
        snapshot_initial_bindings_locked();
    const std::uint64_t values[] = { vertex_count, start_vertex };
    append_locked(action_kind::draw, values, std::size(values));
}

void d3d11_action_probe::record_draw_indexed_instanced(
    UINT index_count_per_instance, UINT instance_count, UINT start_index,
    INT base_vertex, UINT start_instance) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ == d3d11_probe_state::recording)
        snapshot_initial_bindings_locked();
    const std::uint64_t values[] = {
        index_count_per_instance, instance_count, start_index,
        static_cast<std::uint64_t>(static_cast<std::int64_t>(base_vertex)), start_instance,
    };
    append_locked(action_kind::draw_indexed_instanced, values, std::size(values));
}

void d3d11_action_probe::record_draw_instanced(
    UINT vertex_count_per_instance, UINT instance_count, UINT start_vertex,
    UINT start_instance) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ == d3d11_probe_state::recording)
        snapshot_initial_bindings_locked();
    const std::uint64_t values[] = {
        vertex_count_per_instance, instance_count, start_vertex, start_instance,
    };
    append_locked(action_kind::draw_instanced, values, std::size(values));
}

void d3d11_action_probe::record_draw_auto_or_zero() noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ != d3d11_probe_state::recording)
        return;
    snapshot_initial_bindings_locked();
    append_locked(action_kind::draw_auto_or_zero, nullptr, 0);
    // ReShade maps DrawAuto to draw(0,0,0,0), indistinguishable from a zero
    // instance draw. Keep the action but do not certify its producer role.
    coverage_incomplete_ = true;
}

void d3d11_action_probe::record_draw_indexed_instanced_indirect(
    ID3D11Buffer *arguments, UINT offset) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ == d3d11_probe_state::recording)
        snapshot_initial_bindings_locked();
    const std::uint64_t values[] = { resource_id_locked(arguments), offset };
    append_locked(action_kind::draw_indexed_instanced_indirect, values, std::size(values));
}

void d3d11_action_probe::record_draw_instanced_indirect(
    ID3D11Buffer *arguments, UINT offset) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ == d3d11_probe_state::recording)
        snapshot_initial_bindings_locked();
    const std::uint64_t values[] = { resource_id_locked(arguments), offset };
    append_locked(action_kind::draw_instanced_indirect, values, std::size(values));
}

void d3d11_action_probe::record_dispatch(UINT x, UINT y, UINT z) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ == d3d11_probe_state::recording)
        snapshot_initial_bindings_locked();
    const std::uint64_t values[] = { x, y, z };
    append_locked(action_kind::dispatch, values, std::size(values));
}

void d3d11_action_probe::record_dispatch_indirect(ID3D11Buffer *arguments, UINT offset) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ == d3d11_probe_state::recording)
        snapshot_initial_bindings_locked();
    const std::uint64_t values[] = { resource_id_locked(arguments), offset };
    append_locked(action_kind::dispatch_indirect, values, std::size(values));
}

void d3d11_action_probe::record_copy_subresource_region(
    ID3D11Resource *destination, UINT destination_subresource, UINT destination_x,
    UINT destination_y, UINT destination_z, ID3D11Resource *source, UINT source_subresource,
    const D3D11_BOX *source_box) noexcept
{
    std::scoped_lock lock(mutex_);
    const std::uint64_t box_hash = source_box != nullptr ? fnv1a(source_box, sizeof(*source_box)) : 0;
    const std::uint64_t values[] = {
        resource_id_locked(destination), destination_subresource,
        destination_x, destination_y, destination_z,
        resource_id_locked(source), source_subresource, box_hash,
    };
    append_locked(action_kind::copy_subresource_region, values, std::size(values));
}

void d3d11_action_probe::record_copy_resource(
    ID3D11Resource *destination, ID3D11Resource *source) noexcept
{
    std::scoped_lock lock(mutex_);
    const std::uint64_t values[] = {
        resource_id_locked(destination), resource_id_locked(source),
    };
    append_locked(action_kind::copy_resource, values, std::size(values));
}

void d3d11_action_probe::record_copy_buffer_region(
    ID3D11Resource *destination, std::uint64_t destination_offset,
    ID3D11Resource *source, std::uint64_t source_offset,
    std::uint64_t size) noexcept
{
    std::scoped_lock lock(mutex_);
    const std::uint64_t values[] = {
        resource_id_locked(destination), destination_offset,
        resource_id_locked(source), source_offset, size,
    };
    append_locked(action_kind::copy_buffer_region, values, std::size(values));
}

void d3d11_action_probe::record_update_subresource(
    ID3D11Resource *destination, UINT destination_subresource,
    const D3D11_BOX *destination_box, UINT source_row_pitch, UINT source_depth_pitch) noexcept
{
    std::scoped_lock lock(mutex_);
    const std::uint64_t box_hash = destination_box != nullptr
        ? fnv1a(destination_box, sizeof(*destination_box))
        : 0;
    const std::uint64_t values[] = {
        resource_id_locked(destination), destination_subresource, box_hash,
        source_row_pitch, source_depth_pitch,
    };
    append_locked(action_kind::update_subresource, values, std::size(values));
}

void d3d11_action_probe::record_update_buffer_region(
    ID3D11Resource *destination, std::uint64_t offset,
    std::uint64_t size) noexcept
{
    std::scoped_lock lock(mutex_);
    const std::uint64_t values[] = {resource_id_locked(destination), offset, size};
    append_locked(action_kind::update_buffer_region, values, std::size(values));
}

void d3d11_action_probe::record_copy_structure_count(
    ID3D11Buffer *destination, UINT destination_offset, ID3D11UnorderedAccessView *source) noexcept
{
    std::scoped_lock lock(mutex_);
    std::uint64_t view_hash = 0;
    const std::uint64_t values[] = {
        resource_id_locked(destination), destination_offset,
        uav_resource_id_locked(source, view_hash), view_hash,
    };
    append_locked(action_kind::copy_structure_count, values, std::size(values));
}

void d3d11_action_probe::record_clear_uav_uint(
    ID3D11UnorderedAccessView *view, const UINT values_in[4]) noexcept
{
    std::scoped_lock lock(mutex_);
    std::uint64_t view_hash = 0;
    std::array<std::uint64_t, 6> values = {
        uav_resource_id_locked(view, view_hash), view_hash, 0, 0, 0, 0,
    };
    if (values_in != nullptr)
        std::copy_n(values_in, 4, values.begin() + 2);
    append_locked(action_kind::clear_uav_uint, values.data(), values.size());
}

void d3d11_action_probe::record_clear_uav_float(
    ID3D11UnorderedAccessView *view, const FLOAT values_in[4]) noexcept
{
    std::scoped_lock lock(mutex_);
    std::uint64_t view_hash = 0;
    std::array<std::uint64_t, 6> values = {
        uav_resource_id_locked(view, view_hash), view_hash, 0, 0, 0, 0,
    };
    if (values_in != nullptr)
    {
        for (std::size_t index = 0; index < 4; ++index)
            values[index + 2] = std::bit_cast<std::uint32_t>(values_in[index]);
    }
    append_locked(action_kind::clear_uav_float, values.data(), values.size());
}

void d3d11_action_probe::record_clear_rtv(
    ID3D11RenderTargetView *view, const FLOAT values[4]) noexcept
{
    std::scoped_lock lock(mutex_);
    std::uint64_t view_hash = 0;
    const std::uint64_t data[] = {
        rtv_resource_id_locked(view, view_hash), view_hash,
        values != nullptr ? fnv1a(values, sizeof(FLOAT) * 4) : 0,
    };
    append_locked(action_kind::clear_rtv, data, std::size(data));
}

void d3d11_action_probe::record_clear_dsv(
    ID3D11DepthStencilView *view, const FLOAT *depth, const UINT8 *stencil) noexcept
{
    std::scoped_lock lock(mutex_);
    std::uint64_t view_hash = 0;
    const std::uint64_t data[] = {
        dsv_resource_id_locked(view, view_hash), view_hash,
        depth != nullptr ? fnv1a(depth, sizeof(*depth)) : 0,
        stencil != nullptr ? static_cast<std::uint64_t>(*stencil) : 0ULL,
        depth != nullptr ? 1ULL : 0ULL,
        stencil != nullptr ? 1ULL : 0ULL,
    };
    append_locked(action_kind::clear_dsv, data, std::size(data));
}

void d3d11_action_probe::record_generate_mips(ID3D11ShaderResourceView *view) noexcept
{
    std::scoped_lock lock(mutex_);
    std::uint64_t view_hash = 0;
    const std::uint64_t data[] = {srv_resource_id_locked(view, view_hash), view_hash};
    append_locked(action_kind::generate_mips, data, std::size(data));
}

void d3d11_action_probe::record_resource_destroyed(ID3D11Resource *resource) noexcept
{
    if (resource == nullptr)
        return;
    std::scoped_lock lock(mutex_);
    for (auto &entry : resources_)
    {
        if (entry.resource != resource)
            continue;
        const std::uint64_t values[] = {entry.id};
        append_locked(action_kind::resource_destroy, values, std::size(values));
        entry.resource = nullptr; // Prevent address reuse from aliasing this capture ID.
        break;
    }
    std::erase_if(mapped_, [resource](const mapped_entry &entry) {
        return entry.resource == resource;
    });
}

void d3d11_action_probe::record_resource_mapped(
    ID3D11Resource *resource, UINT subresource, bool writable) noexcept
{
    if (resource == nullptr)
        return;
    std::scoped_lock lock(mutex_);
    for (auto &entry : mapped_)
        if (entry.resource == resource && entry.subresource == subresource)
        {
            entry.writable = writable;
            return;
        }
    if (mapped_.size() >= maximum_resources)
    {
        coverage_incomplete_ = true;
        return;
    }
    mapped_.push_back({resource, subresource, writable});
}

void d3d11_action_probe::record_resource_unmapped(
    ID3D11Resource *resource, UINT subresource) noexcept
{
    if (resource == nullptr)
        return;
    std::scoped_lock lock(mutex_);
    for (auto entry = mapped_.begin(); entry != mapped_.end(); ++entry)
    {
        if (entry->resource != resource || entry->subresource != subresource)
            continue;
        if (entry->writable)
        {
            const std::uint64_t values[] = {resource_id_locked(resource), subresource};
            append_locked(action_kind::mapped_write, values, std::size(values));
        }
        mapped_.erase(entry);
        return;
    }
    if (state_ == d3d11_probe_state::recording)
        coverage_incomplete_ = true;
}

void d3d11_action_probe::record_resolve_subresource(
    ID3D11Resource *destination, UINT destination_subresource, ID3D11Resource *source,
    UINT source_subresource, std::uint64_t format) noexcept
{
    std::scoped_lock lock(mutex_);
    const std::uint64_t values[] = {
        resource_id_locked(destination), destination_subresource,
        resource_id_locked(source), source_subresource, format,
    };
    append_locked(action_kind::resolve_subresource, values, std::size(values));
}

void d3d11_action_probe::record_execute_command_list(
    ID3D11CommandList *command_list, BOOL restore_state) noexcept
{
    std::scoped_lock lock(mutex_);
    const std::uint64_t values[] = {
        object_id_locked(command_list), restore_state != FALSE ? 1ULL : 0ULL,
    };
    append_locked(action_kind::execute_command_list, values, std::size(values));
}

d3d11_action_probe::runtime_callback_dispatch d3d11_action_probe::record_cs_set_shader_resources(
    UINT start_slot, UINT count, ID3D11ShaderResourceView *const *views) noexcept
{
    runtime_callback_dispatch dispatch;
    {
        std::scoped_lock lock(mutex_);
        if (state_ == d3d11_probe_state::recording)
        {
            constexpr UINT chunk_size = 14;
            for (UINT offset = 0; offset < count; offset += chunk_size)
            {
                const UINT chunk = std::min<UINT>(count - offset, chunk_size);
                std::array<std::uint64_t, 32> values = {start_slot + offset, chunk, chunk};
                for (UINT index = 0; index < chunk; ++index)
                {
                    std::uint64_t view_hash = 0;
                    values[3 + index * 2] = srv_resource_id_locked(
                        views != nullptr ? views[offset + index] : nullptr, view_hash);
                    values[4 + index * 2] = view_hash;
                }
                append_locked(action_kind::cs_set_shader_resources, values.data(), 3 + chunk * 2);
            }
        }
        ID3D11ShaderResourceView *view = count != 0 && views != nullptr ? views[0] : nullptr;
        ComPtr<ID3D11Texture2D> texture;
        D3D11_TEXTURE2D_DESC desc = {};
        const bool described = describe_srv_texture(view, texture, desc);
        const std::uint64_t values[] = {
            start_slot,
            count,
            view != nullptr ? 1ULL : 0ULL,
            described ? desc.Width : 0ULL,
            described ? desc.Height : 0ULL,
            described ? static_cast<std::uint64_t>(desc.Format) : 0ULL,
            described ? desc.BindFlags : 0ULL,
        };
        dispatch = observe_runtime_action_locked(
            d3d11_runtime_action_kind::cs_shader_resource,
            values,
            std::size(values),
            view,
            texture.Get(),
            described ? &desc : nullptr);
    }
    return dispatch;
}

d3d11_action_probe::runtime_callback_dispatch d3d11_action_probe::record_cs_set_unordered_access_views(
    UINT start_slot, UINT count, ID3D11UnorderedAccessView *const *views,
    const UINT *initial_counts) noexcept
{
    runtime_callback_dispatch dispatch;
    {
        std::scoped_lock lock(mutex_);
        if (state_ == d3d11_probe_state::recording)
        {
            constexpr UINT chunk_size = 8;
            for (UINT offset = 0; offset < count; offset += chunk_size)
            {
                const UINT chunk = std::min<UINT>(count - offset, chunk_size);
                std::array<std::uint64_t, 32> values = {start_slot + offset, chunk, chunk};
                for (UINT index = 0; index < chunk; ++index)
                {
                    std::uint64_t view_hash = 0;
                    values[3 + index * 3] = uav_resource_id_locked(
                        views != nullptr ? views[offset + index] : nullptr, view_hash);
                    values[4 + index * 3] = view_hash;
                    values[5 + index * 3] = initial_counts != nullptr
                        ? initial_counts[offset + index] : UINT_MAX;
                }
                append_locked(action_kind::cs_set_unordered_access_views,
                    values.data(), 3 + chunk * 3);
            }
        }
        ID3D11UnorderedAccessView *view = count != 0 && views != nullptr ? views[0] : nullptr;
        ComPtr<ID3D11Texture2D> texture;
        D3D11_TEXTURE2D_DESC desc = {};
        const bool described = describe_uav_texture(view, texture, desc);
        const std::uint64_t values[] = {
            start_slot,
            count,
            view != nullptr ? 1ULL : 0ULL,
            described ? desc.Width : 0ULL,
            described ? desc.Height : 0ULL,
            described ? static_cast<std::uint64_t>(desc.Format) : 0ULL,
            described ? desc.BindFlags : 0ULL,
        };
        dispatch = observe_runtime_action_locked(
            d3d11_runtime_action_kind::cs_unordered_access,
            values,
            std::size(values),
            nullptr,
            texture.Get(),
            described ? &desc : nullptr);
    }
    return dispatch;
}

d3d11_action_probe::runtime_callback_dispatch d3d11_action_probe::record_cs_set_shader(
    ID3D11ComputeShader *shader, UINT class_instance_count) noexcept
{
    runtime_callback_dispatch dispatch;
    {
        std::scoped_lock lock(mutex_);
        if (state_ == d3d11_probe_state::recording)
        {
            const std::uint64_t trace_values[] = {
                object_id_locked(shader), class_instance_count,
                shader_fingerprint(shader),
            };
            append_locked(action_kind::cs_set_shader, trace_values, std::size(trace_values));
        }
        const std::uint64_t values[] = {
            shader != nullptr ? 1ULL : 0ULL,
            class_instance_count,
            shader_fingerprint(shader),
        };
        dispatch = observe_runtime_action_locked(
            d3d11_runtime_action_kind::cs_shader,
            values,
            std::size(values),
            nullptr,
            nullptr,
            nullptr);
    }
    return dispatch;
}

d3d11_action_probe::runtime_callback_dispatch d3d11_action_probe::record_ps_set_shader(
    ID3D11PixelShader *shader) noexcept
{
    std::scoped_lock lock(mutex_);
    const std::uint64_t fingerprint = shader_fingerprint(shader);
    if (state_ == d3d11_probe_state::recording)
    {
        const std::uint64_t trace_values[] = {
            object_id_locked(shader), fingerprint,
        };
        append_locked(action_kind::ps_set_shader, trace_values, std::size(trace_values));
    }
    const std::uint64_t values[] = {
        shader != nullptr ? 1ULL : 0ULL, fingerprint,
    };
    return observe_runtime_action_locked(d3d11_runtime_action_kind::ps_shader,
        values, std::size(values), nullptr, nullptr, nullptr);
}

void d3d11_action_probe::record_graphics_shader_stage(
    std::uint32_t stage, ID3D11DeviceChild *shader) noexcept
{
    std::scoped_lock lock(mutex_);
    const std::uint64_t values[] = {
        stage, object_id_locked(shader), shader_fingerprint(shader),
    };
    append_locked(action_kind::graphics_shader_stage, values, std::size(values));
}

void d3d11_action_probe::record_graphics_stage_shader_resources(
    std::uint32_t stage, UINT start_slot, UINT count,
    ID3D11ShaderResourceView *const *views) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ != d3d11_probe_state::recording)
        return;
    for (UINT offset = 0; offset < count; offset += 14)
    {
        const UINT chunk = std::min<UINT>(count - offset, 14);
        std::array<std::uint64_t, 32> values = {stage, start_slot + offset, chunk, chunk};
        for (UINT index = 0; index < chunk; ++index)
        {
            std::uint64_t hash = 0;
            values[4 + index * 2] = srv_resource_id_locked(
                views != nullptr ? views[offset + index] : nullptr, hash);
            values[5 + index * 2] = hash;
        }
        append_locked(action_kind::graphics_shader_stage_resources,
            values.data(), 4 + chunk * 2);
    }
}

void d3d11_action_probe::record_shader_stage_constant_buffers(
    std::uint32_t stage, UINT start_slot, UINT count,
    ID3D11Buffer *const *buffers) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ != d3d11_probe_state::recording)
        return;
    for (UINT offset = 0; offset < count; offset += 28)
    {
        const UINT chunk = std::min<UINT>(count - offset, 28);
        std::array<std::uint64_t, 32> values = {stage, start_slot + offset, chunk, chunk};
        for (UINT index = 0; index < chunk; ++index)
            values[4 + index] = resource_id_locked(
                buffers != nullptr ? buffers[offset + index] : nullptr);
        append_locked(action_kind::shader_stage_constant_buffers,
            values.data(), 4 + chunk);
    }
}

void d3d11_action_probe::record_stream_output_buffers(
    UINT count, ID3D11Buffer *const *buffers) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ != d3d11_probe_state::recording)
        return;
    if (count > D3D11_SO_BUFFER_SLOT_COUNT)
    {
        coverage_incomplete_ = true;
        return;
    }
    std::array<std::uint64_t, 32> values = {count};
    for (UINT index = 0; index < count; ++index)
        values[1 + index] = resource_id_locked(buffers != nullptr ? buffers[index] : nullptr);
    append_locked(action_kind::stream_output_buffers, values.data(), 1 + count);
}

d3d11_action_probe::runtime_callback_dispatch d3d11_action_probe::record_cs_set_constant_buffers(
    UINT start_slot, UINT count, ID3D11Buffer *const *buffers) noexcept
{
    runtime_callback_dispatch dispatch;
    {
        std::scoped_lock lock(mutex_);
        if (state_ == d3d11_probe_state::recording)
        {
            constexpr UINT chunk_size = 29;
            for (UINT offset = 0; offset < count; offset += chunk_size)
            {
                const UINT chunk = std::min<UINT>(count - offset, chunk_size);
                std::array<std::uint64_t, 32> trace_values = {start_slot + offset, chunk, chunk};
                for (UINT index = 0; index < chunk; ++index)
                    trace_values[3 + index] = resource_id_locked(
                        buffers != nullptr ? buffers[offset + index] : nullptr);
                append_locked(action_kind::cs_set_constant_buffers,
                    trace_values.data(), 3 + chunk);
            }
        }
        const std::uint64_t values[] = {
            start_slot,
            count,
            count != 0 && buffers != nullptr && buffers[0] != nullptr ? 1ULL : 0ULL,
        };
        dispatch = observe_runtime_action_locked(
            d3d11_runtime_action_kind::cs_constant_buffer,
            values,
            std::size(values),
            nullptr,
            nullptr,
            nullptr);
    }
    return dispatch;
}

d3d11_action_probe::runtime_callback_dispatch d3d11_action_probe::record_ps_set_shader_resources(
    UINT start_slot, UINT count, ID3D11ShaderResourceView *const *views) noexcept
{
    runtime_callback_dispatch dispatch;
    {
        std::scoped_lock lock(mutex_);
        if (state_ == d3d11_probe_state::recording)
        {
            constexpr UINT chunk_size = 14;
            for (UINT offset = 0; offset < count; offset += chunk_size)
            {
                const UINT chunk = std::min<UINT>(count - offset, chunk_size);
                std::array<std::uint64_t, 32> values = {start_slot + offset, chunk, chunk};
                for (UINT index = 0; index < chunk; ++index)
                {
                    std::uint64_t view_hash = 0;
                    values[3 + index * 2] = srv_resource_id_locked(
                        views != nullptr ? views[offset + index] : nullptr, view_hash);
                    values[4 + index * 2] = view_hash;
                }
                append_locked(action_kind::ps_set_shader_resources, values.data(), 3 + chunk * 2);
            }
        }
        ID3D11ShaderResourceView *view = count != 0 && views != nullptr ? views[0] : nullptr;
        ComPtr<ID3D11Texture2D> texture;
        D3D11_TEXTURE2D_DESC desc = {};
        const bool described = describe_srv_texture(view, texture, desc);
        const std::uint64_t values[] = {
            start_slot,
            count,
            view != nullptr ? 1ULL : 0ULL,
            described ? desc.Width : 0ULL,
            described ? desc.Height : 0ULL,
            described ? static_cast<std::uint64_t>(desc.Format) : 0ULL,
            described ? desc.BindFlags : 0ULL,
        };
        dispatch = observe_runtime_action_locked(
            d3d11_runtime_action_kind::ps_shader_resource,
            values,
            std::size(values),
            view,
            texture.Get(),
            described ? &desc : nullptr);
    }
    return dispatch;
}

d3d11_action_probe::runtime_callback_dispatch d3d11_action_probe::record_om_set_render_targets(
    UINT render_target_count, ID3D11RenderTargetView *const *render_targets,
    ID3D11DepthStencilView *depth_stencil) noexcept
{
    runtime_callback_dispatch dispatch;
    {
        std::scoped_lock lock(mutex_);
        if (state_ == d3d11_probe_state::recording)
        {
            std::array<std::uint64_t, 32> trace_values = {};
            const UINT limited_render_targets = std::min<UINT>(render_target_count,
                D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT);
            if (limited_render_targets != render_target_count)
                overflowed_ = true;
            trace_values[0] = render_target_count;
            trace_values[1] = limited_render_targets;
            std::size_t cursor = 2;
            for (UINT index = 0; index < limited_render_targets; ++index)
            {
                std::uint64_t view_hash = 0;
                trace_values[cursor++] = rtv_resource_id_locked(
                    render_targets != nullptr ? render_targets[index] : nullptr, view_hash);
                trace_values[cursor++] = view_hash;
            }
            std::uint64_t depth_hash = 0;
            trace_values[cursor++] = dsv_resource_id_locked(depth_stencil, depth_hash);
            trace_values[cursor++] = depth_hash;
            D3D11_DEPTH_STENCIL_VIEW_DESC depth_desc = {};
            if (depth_stencil != nullptr)
                depth_stencil->GetDesc(&depth_desc);
            trace_values[cursor++] = depth_desc.Flags;
            append_locked(action_kind::om_set_render_targets, trace_values.data(), cursor);
        }
        bool all_null = depth_stencil == nullptr;
        UINT non_null_count = depth_stencil != nullptr ? 1U : 0U;
        if (render_targets != nullptr)
        {
            for (UINT index = 0; index < render_target_count; ++index)
            {
                all_null = all_null && render_targets[index] == nullptr;
                non_null_count += render_targets[index] != nullptr ? 1U : 0U;
            }
        }
        const std::uint64_t values[] = {
            render_target_count,
            all_null ? 1ULL : 0ULL,
            non_null_count,
        };
        ID3D11RenderTargetView *view = render_target_count != 0 && render_targets != nullptr
            ? render_targets[0]
            : nullptr;
        ComPtr<ID3D11Texture2D> texture;
        D3D11_TEXTURE2D_DESC desc = {};
        const bool described = describe_rtv_texture(view, texture, desc);
        dispatch = observe_runtime_action_locked(
            d3d11_runtime_action_kind::om_render_targets,
            values,
            std::size(values),
            nullptr,
            texture.Get(),
            described ? &desc : nullptr);
    }
    return dispatch;
}

void d3d11_action_probe::finish_runtime_action_after(
    runtime_callback_dispatch &dispatch) noexcept
{
    dispatch_runtime_callback(dispatch);
}

void d3d11_action_probe::record_om_set_unordered_access_views(
    UINT start_slot, UINT count, ID3D11UnorderedAccessView *const *views) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ != d3d11_probe_state::recording)
        return;
    for (UINT offset = 0; offset < count; offset += 8)
    {
        const UINT chunk = std::min<UINT>(count - offset, 8);
        std::array<std::uint64_t, 32> values = {start_slot + offset, chunk, chunk};
        for (UINT index = 0; index < chunk; ++index)
        {
            std::uint64_t hash = 0;
            values[3 + index * 3] = uav_resource_id_locked(
                views != nullptr ? views[offset + index] : nullptr, hash);
            values[4 + index * 3] = hash;
            values[5 + index * 3] = UINT_MAX;
        }
        append_locked(action_kind::om_set_unordered_access_views,
            values.data(), 3 + chunk * 3);
    }
}

void d3d11_action_probe::record_om_set_render_targets_and_uavs(
    UINT render_target_count, ID3D11RenderTargetView *const *render_targets,
    ID3D11DepthStencilView *depth_stencil, UINT uav_start_slot, UINT uav_count,
    ID3D11UnorderedAccessView *const *uavs, const UINT *initial_counts) noexcept
{
    std::scoped_lock lock(mutex_);
    if (state_ != d3d11_probe_state::recording)
        return;
    if (render_target_count != D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL)
    {
        if (render_target_count > D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT)
        {
            coverage_incomplete_ = true;
            return;
        }
        std::array<std::uint64_t, 32> values = {render_target_count, render_target_count};
        for (UINT index = 0; index < render_target_count; ++index)
        {
            std::uint64_t hash = 0;
            values[2 + index * 2] = rtv_resource_id_locked(
                render_targets != nullptr ? render_targets[index] : nullptr, hash);
            values[3 + index * 2] = hash;
        }
        std::uint64_t depth_hash = 0;
        values[2 + render_target_count * 2] = dsv_resource_id_locked(depth_stencil, depth_hash);
        values[3 + render_target_count * 2] = depth_hash;
        D3D11_DEPTH_STENCIL_VIEW_DESC depth_desc = {};
        if (depth_stencil != nullptr)
            depth_stencil->GetDesc(&depth_desc);
        values[4 + render_target_count * 2] = depth_desc.Flags;
        append_locked(action_kind::om_set_render_targets,
            values.data(), 5 + render_target_count * 2);
    }
    if (uav_count != D3D11_KEEP_UNORDERED_ACCESS_VIEWS)
    {
        if (uav_start_slot > D3D11_PS_CS_UAV_REGISTER_COUNT ||
            uav_count > D3D11_PS_CS_UAV_REGISTER_COUNT - uav_start_slot)
        {
            coverage_incomplete_ = true;
            return;
        }
        std::array<std::uint64_t, 32> values = {uav_start_slot, uav_count, uav_count};
        for (UINT index = 0; index < uav_count; ++index)
        {
            std::uint64_t hash = 0;
            values[3 + index * 3] = uav_resource_id_locked(
                uavs != nullptr ? uavs[index] : nullptr, hash);
            values[4 + index * 3] = hash;
            values[5 + index * 3] = initial_counts != nullptr ? initial_counts[index] : UINT_MAX;
        }
        append_locked(action_kind::om_set_unordered_access_views,
            values.data(), 3 + uav_count * 3);
    }
}

bool d3d11_action_probe::write_capture_locked() noexcept
{
    if (output_directory_[0] == L'\0')
        return false;
    std::array<wchar_t, 32768> path = {};
    const wchar_t *label = label_ == d3d11_probe_label::effect_on
        ? L"ON"
        : (label_ == d3d11_probe_label::troubleshoot ? L"TROUBLESHOOT" : L"OFF");
    const int path_length = sweep_id_ != 0
        ? swprintf_s(path.data(), path.size(),
            L"%sTwinmeleon.D3D11Probe.%s.Sweep.%llu.Frame.%u.jsonl",
            output_directory_.data(), label,
            static_cast<unsigned long long>(sweep_id_), sweep_frame_)
        : swprintf_s(path.data(), path.size(),
            L"%sTwinmeleon.D3D11Probe.%s.Frame.%llu.%llu.jsonl",
            output_directory_.data(), label, static_cast<unsigned long long>(frame_id_),
            static_cast<unsigned long long>(GetTickCount64()));
    if (path_length <= 0)
        return false;

    const HANDLE file = CreateFileW(
        path.data(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;

    char line[4096] = {};
    const char *label_utf8 = label_ == d3d11_probe_label::effect_on
        ? "ON"
        : (label_ == d3d11_probe_label::troubleshoot ? "TROUBLESHOOT" : "OFF");
    int length = sprintf_s(
        line, sizeof(line),
        "{\"schema\":1,\"api\":\"d3d11\",\"capture\":\"%s\",\"frame_id\":%llu,"
        "\"action_count\":%zu,\"decision_count\":%zu,\"overflowed\":%s,"
        "\"coverage_incomplete\":%s,"
        "\"observer_events_dropped\":%llu,\"sweep_id\":%llu,\"sweep_frame\":%u,"
        "\"preset_action_count\":%zu,\"feature_start_token\":%zu,\"feature_end_token\":%zu,"
        "\"capture_a_token\":%zu,\"capture_b_logical_after_token\":%zu,"
        "\"capture_b_resource_token\":%zu,\"capture_b_token\":%zu,\"health\":{"
        "\"same_context\":%s,\"same_vtable\":%s,\"hooks_intact\":%s,"
        "\"caller_suppressed\":%s,\"probe_context\":%llu,\"present_context\":%llu,"
        "\"probe_vtable\":%llu,\"present_vtable\":%llu,\"entries_start\":%llu,"
        "\"entries_end\":%llu,\"accepted_start\":%llu,\"accepted_end\":%llu,"
        "\"context_rejected_start\":%llu,\"context_rejected_end\":%llu,"
        "\"suppressed_start\":%llu,\"suppressed_end\":%llu,"
        "\"capture_entries_start\":%llu,\"capture_entries_end\":%llu,"
        "\"capture_accepted_start\":%llu,\"capture_accepted_end\":%llu,"
        "\"capture_rejected_start\":%llu,\"capture_rejected_end\":%llu,"
        "\"capture_suppressed_start\":%llu,\"capture_suppressed_end\":%llu}}\r\n",
        label_utf8, static_cast<unsigned long long>(frame_id_), actions_.size(),
        troubleshoot_decisions_.size(), overflowed_ ? "true" : "false",
        coverage_incomplete_ ? "true" : "false",
        static_cast<unsigned long long>(observer_events_dropped_),
        static_cast<unsigned long long>(sweep_id_), sweep_frame_,
        runtime_preset_.action_count(), runtime_preset_.feature_start_index(),
        runtime_preset_.feature_end_index(), runtime_preset_.capture_a_index(),
        runtime_preset_.feature_end_index(), runtime_preset_.capture_b_index(),
        runtime_preset_.capture_b_index(),
        troubleshoot_health_end_.same_context ? "true" : "false",
        troubleshoot_health_end_.same_vtable ? "true" : "false",
        troubleshoot_health_end_.hooks_intact ? "true" : "false",
        troubleshoot_health_end_.suppressed_on_caller_thread ? "true" : "false",
        static_cast<unsigned long long>(troubleshoot_health_end_.probe_context),
        static_cast<unsigned long long>(troubleshoot_health_end_.present_context),
        static_cast<unsigned long long>(troubleshoot_health_end_.probe_vtable),
        static_cast<unsigned long long>(troubleshoot_health_end_.present_vtable),
        static_cast<unsigned long long>(troubleshoot_health_start_.hook_entries),
        static_cast<unsigned long long>(troubleshoot_health_end_.hook_entries),
        static_cast<unsigned long long>(troubleshoot_health_start_.hook_accepted),
        static_cast<unsigned long long>(troubleshoot_health_end_.hook_accepted),
        static_cast<unsigned long long>(troubleshoot_health_start_.hook_context_rejected),
        static_cast<unsigned long long>(troubleshoot_health_end_.hook_context_rejected),
        static_cast<unsigned long long>(troubleshoot_health_start_.hook_suppressed),
        static_cast<unsigned long long>(troubleshoot_health_end_.hook_suppressed),
        static_cast<unsigned long long>(troubleshoot_health_start_.capture_hook_entries),
        static_cast<unsigned long long>(troubleshoot_health_end_.capture_hook_entries),
        static_cast<unsigned long long>(troubleshoot_health_start_.capture_hook_accepted),
        static_cast<unsigned long long>(troubleshoot_health_end_.capture_hook_accepted),
        static_cast<unsigned long long>(troubleshoot_health_start_.capture_hook_rejected),
        static_cast<unsigned long long>(troubleshoot_health_end_.capture_hook_rejected),
        static_cast<unsigned long long>(troubleshoot_health_start_.capture_hook_suppressed),
        static_cast<unsigned long long>(troubleshoot_health_end_.capture_hook_suppressed));
    bool ok = length > 0 && write_all(file, line, static_cast<std::size_t>(length));
    for (std::size_t index = 0; ok && index < actions_.size(); ++index)
    {
        const action &item = actions_[index];
        const auto bytes = format_d3d11_action_line(line, sizeof(line), index,
            action_name(item.kind),
            std::span<const std::uint64_t>(item.values.data(), item.value_count));
        ok = bytes != 0 && write_all(file, line, bytes);
    }
    for (std::size_t index = 0; ok && index < troubleshoot_decisions_.size(); ++index)
    {
        const troubleshoot_decision &item = troubleshoot_decisions_[index];
        length = sprintf_s(
            line, sizeof(line),
            "{\"type\":\"matcher\",\"i\":%zu,\"seq\":%llu,\"raw_i\":%zu,"
            "\"kind\":\"%s\",\"v\":[%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu],\"n\":%zu,"
            "\"state_before\":%u,\"state_after\":%u,\"expected_before\":%zu,"
            "\"expected_after\":%zu,\"expected_cluster_start\":%s,"
            "\"expected_values\":%s,\"expected_relation\":%s,\"first_values\":%s,"
            "\"first_relation\":%s,\"outcome\":\"%s\",\"starts\":%llu,"
            "\"rejections\":%llu,\"complete\":%llu,\"callback_invoked\":%s,"
            "\"callback_succeeded\":%s}\r\n",
            index, static_cast<unsigned long long>(item.sequence), item.source_action_index,
            runtime_action_name(item.kind),
            static_cast<unsigned long long>(item.values[0]),
            static_cast<unsigned long long>(item.values[1]),
            static_cast<unsigned long long>(item.values[2]),
            static_cast<unsigned long long>(item.values[3]),
            static_cast<unsigned long long>(item.values[4]),
            static_cast<unsigned long long>(item.values[5]),
            static_cast<unsigned long long>(item.values[6]),
            static_cast<unsigned long long>(item.values[7]), item.value_count,
            static_cast<unsigned int>(item.state_before), static_cast<unsigned int>(item.state_after),
            item.expected_token_before, item.expected_token_after,
            item.expected_is_cluster_start ? "true" : "false",
            item.expected_values_match ? "true" : "false",
            item.expected_relation_match ? "true" : "false",
            item.first_values_match ? "true" : "false",
            item.first_relation_match ? "true" : "false",
            troubleshoot_outcome_name(item.outcome),
            static_cast<unsigned long long>(item.starts_after),
            static_cast<unsigned long long>(item.rejections_after),
            static_cast<unsigned long long>(item.complete_after),
            item.callback_invoked ? "true" : "false", item.callback_succeeded ? "true" : "false");
        ok = length > 0 && write_all(file, line, static_cast<std::size_t>(length));
    }
    if (ok)
    {
        length = sprintf_s(
            line, sizeof(line),
            "{\"complete\":true,\"resource_count\":%zu,\"object_count\":%zu}\r\n",
            resources_.size(), objects_.size());
        ok = length > 0 && write_all(file, line, static_cast<std::size_t>(length));
    }
    CloseHandle(file);
    return ok;
}

void d3d11_action_probe::reset_capture_locked(d3d11_probe_label label) noexcept
{
    label_ = label;
    frame_id_ = 0;
    overflowed_ = false;
    coverage_incomplete_ = false;
    observer_events_dropped_ = 0;
    actions_.clear();
    resources_.clear();
    objects_.clear();
    troubleshoot_decisions_.clear();
    troubleshoot_sequence_ = 0;
    troubleshoot_health_start_ = health_locked(context_);
    troubleshoot_health_end_ = troubleshoot_health_start_;
}
} // namespace twinmeleon
