#pragma once

#include "../compositor/d3d12_boundary_compositor.hpp"
#include "../compositor/d3d12_jitter_source.hpp"
#include "d3d12_runtime_bundle_selector.hpp"
#include "d3d12_runtime_preset.hpp"
#include "d3d12_input_origins.hpp"
#include "descriptor_index_table.hpp"
#include "effect_capture_state.hpp"
#include "d3d12_runtime_preset_bundle.hpp"
#include "runtime_cluster_matcher.hpp"
#include "runtime_occurrence_resolver.hpp"
#include "runtime_relation_candidates.hpp"
#include "d3d12_root_signature_layout.hpp"

#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <atomic>
#include <array>
#include <cstddef>
#include <cstdint>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace twinmeleon
{
enum class discovery_capture_label : std::uint8_t
{
    effect_off,
    effect_on,
};

using discovery_capture_state = effect_capture_state;

enum class discovery_capture_failure : std::uint8_t
{
    none,
    hook_installation,
    action_capacity,
    resource_capacity,
    pipeline_capacity,
    meta_command_capacity,
    synchronization,
    output_write,
    incomplete_lists,
};

struct discovery_capture_status
{
    discovery_capture_state state = discovery_capture_state::idle;
    discovery_capture_label label = discovery_capture_label::effect_off;
    discovery_capture_failure failure = discovery_capture_failure::none;
    std::uint64_t sweep_id = 0;
    std::uint32_t action_count = 0;
    bool sweep_active = false;
    std::uint32_t sweep_command_list_ordinal = 0;
    std::uint32_t sweep_repetition = 0;
    std::uint32_t sweep_repetition_count = 0;
    std::uint32_t sweep_seen_resets = 0;
    std::uint32_t sweep_terminal_target_ordinal = 0;
    std::uint32_t sweep_terminal_seen_resets = 0;
    bool sweep_waiting_for_present = false;
    bool sweep_frame_open = false;
    std::uint64_t dxgi_present_calls = 0;
    std::uint64_t sweep_incomplete_list_skips = 0;
    std::uint32_t sweep_recorded_lists = 0;
    std::uint32_t sweep_submitted_lists = 0;
    std::uint32_t sweep_written_lists = 0;
    bool active_list = false;
    bool closed_list = false;
    bool submitted_queue = false;
    bool completion_fence = false;
};

enum class d3d12_observer_initialization_stage : std::uint8_t
{
    none,
    create_factory,
    create_device,
    create_command_queue,
    create_allocator,
    create_command_list,
    create_swap_chain,
    install_hooks,
    close_probe_list,
};

struct d3d12_observer_initialization_result
{
    bool initialized = false;
    d3d12_observer_initialization_stage failed_stage = d3d12_observer_initialization_stage::none;
    HRESULT hresult = S_OK;
};

// The generic observer bootstraps its hooks with a private 1x1 swap chain.
// ReShade may synchronously expose that swap chain as another effect runtime,
// which must not recursively initialize another observer.
bool d3d12_generic_observer_probe_active_on_this_thread() noexcept;

struct d3d12_command_list_hook_probe
{
    bool valid = false;
    bool same_vtable = false;
    bool reset_hooked = false;
    bool reset_is_original = false;
    bool clear_state_hooked = false;
    bool clear_state_is_original = false;
    bool clear_uav_float_hooked = false;
    bool clear_uav_float_is_original = false;
};

enum class d3d12_runtime_match_state : std::uint8_t
{
    disabled,
    seeking,
    matching,
    matched_waiting_for_close,
    waiting_for_submit,
    waiting_for_signal,
    waiting_for_completion,
    ready,
    failed,
    selecting_bundle,
};

enum class d3d12_runtime_capture_failure_stage : std::uint8_t
{
    none,
    missing_source,
    source_device,
    invalid_source_description,
    device_mismatch,
    target_creation,
    target_description_mismatch,
    missing_copy_commands,
    output_normalization,
    boundary_composition,
    descriptor_capacity_exhausted,
    invalid_preset,
    callback_state,
    command_list_close,
    queue_signal,
    fence_completion,
    bundle_activation,
};

struct d3d12_runtime_barrier_batch_probe
{
    bool valid = false;
    std::uint32_t count = 0;
    std::uint32_t capture_index = 0;
    std::uint32_t capture_type = 0;
    std::uintptr_t capture_resource = 0;
    bool capture_is_a = false;
    std::uint32_t next_type = 0;
    std::uintptr_t next_resource = 0;
    bool next_is_capture_resource = false;
    bool next_is_a = false;
    std::uint32_t next_state_before = 0;
    std::uint32_t next_state_after = 0;
    std::uint32_t next_flags = 0;
};

struct d3d12_runtime_match_status
{

    d3d12_runtime_match_state state = d3d12_runtime_match_state::disabled;
    d3d12_runtime_preset_failure preset_failure = d3d12_runtime_preset_failure::none;
    d3d12_runtime_bundle_failure bundle_failure = d3d12_runtime_bundle_failure::none;
    std::uint32_t matched_actions = 0;
    std::uint64_t completed_pairs = 0;
    std::uint32_t descriptor_slots_used = 0;
    std::uint64_t descriptor_recycles = 0;
    std::uint64_t candidate_starts = 0;
    std::uint64_t candidate_rejections = 0;
    std::uint64_t foreign_command_list_actions = 0;
    std::uint64_t foreign_command_list_candidate_starts = 0;
    std::uint64_t transient_recoveries = 0;
    std::uint64_t occurrence_selections = 0;
    std::uint64_t occurrence_close_resets = 0;
    std::uint64_t occurrence_reset_short_lists = 0;
    std::uint64_t occurrence_reset_full_lists = 0;
    std::uint64_t occurrence_selected_starts = 0;
    std::uint64_t occurrence_selected_lookback_failures = 0;
    std::uint64_t occurrence_selected_rejections = 0;
    std::uint64_t occurrence_live_score_rejections = 0;
    std::uint32_t occurrence_last_live_score = 0;
    std::uint64_t occurrence_selected_completions = 0;
    std::uint32_t occurrence_last_selected_rejected_token = 0;
    d3d12_runtime_action_kind occurrence_last_selected_rejected_kind =
        d3d12_runtime_action_kind::other;
    bool occurrence_last_selected_rejected_same_a = false;
    std::array<std::uint32_t, 3> occurrence_last_selected_rejected_dispatch = {};
    std::uintptr_t occurrence_last_selected_rejected_pipeline = 0;
    std::array<std::uint32_t, 3> occurrence_last_matched_dispatch = {};
    std::uintptr_t occurrence_last_matched_pipeline = 0;
    std::uint64_t barrier_sibling_skips = 0;
    std::uint64_t interleaved_dispatch_skips = 0;
    std::uint64_t uav_relation_bindings = 0;
    std::uint64_t uav_relation_missing = 0;
    // 0=origin replacements, 1=resolved UAVs, 2=identity mismatches;
    // 3..7=missing state/table/heap/view/resource, 8..11=last origin/output W/H,
    // 12=origin capacity loss, 13=descriptor without a state-bearing origin.
    std::array<std::uint64_t, 14> relation_probe = {};
    std::uint64_t after_call_barrier_batches = 0;
    std::uint32_t last_after_call_barrier_count = 0;
    std::uint32_t last_after_call_barrier_index = 0;
    std::uint32_t callback_state_failure_mask = 0;
    d3d12_runtime_barrier_batch_probe callback_failure_barrier_batch = {};
    std::uint64_t lookback_bind_failures = 0;
    std::uint64_t superior_candidate_starts = 0;
    std::uint64_t cluster_binding_replacements = 0;
    std::uint64_t required_condition_failures = 0;
    std::uint64_t condition_output_width = 0;
    std::uint64_t condition_output_height = 0;
    std::uint64_t condition_upstream_width = 0;
    std::uint64_t condition_upstream_height = 0;
    std::uint32_t last_rejected_action = 0;
    d3d12_runtime_action_kind last_rejected_kind = d3d12_runtime_action_kind::other;
    std::uint32_t last_rejected_value_count = 0;
    std::array<std::uint64_t, 16> last_rejected_values = {};
    std::uint64_t observed_resets = 0;
    std::uint64_t observed_clear_states = 0;
    std::uint64_t observed_actions = 0;
    std::uint64_t observed_clear_uav_float = 0;
    std::uint64_t first_kind_observations = 0;
    std::uint64_t first_token_rejections = 0;
    std::uint64_t last_first_token_values_hash = 0;
    std::uint32_t present_width = 0;
    std::uint32_t present_height = 0;
    bool present_sized_preset = false;
    std::uint32_t reference_kind = 0;
    std::uint32_t reference_count = 0;
    std::uint64_t reference_dimension = 0;
    std::uint64_t reference_width = 0;
    std::uint64_t reference_height = 0;
    std::uint64_t reference_format = 0;
    std::uint64_t first_near_observations = 0;
    std::array<std::uint64_t, 11> last_first_near_values = {};
    d3d12_runtime_capture_failure_stage capture_failure_stage =
        d3d12_runtime_capture_failure_stage::none;
    std::int32_t capture_failure_hresult = S_OK;
    std::uint32_t capture_failure_action = 0;
    std::uint32_t capture_failure_dimension = 0;
    std::uint64_t capture_failure_width = 0;
    std::uint32_t capture_failure_height = 0;
    std::uint32_t capture_failure_depth_or_array_size = 0;
    std::uint32_t capture_failure_mip_levels = 0;
    std::uint32_t capture_failure_sample_count = 0;
    std::uint32_t capture_failure_sample_quality = 0;
    std::uint32_t capture_failure_format = 0;
    std::uint32_t capture_failure_flags = 0;
    D3D12_RESOURCE_DESC capture_failure_target_desc = {};
    d3d12_boundary_failure_reason capture_failure_compositor_reason =
        d3d12_boundary_failure_reason::none;
    D3D12_RESOURCE_DESC capture_failure_normalization_a_desc = {};
    D3D12_RESOURCE_DESC capture_failure_normalization_b_desc = {};
    D3D12_RESOURCE_DESC capture_failure_normalization_output_desc = {};
    std::uint64_t probe_complete_matches = 0;
    std::uint64_t probe_a_width = 0;
    std::uint32_t probe_a_height = 0;
    std::uint32_t probe_a_format = 0;
    std::uint32_t probe_a_initial_state = 0;
    std::uint32_t probe_a_final_state = 0;
    std::uint32_t probe_a_transition_count = 0;
    std::uint32_t probe_a_action_reference_count = 0;
    std::uint32_t bundle_candidate_count = 0;
    std::uint32_t bundle_selected_candidate = UINT32_MAX;
    std::uint64_t bundle_completed_observations = 0;
    std::uint64_t bundle_first_kind_observations = 0;
    std::uint64_t bundle_first_token_matches = 0;
    std::uint64_t bundle_candidate_starts = 0;
    std::uint32_t bundle_last_rejected_token = 0;
    std::uint64_t bundle_required_condition_failures = 0;
    std::uint32_t bundle_consistent_observations = 0;
    std::uint32_t bundle_required_consistent_observations = 0;
    std::uint32_t bundle_last_condition_candidate = UINT32_MAX;
    std::uint64_t bundle_condition_output_width = 0;
    std::uint64_t bundle_condition_output_height = 0;
    std::uint64_t bundle_condition_upstream_width = 0;
    std::uint64_t bundle_condition_upstream_height = 0;
    runtime_candidate_selection_reason bundle_selection_reason =
        runtime_candidate_selection_reason::no_eligible_candidate;
    std::uint32_t bundle_best_score = 0;
    std::uint32_t bundle_runner_up_score = 0;
    std::uint32_t bundle_winning_margin = 0;
    runtime_occurrence_snapshot occurrences;
};

struct d3d12_runtime_composition_snapshot
{
    std::uint64_t serial = 0;
    display_mode mode = display_mode::full_b;
    float wipe_position = 0.5F;
    bool show_divider = false;
    bool writeback_enabled = false;
    float crop_position = 0.5F;
    layout_animation_frame animation{};
};

struct d3d12_runtime_pair
{
    HANDLE a_shared_handle = nullptr;
    HANDLE b_shared_handle = nullptr;
    std::uint64_t serial = 0;
    std::uint64_t surface_generation = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    d3d12_runtime_composition_snapshot composition = {};
};

struct d3d12_runtime_surface_requirement
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
};

struct d3d12_runtime_candidate_info
{
    std::array<char, 128> candidate_id = {};
    std::array<char, 160> validation_coverage = {};
    std::array<char, 65> program_sha256 = {};
    std::uint32_t score = 0;
    std::uint32_t observed_score = 0;
    bool preview_available = false;
};

struct d3d12_runtime_candidate_snapshot
{
    std::array<d3d12_runtime_candidate_info,
        d3d12_runtime_preset_bundle::maximum_candidates> candidates = {};
    std::uint32_t candidate_count = 0;
    std::uint32_t selected_candidate = UINT32_MAX;
    bool anchor_preview = false;
    std::uint32_t anchor_action_count = 0;
    std::uint32_t anchor_resource_count = 0;
    std::uint32_t anchor_stable_candidate = UINT32_MAX;
    std::array<std::uint32_t, d3d12_runtime_preset_bundle::maximum_candidates> anchor_actions = {};
};

enum class d3d12_anchor_pair_result : std::uint8_t
{
    applied,
    invalid_pair,
    output_surface_mismatch,
    allocation_failure,
};

enum class d3d12_runtime_observation : std::uint8_t
{
    none = 0,
    capture_a_after_call = 1,
    capture_b_after_call = 2,
    capture_a_and_b_after_call = 3,
};

// Discovery-only D3D12 observer. The runtime oracle supplies a command-list object at a
// known boundary, but all captured data comes from generic D3D12 calls after that point.
// No provider name, callback identity, pointer value, or event ordinal is serialized as
// a reusable matching feature.
class d3d12_action_recorder
{
public:
    using present_callback = void (*)(IDXGISwapChain *, ID3D12CommandQueue *, void *) noexcept;

    d3d12_action_recorder() = default;
    ~d3d12_action_recorder();
    d3d12_action_recorder(const d3d12_action_recorder &) = delete;
    d3d12_action_recorder &operator=(const d3d12_action_recorder &) = delete;

    void set_output_directory(const wchar_t *directory) noexcept;
    d3d12_runtime_preset_load_result load_runtime_preset(
        const wchar_t *path,
        const runtime_preset_environment *environment = nullptr) noexcept;
    d3d12_runtime_preset_load_result load_runtime_preset_content(
        std::string_view content) noexcept;
    d3d12_runtime_bundle_load_result load_runtime_preset_bundle(
        const wchar_t *path) noexcept;
    d3d12_observer_initialization_result initialize_generic_observer(bool descriptor_content = true) noexcept;
    bool require_descriptor_observation() noexcept;
    bool set_observation_enabled(bool enabled) noexcept;
    bool observation_enabled() const noexcept { return observation_enabled_.load(std::memory_order_acquire); }
    bool quiesce_runtime_gpu(std::uint32_t timeout_milliseconds) noexcept;
    d3d12_command_list_hook_probe probe_command_list_hooks(
        ID3D12GraphicsCommandList *command_list) const noexcept;
    void set_present_callback(present_callback callback, void *context) noexcept;
    bool request_capture(discovery_capture_label label) noexcept;
    bool request_capture_sweep(discovery_capture_label label) noexcept;
    bool begin_frame(
        ID3D12Device *device,
        ID3D12GraphicsCommandList *command_list,
        std::uint64_t frame_id) noexcept;
    void reset() noexcept;

    discovery_capture_status status() const noexcept;
    // Read-only diagnostic access to the existing descriptor-copy observer.
    ID3D12Resource *diagnostic_shader_resource(D3D12_GPU_DESCRIPTOR_HANDLE table,
        std::uint32_t offset, D3D12_CPU_DESCRIPTOR_HANDLE &observed_cpu) const noexcept;
    bool diagnostic_descriptor_table(D3D12_GPU_DESCRIPTOR_HANDLE table,
        D3D12_CPU_DESCRIPTOR_HANDLE &cpu, UINT &remaining, UINT &increment,
        D3D12_DESCRIPTOR_HEAP_TYPE &type) const noexcept;
    d3d12_root_signature_layout diagnostic_root_layout(ID3D12RootSignature *root) const noexcept;
    std::pair<std::size_t,std::size_t> diagnostic_root_catalog_size() const noexcept;
    d3d12_runtime_match_status runtime_status() const noexcept;
    d3d12_runtime_candidate_snapshot runtime_candidates() const noexcept;
    bool select_runtime_candidate(std::uint32_t index) noexcept;
    bool select_runtime_occurrence(std::uint32_t index) noexcept;
    d3d12_anchor_pair_result select_runtime_anchor_pair(
        std::uint32_t a_index,
        std::uint32_t b_index,
        std::uint32_t resource_index) noexcept;
    bool selected_runtime_candidate_program(
        std::string &candidate_id,
        std::string &program_text) const noexcept;
    bool runtime_surface_requirement(
        d3d12_runtime_surface_requirement &requirement,
        std::uint32_t present_width = 0,
        std::uint32_t present_height = 0) const noexcept;
    void set_runtime_present_dimensions(std::uint32_t width, std::uint32_t height) noexcept;
    bool configure_runtime_shared_surfaces(
        HANDLE a_shared_handle,
        HANDLE b_shared_handle,
        std::uint64_t surface_generation,
        std::uint32_t present_width = 0,
        std::uint32_t present_height = 0) noexcept;
    void set_runtime_composition(
        display_mode mode,
        float wipe_position,
        bool show_divider,
        bool writeback_enabled = true, float crop_position = 0.5F) noexcept;
    void set_runtime_stabilization_mode(temporal_jitter_compensation_mode mode) noexcept;
    void set_jitter_enabled(bool value);
    bool jitter_enabled() const noexcept { return jitter_feature_enabled_.load(std::memory_order_acquire); }
    void observe_jitter_binding(ID3D12GraphicsCommandList *list, UINT stage, UINT slot,
        ID3D12Resource *buffer, UINT64 offset, UINT bytes);
    void observe_jitter_values(ID3D12GraphicsCommandList *list, UINT stage, UINT slot,
        std::span<const std::byte> values);
    void set_jitter_preset(const std::wstring &path);
    void save_jitter_for_preset(const std::wstring &path);
    bool calibrate_jitter();
    std::string jitter_status();
    std::string jitter_diagnostics();
    bool jitter_calibrating();
    bool acquire_runtime_pair(d3d12_runtime_pair &pair) noexcept;
    bool latest_runtime_composition(d3d12_runtime_composition_snapshot &snapshot) const noexcept;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> runtime_descriptor_recovery_queue() const noexcept;
    bool recover_runtime_descriptor_capacity_after_gpu_idle(ID3D12CommandQueue *queue) noexcept;

    d3d12_runtime_observation observe_runtime_action_before(
        ID3D12GraphicsCommandList *command_list,
        d3d12_runtime_action_kind kind,
        std::span<const std::uint64_t> values,
        ID3D12Resource *capture_source = nullptr,
        D3D12_RESOURCE_STATES capture_source_state = D3D12_RESOURCE_STATE_COMMON) noexcept;
    void finish_runtime_action_after(
        ID3D12GraphicsCommandList *command_list,
        d3d12_runtime_observation observation) noexcept;
    void note_runtime_after_call_barrier_batch(
        ID3D12GraphicsCommandList *command_list,
        UINT count,
        UINT index,
        const D3D12_RESOURCE_BARRIER *barriers) noexcept;
    UINT preferred_runtime_capture_a_barrier_sibling(
        ID3D12GraphicsCommandList *command_list,
        UINT count,
        const D3D12_RESOURCE_BARRIER *barriers) const noexcept;
    bool runtime_barrier_sibling_can_advance(
        d3d12_runtime_action_kind kind) const noexcept;
    void update_runtime_resource_states_after(
        ID3D12GraphicsCommandList *command_list,
        UINT count,
        const D3D12_RESOURCE_BARRIER *barriers) noexcept;
    void remember_runtime_pipeline_state(
        ID3D12GraphicsCommandList *command_list,
        ID3D12PipelineState *pipeline_state) noexcept;
    void remember_runtime_descriptor_heaps(
        ID3D12GraphicsCommandList *command_list,
        UINT count,
        ID3D12DescriptorHeap *const *descriptor_heaps) noexcept;
    void remember_runtime_compute_root_signature(
        ID3D12GraphicsCommandList *command_list,
        ID3D12RootSignature *root_signature) noexcept;
    void remember_runtime_compute_root_descriptor_table(
        ID3D12GraphicsCommandList *command_list,
        UINT root_parameter_index,
        D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor) noexcept;
    void remember_runtime_compute_root_constants(
        ID3D12GraphicsCommandList *command_list,
        UINT root_parameter_index,
        UINT value_count,
        const void *values,
        UINT destination_offset) noexcept;
    void remember_runtime_compute_root_view(
        ID3D12GraphicsCommandList *command_list,
        std::uint32_t kind,
        UINT root_parameter_index,
        D3D12_GPU_VIRTUAL_ADDRESS address) noexcept;
    void remember_runtime_graphics_descriptor_table(
        ID3D12GraphicsCommandList *command_list,
        UINT root_parameter_index,
        D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor) noexcept;
    void clear_runtime_graphics_descriptor_tables(
        ID3D12GraphicsCommandList *command_list) noexcept;

    // Called only by the installed COM method shims.
    void begin_command_list_from_reset(
        ID3D12GraphicsCommandList *command_list,
        ID3D12PipelineState *initial_state) noexcept;
    void observe_command_list_clear_state(
        ID3D12GraphicsCommandList *command_list,
        ID3D12PipelineState *initial_state) noexcept;
    bool is_recording(ID3D12GraphicsCommandList *command_list) const noexcept;
    bool is_recording_interface(const void *command_list) const noexcept;
    bool needs_descriptor_observation() const noexcept;
    bool needs_render_target_descriptor_observation() const noexcept;
    bool needs_close_observation(ID3D12GraphicsCommandList *command_list) const noexcept;
    void record_set_pipeline_state(ID3D12PipelineState *pipeline_state) noexcept;
    void record_set_descriptor_heaps(
        UINT count,
        ID3D12DescriptorHeap *const *descriptor_heaps) noexcept;
    void record_set_compute_root_signature(ID3D12RootSignature *root_signature) noexcept;
    void record_set_compute_root_descriptor_table(
        UINT root_parameter_index,
        D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor) noexcept;
    void record_set_compute_root_constant(
        UINT root_parameter_index,
        UINT value,
        UINT destination_offset) noexcept;
    void record_set_compute_root_constants(
        UINT root_parameter_index,
        UINT value_count,
        const void *values,
        UINT destination_offset) noexcept;
    void record_set_compute_root_view(
        std::uint32_t kind,
        UINT root_parameter_index,
        D3D12_GPU_VIRTUAL_ADDRESS address) noexcept;
    void record_set_graphics_root_signature(ID3D12RootSignature *root_signature) noexcept;
    void record_set_graphics_root_descriptor_table(
        UINT root_parameter_index,
        D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor) noexcept;
    void record_set_graphics_root_constant(
        UINT root_parameter_index,
        UINT value,
        UINT destination_offset) noexcept;
    void record_set_graphics_root_constants(
        UINT root_parameter_index,
        UINT value_count,
        const void *values,
        UINT destination_offset) noexcept;
    void record_set_graphics_root_view(
        std::uint32_t kind,
        UINT root_parameter_index,
        D3D12_GPU_VIRTUAL_ADDRESS address) noexcept;
    void record_set_render_targets(
        UINT render_target_count,
        const D3D12_CPU_DESCRIPTOR_HANDLE *render_targets,
        BOOL single_contiguous_range,
        const D3D12_CPU_DESCRIPTOR_HANDLE *depth_stencil) noexcept;
    void record_draw_instanced(
        UINT vertex_count,
        UINT instance_count,
        UINT start_vertex,
        UINT start_instance) noexcept;
    void record_draw_indexed_instanced(
        UINT index_count,
        UINT instance_count,
        UINT start_index,
        INT base_vertex,
        UINT start_instance) noexcept;
    void record_clear_render_target_view(
        D3D12_CPU_DESCRIPTOR_HANDLE render_target,
        UINT rectangle_count) noexcept;
    void record_clear_depth_stencil_view(
        D3D12_CPU_DESCRIPTOR_HANDLE depth_stencil,
        D3D12_CLEAR_FLAGS flags,
        UINT rectangle_count) noexcept;
    void record_dispatch(UINT x, UINT y, UINT z) noexcept;
    void record_execute_indirect(ID3D12CommandSignature *signature, UINT max_count,
        ID3D12Resource *arguments, UINT64 argument_offset,
        ID3D12Resource *count_buffer, UINT64 count_offset) noexcept;
    void record_dispatch_rays(const D3D12_DISPATCH_RAYS_DESC *description) noexcept;
    void record_copy_buffer_region(
        ID3D12Resource *destination,
        UINT64 destination_offset,
        ID3D12Resource *source,
        UINT64 source_offset,
        UINT64 byte_count) noexcept;
    void record_copy_texture_region(
        const D3D12_TEXTURE_COPY_LOCATION *destination,
        UINT destination_x,
        UINT destination_y,
        UINT destination_z,
        const D3D12_TEXTURE_COPY_LOCATION *source,
        const D3D12_BOX *source_box) noexcept;
    void record_copy_resource(ID3D12Resource *destination, ID3D12Resource *source) noexcept;
    void record_resolve_subresource(
        ID3D12Resource *destination,
        UINT destination_subresource,
        ID3D12Resource *source,
        UINT source_subresource,
        DXGI_FORMAT format) noexcept;
    void record_resource_barriers(UINT count, const D3D12_RESOURCE_BARRIER *barriers) noexcept;
    void record_clear_unordered_access(
        bool floating_point,
        D3D12_GPU_DESCRIPTOR_HANDLE view_gpu_handle,
        D3D12_CPU_DESCRIPTOR_HANDLE view_cpu_handle,
        ID3D12Resource *resource,
        UINT rectangle_count) noexcept;
    void record_marker(std::uint32_t kind, UINT metadata, const void *data, UINT size) noexcept;
    void record_meta_command(
        bool initialize,
        ID3D12MetaCommand *meta_command,
        const void *parameters,
        SIZE_T parameter_size) noexcept;
    void finish_frame(ID3D12GraphicsCommandList *command_list, HRESULT close_result) noexcept;
    bool recording_commands() const noexcept
    {
        return state_.load(std::memory_order_acquire) == discovery_capture_state::recording;
    }
    void record_ngx_output(ID3D12Resource *resource, std::uint64_t evaluation,
                           std::uint64_t result) noexcept;
    void finish_submission(
        ID3D12CommandQueue *queue,
        UINT command_list_count,
        ID3D12CommandList *const *command_lists,
        std::uint64_t observation_begin = 0,
        std::uint64_t observation_end = 0) noexcept;
    void observe_present(IDXGISwapChain *swap_chain) noexcept;
    void finish_queue_signal(
        ID3D12CommandQueue *queue,
        ID3D12Fence *fence,
        UINT64 value,
        HRESULT signal_result) noexcept;
    void poll_completion() noexcept;

    // Persistent device-object facts used by discovery captures. These are
    // collected when objects are created because command-list use sites cannot
    // recover shader bytecode, serialized root signatures, or descriptor writes.
    void observe_root_signature_created(
        ID3D12RootSignature *root_signature,
        const void *serialized_blob,
        SIZE_T blob_length) noexcept;
    void observe_compute_pipeline_created(
        ID3D12PipelineState *pipeline_state,
        const D3D12_COMPUTE_PIPELINE_STATE_DESC &description) noexcept;
    void observe_graphics_pipeline_created(
        ID3D12PipelineState *pipeline_state,
        const D3D12_GRAPHICS_PIPELINE_STATE_DESC &description) noexcept;
    void observe_descriptor_heap_created(
        ID3D12Device *device,
        ID3D12DescriptorHeap *descriptor_heap,
        bool newly_created = true) noexcept;
    void observe_descriptor_heaps_bound(
        UINT count,
        ID3D12DescriptorHeap *const *descriptor_heaps) noexcept;
    void observe_constant_buffer_view_created(
        const D3D12_CONSTANT_BUFFER_VIEW_DESC *description,
        D3D12_CPU_DESCRIPTOR_HANDLE destination) noexcept;
    void observe_shader_resource_view_created(
        ID3D12Resource *resource,
        const D3D12_SHADER_RESOURCE_VIEW_DESC *description,
        D3D12_CPU_DESCRIPTOR_HANDLE destination) noexcept;
    void observe_unordered_access_view_created(
        ID3D12Resource *resource,
        ID3D12Resource *counter_resource,
        const D3D12_UNORDERED_ACCESS_VIEW_DESC *description,
        D3D12_CPU_DESCRIPTOR_HANDLE destination) noexcept;
    void observe_render_target_view_created(
        ID3D12Resource *resource,
        const D3D12_RENDER_TARGET_VIEW_DESC *description,
        D3D12_CPU_DESCRIPTOR_HANDLE destination) noexcept;
    void observe_depth_stencil_view_created(
        ID3D12Resource *resource,
        const D3D12_DEPTH_STENCIL_VIEW_DESC *description,
        D3D12_CPU_DESCRIPTOR_HANDLE destination) noexcept;
    void observe_descriptors_copied(
        ID3D12Device *device,
        UINT destination_range_count,
        const D3D12_CPU_DESCRIPTOR_HANDLE *destination_range_starts,
        const UINT *destination_range_sizes,
        UINT source_range_count,
        const D3D12_CPU_DESCRIPTOR_HANDLE *source_range_starts,
        const UINT *source_range_sizes,
        D3D12_DESCRIPTOR_HEAP_TYPE type) noexcept;
    void observe_descriptors_copied_simple(
        ID3D12Device *device,
        UINT descriptor_count,
        D3D12_CPU_DESCRIPTOR_HANDLE destination_start,
        D3D12_CPU_DESCRIPTOR_HANDLE source_start,
        D3D12_DESCRIPTOR_HEAP_TYPE type) noexcept;

private:
    d3d12_runtime_preset_load_result install_runtime_preset(
        std::unique_ptr<d3d12_runtime_preset> pending_preset,
        d3d12_runtime_preset_load_result result) noexcept;
    enum class action_kind : std::uint16_t
    {
        set_pipeline_state,
        set_descriptor_heaps,
        set_compute_root_signature,
        set_compute_root_descriptor_table,
        set_compute_root_constant,
        set_compute_root_constants,
        set_compute_root_cbv,
        set_compute_root_srv,
        set_compute_root_uav,
        set_graphics_root_signature,
        set_graphics_root_descriptor_table,
        set_graphics_root_constant,
        set_graphics_root_constants,
        set_graphics_root_cbv,
        set_graphics_root_srv,
        set_graphics_root_uav,
        set_render_targets,
        draw_instanced,
        draw_indexed_instanced,
        dispatch,
        copy_buffer_region,
        copy_texture_region,
        copy_resource,
        resolve_subresource,
        transition_barrier,
        aliasing_barrier,
        uav_barrier,
        clear_uav_uint,
        clear_uav_float,
        clear_render_target_view,
        clear_depth_stencil_view,
        set_marker,
        begin_event,
        end_event,
        close,
        resource_definition,
        pipeline_definition,
        initialize_meta_command,
        execute_meta_command,
        meta_command_definition,
        execute_command_lists,
        queue_signal,
        fence_completed,
        execute_indirect,
        dispatch_rays,
        ngx_output,
    };

    struct action
    {
        action_kind kind = action_kind::dispatch;
        std::array<std::uint64_t, 16> values = {};
    };

    struct resource_entry
    {
        ID3D12Resource *resource = nullptr;
        std::uint32_t id = 0;
        D3D12_RESOURCE_DESC description = {};
    };

    struct sweep_resource_entry
    {
        ID3D12Resource *resource = nullptr;
        D3D12_RESOURCE_DESC description = {};
        std::uint32_t id = 0;
    };

    struct pipeline_entry
    {
        ID3D12PipelineState *pipeline = nullptr;
        std::uint32_t id = 0;
        std::uint64_t cached_blob_hash = 0;
        std::uint64_t cached_blob_size = 0;
        bool has_cached_blob_hash = false;
        std::uint64_t pipeline_kind = 0;
        std::uint64_t root_signature_hash = 0;
        std::uint64_t shader_hash = 0;
        std::uint64_t structure_hash = 0;
    };

    struct root_signature_feature_entry
    {
        ID3D12RootSignature *root_signature = nullptr;
        std::uint64_t blob_hash = 0;
        std::uint64_t blob_size = 0;
        d3d12_root_signature_layout layout;
    };

    struct pipeline_feature_entry
    {
        ID3D12PipelineState *pipeline = nullptr;
        std::uint64_t pipeline_kind = 0;
        std::uint64_t root_signature_hash = 0;
        std::uint64_t shader_hash = 0;
        std::uint64_t structure_hash = 0;
    };

    struct descriptor_heap_feature_entry
    {
        ID3D12DescriptorHeap *heap = nullptr;
        D3D12_DESCRIPTOR_HEAP_TYPE type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        std::uint32_t descriptor_count = 0;
        std::uint32_t increment = 0;
        std::uint32_t flags = 0;
        std::uint32_t node_mask = 0;
        std::size_t cpu_start = 0;
        std::uint64_t gpu_start = 0;
        std::uint64_t content_hash = 0;
        std::uint32_t populated_count = 0;
        std::uint32_t generation = 1;
    };

    struct descriptor_feature_entry
    {
        std::size_t cpu_handle = 0;
        std::uint64_t signature = 0;
        ID3D12Resource *resource = nullptr;
        ID3D12DescriptorHeap *heap = nullptr;
        std::uint32_t heap_generation = 0;
        std::uint8_t view_kind = 0;
        std::uint8_t state = 0;
        bool source_heap_unknown = false;
    };

    struct descriptor_probe_entry
    {
        std::size_t parent_seq = 0;
        std::uint32_t root_parameter = 0;
        std::uint32_t descriptor_offset = 0;
        std::uint8_t view_kind = 0;
        std::uint64_t resource_identity = 0;
        d3d12_root_signature_layout::slot_match range_match =
            d3d12_root_signature_layout::slot_match::unknown;
        d3d12_root_signature_layout::status layout_status =
            d3d12_root_signature_layout::status::unavailable;
        bool source_heap_unknown = false;
    };

    // A sweep records each command list independently. Only immutable CPU data is handed
    // to the writer thread; no D3D12 object is dereferenced after submission.
    struct sweep_list_record
    {
        ID3D12GraphicsCommandList *command_list = nullptr;
        std::uint64_t frame_id = 0;
        std::uint64_t sweep_id = 0;
        std::uint32_t frame_ordinal = 0;
        std::uint32_t list_ordinal = 0;
        HRESULT close_result = S_OK;
        bool closed = false;
        bool submitted = false;
        bool descriptor_probes_truncated = false;
        ID3D12RootSignature *compute_root_signature = nullptr;
        ID3D12RootSignature *graphics_root_signature = nullptr;
        std::vector<action> actions;
        std::vector<descriptor_probe_entry> descriptor_probes;
        std::vector<std::uint32_t> defined_resources;
        std::vector<std::uint32_t> defined_pipelines;
        std::vector<std::uint32_t> defined_meta_commands;
    };

    struct meta_command_entry
    {
        ID3D12MetaCommand *meta_command = nullptr;
        std::uint32_t id = 0;
        std::uint64_t debug_name_hash = 0;
        bool has_debug_name_hash = false;
    };

    static constexpr std::size_t maximum_actions = 16384;
    static constexpr std::size_t maximum_resources = 2048;
    static constexpr std::size_t maximum_sweep_resources = 8192;
    static constexpr std::size_t maximum_pipelines = 512;
    static constexpr std::size_t maximum_meta_commands = 128;
    static constexpr std::size_t maximum_root_signature_features = 1024;
    static constexpr std::size_t maximum_pipeline_features = 4096;
    static constexpr std::size_t maximum_descriptor_heap_features = 512;
    // Keep the maximum 16384 actions plus probes below the generator's
    // 30000-line trace limit while allowing busy descriptor-table lists.
    static constexpr std::size_t maximum_descriptor_probes = 12288;

    bool install_hooks(ID3D12GraphicsCommandList *command_list) noexcept;
    bool install_device_hooks(ID3D12Device *device) noexcept;
    bool install_queue_hooks(ID3D12CommandQueue *queue) noexcept;
    bool install_swap_chain_hooks(IDXGISwapChain *swap_chain) noexcept;
    void append(action_kind kind, const std::array<std::uint64_t, 16> &values = {}) noexcept;
    void record_root_descriptor_table(
        bool graphics, UINT root_parameter_index,
        D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor) noexcept;
    std::uint32_t resource_id(ID3D12Resource *resource) noexcept;
    std::uint32_t sweep_resource_id(
        ID3D12Resource *resource,
        const D3D12_RESOURCE_DESC &description) noexcept;
    std::uint32_t pipeline_id(ID3D12PipelineState *pipeline_state) noexcept;
    std::uint32_t meta_command_id(ID3D12MetaCommand *meta_command) noexcept;
    const root_signature_feature_entry *root_signature_feature_locked(
        ID3D12RootSignature *root_signature) const noexcept;
    const pipeline_feature_entry *pipeline_feature_locked(
        ID3D12PipelineState *pipeline_state) const noexcept;
    descriptor_heap_feature_entry *descriptor_heap_for_cpu_locked(
        D3D12_CPU_DESCRIPTOR_HANDLE handle,
        std::uint32_t &index) noexcept;
    const descriptor_heap_feature_entry *descriptor_heap_for_cpu_locked(
        D3D12_CPU_DESCRIPTOR_HANDLE handle,
        std::uint32_t &index) const noexcept;
    const descriptor_heap_feature_entry *descriptor_heap_for_gpu_locked(
        D3D12_GPU_DESCRIPTOR_HANDLE handle,
        std::uint32_t &index) const noexcept;
    const descriptor_feature_entry *descriptor_feature_for_cpu_locked(
        D3D12_CPU_DESCRIPTOR_HANDLE handle) const noexcept;
    std::uint64_t descriptor_signature_locked(
        D3D12_CPU_DESCRIPTOR_HANDLE handle) const noexcept;
    ID3D12Resource *descriptor_resource_locked(
        D3D12_CPU_DESCRIPTOR_HANDLE handle) const noexcept;
    std::uint8_t descriptor_kind_locked(
        D3D12_CPU_DESCRIPTOR_HANDLE handle) const noexcept;
    void set_descriptor_signature_locked(
        D3D12_CPU_DESCRIPTOR_HANDLE destination,
        std::uint64_t signature,
        ID3D12Resource *resource,
        std::uint8_t view_kind,
        bool source_heap_unknown = false) noexcept;
    std::array<std::uint64_t, 16> descriptor_heap_features_locked(
        UINT count,
        ID3D12DescriptorHeap *const *descriptor_heaps) const noexcept;
    std::array<std::uint64_t, 16> descriptor_table_features_locked(
        UINT root_parameter_index,
        D3D12_GPU_DESCRIPTOR_HANDLE base_descriptor) const noexcept;
    bool write_capture(HRESULT close_result) noexcept;
    bool write_sweep_list(const sweep_list_record &record) noexcept;
    sweep_list_record *current_sweep_list_locked() noexcept;
    const sweep_list_record *current_sweep_list_locked() const noexcept;
    void enqueue_sweep_list_locked(std::unique_ptr<sweep_list_record> record) noexcept;
    void finish_sweep_if_ready_locked() noexcept;
    void sweep_writer_loop() noexcept;
    void fail_recording(discovery_capture_failure failure) noexcept;
    bool ensure_runtime_surface(
        ID3D12Resource *source,
        HANDLE shared_handle,
        Microsoft::WRL::ComPtr<ID3D12Resource> &target,
        D3D12_RESOURCE_DESC &target_desc) noexcept;
    bool copy_runtime_surface(
        ID3D12GraphicsCommandList *command_list,
        ID3D12Resource *destination,
        ID3D12Resource *source,
        D3D12_RESOURCE_STATES source_state) noexcept;
    void reset_runtime_match_locked(bool release_surfaces) noexcept;
    void reset_runtime_occurrence_binding_locked(bool preserve_selection = false) noexcept;
    bool activate_runtime_bundle_candidate_locked(std::size_t index) noexcept;
    void abandon_runtime_match_locked() noexcept;
    void fail_runtime_match_locked() noexcept;
    void record_runtime_transition_lookback_locked(
        ID3D12GraphicsCommandList *command_list,
        ID3D12Resource *resource,
        std::span<const std::uint64_t> values) noexcept;
    bool bind_runtime_a_from_lookback_locked(
        ID3D12GraphicsCommandList *command_list) noexcept;
    bool runtime_required_conditions_pass_locked(
        ID3D12GraphicsCommandList *command_list) noexcept;
    void clear_runtime_lookback_locked(
        ID3D12GraphicsCommandList *command_list = nullptr) noexcept;
    bool runtime_relation_token_matches_locked(
        std::size_t index,
        d3d12_runtime_action_kind kind,
        std::span<const std::uint64_t> values,
        ID3D12Resource *resource,
        d3d12_runtime_preferred_score *preferred_score = nullptr,
        bool *preferred_resource_matches = nullptr,
        bool provisional_binding = false) const noexcept;
    void bind_runtime_relation_role_locked(
        std::size_t index,
        ID3D12Resource *resource) noexcept;
    void clear_runtime_relation_roles_locked() noexcept;
    struct runtime_command_restore_state;
    runtime_command_restore_state *runtime_restore_state_locked(
        ID3D12GraphicsCommandList *command_list,
        bool create) noexcept;
    bool runtime_restore_state_complete_locked(
        ID3D12GraphicsCommandList *command_list) noexcept;
    void restore_runtime_command_state_locked(
        ID3D12GraphicsCommandList *command_list) noexcept;
    void clear_runtime_command_state_locked(
        ID3D12GraphicsCommandList *command_list = nullptr) noexcept;

    struct runtime_transition_lookback_entry
    {
        Microsoft::WRL::ComPtr<ID3D12Resource> resource;
        D3D12_RESOURCE_DESC descriptor = {};
        D3D12_RESOURCE_STATES state_after = D3D12_RESOURCE_STATE_COMMON;
        std::uint64_t sequence = 0;
    };

    struct runtime_transition_lookback_context
    {
        ID3D12GraphicsCommandList *command_list = nullptr;
        std::array<runtime_transition_lookback_entry,
            d3d12_runtime_preset::maximum_lookback_transitions> entries = {};
        std::size_t next_entry = 0;
        std::size_t entry_count = 0;
        std::uint64_t next_sequence = 0;
        std::uint64_t last_used = 0;
    };

    static constexpr std::size_t maximum_runtime_root_parameters = 64;
    static constexpr std::size_t maximum_runtime_root_constants = 64;
    enum class runtime_compute_root_binding_kind : std::uint8_t
    {
        none,
        descriptor_table,
        constants,
        constant_buffer_view,
        shader_resource_view,
        unordered_access_view,
    };
    struct runtime_compute_root_binding
    {
        runtime_compute_root_binding_kind kind = runtime_compute_root_binding_kind::none;
        D3D12_GPU_DESCRIPTOR_HANDLE descriptor_table = {};
        D3D12_GPU_VIRTUAL_ADDRESS view_address = 0;
        std::array<UINT, maximum_runtime_root_constants> constants = {};
        std::uint64_t constant_mask = 0;
    };
    struct runtime_command_restore_state
    {
        ID3D12GraphicsCommandList *command_list = nullptr;
        ID3D12GraphicsCommandList *native_command_list = nullptr;
        std::vector<std::pair<ID3D12Resource *,UINT>> buffer_states;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline_state;
        std::array<Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>, 2> descriptor_heaps = {};
        UINT descriptor_heap_count = 0;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> compute_root_signature;
        std::array<runtime_compute_root_binding, maximum_runtime_root_parameters>
            compute_root_bindings = {};
        bool compute_root_state_restorable = true;
        std::array<D3D12_GPU_DESCRIPTOR_HANDLE,
            maximum_runtime_root_parameters> graphics_descriptor_tables = {};
        std::array<bool, maximum_runtime_root_parameters>
            graphics_descriptor_table_bound = {};
        std::uint64_t last_used = 0;
    };

    mutable std::mutex mutex_;
    std::uint64_t jitter_events_=0, jitter_state_misses_=0, jitter_shader_misses_=0;
    std::uint64_t jitter_shader_identity_locked(ID3D12GraphicsCommandList *&list);
    d3d12_jitter_source runtime_jitter_source_;
    std::atomic_bool jitter_feature_enabled_=false;
    mutable std::mutex descriptor_mutex_;
    std::atomic_bool observation_enabled_ = true;
    // Once claimed, retain contents while command observation is paused.
    std::atomic_bool descriptor_content_enabled_ = true;
    std::atomic<discovery_capture_state> state_ = discovery_capture_state::idle;
    std::atomic<ID3D12GraphicsCommandList *> active_command_list_ = nullptr;
    std::atomic<void *> active_command_list4_ = nullptr;
    ID3D12GraphicsCommandList *closed_command_list_ = nullptr;
    HRESULT close_result_ = S_OK;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> submitted_queue_;
    Microsoft::WRL::ComPtr<ID3D12Fence> completion_fence_;
    UINT64 completion_value_ = 0;
    discovery_capture_label label_ = discovery_capture_label::effect_off;
    discovery_capture_failure failure_ = discovery_capture_failure::none;
    std::uint64_t frame_id_ = 0;
    bool oracle_anchor_ = true;
    std::uint64_t generic_capture_sequence_ = 0;
    bool generic_sweep_active_ = false;
    bool generic_sweep_waiting_for_present_ = false;
    bool generic_sweep_frame_open_ = false;
    std::uint64_t generic_dxgi_present_calls_ = 0;
    std::uint64_t generic_sweep_incomplete_list_skips_ = 0;
    std::uint64_t generic_sweep_id_ = 0;
    std::atomic_bool sweep_batch_mode_ = false;
    bool sweep_collecting_done_ = false;
    std::uint32_t sweep_drain_presents_remaining_ = 0;
    std::uint32_t sweep_recorded_lists_ = 0;
    std::uint32_t sweep_submitted_lists_ = 0;
    std::uint32_t sweep_written_lists_ = 0;
    static constexpr std::size_t maximum_sweep_batch_lists = 3 * 256;
    std::array<std::unique_ptr<sweep_list_record>, maximum_sweep_batch_lists> sweep_active_lists_ = {};
    std::array<std::unique_ptr<sweep_list_record>, maximum_sweep_batch_lists> sweep_closed_lists_ = {};
    std::array<std::unique_ptr<sweep_list_record>, maximum_sweep_batch_lists> sweep_write_queue_ = {};
    std::size_t sweep_write_head_ = 0;
    std::size_t sweep_write_tail_ = 0;
    std::size_t sweep_write_count_ = 0;
    std::mutex sweep_writer_mutex_;
    std::condition_variable sweep_writer_condition_;
    std::thread sweep_writer_thread_;
    bool sweep_writer_stop_ = false;
    std::uint32_t generic_sweep_target_ordinal_ = 0;
    std::uint32_t generic_sweep_seen_resets_ = 0;
    std::uint32_t generic_sweep_repetition_ = 0;
    std::uint32_t generic_sweep_terminal_target_ordinal_ = 0;
    std::uint32_t generic_sweep_terminal_seen_resets_ = 0;
    std::uint32_t captured_sweep_ordinal_ = 0;
    std::uint32_t captured_sweep_repetition_ = 0;
    static constexpr std::uint32_t generic_sweep_repetitions = 3;
    static constexpr std::uint32_t generic_sweep_maximum_command_lists = 256;
    std::array<action, maximum_actions> actions_ = {};
    std::size_t action_count_ = 0;
    std::array<resource_entry, maximum_resources> resources_ = {};
    std::size_t resource_count_ = 0;
    std::array<sweep_resource_entry, maximum_sweep_resources> sweep_resources_ = {};
    std::size_t sweep_resource_count_ = 0;
    std::array<pipeline_entry, maximum_pipelines> pipelines_ = {};
    std::size_t pipeline_count_ = 0;
    std::array<meta_command_entry, maximum_meta_commands> meta_commands_ = {};
    std::size_t meta_command_count_ = 0;
    std::array<root_signature_feature_entry, maximum_root_signature_features> root_signature_features_ = {};
    std::size_t root_signature_feature_count_ = 0;
    std::array<pipeline_feature_entry, maximum_pipeline_features> pipeline_features_ = {};
    std::size_t pipeline_feature_count_ = 0;
    std::array<descriptor_heap_feature_entry, maximum_descriptor_heap_features> descriptor_heap_features_ = {};
    std::size_t descriptor_heap_feature_count_ = 0;
    std::uint64_t bound_heap_device_vtable_matches_ = 0;
    std::uint64_t bound_heap_device_vtable_mismatches_ = 0;
    std::uint64_t observed_srv_create_calls_ = 0;
    std::uint64_t observed_uav_create_calls_ = 0;
    std::uint64_t observed_descriptor_copy_calls_ = 0;
    descriptor_index_table<descriptor_feature_entry> descriptor_features_;
    std::size_t descriptor_feature_count_ = 0;
    std::array<descriptor_probe_entry, maximum_descriptor_probes> descriptor_probes_ = {};
    std::size_t descriptor_probe_count_ = 0;
    bool descriptor_probe_overflow_ = false;
    ID3D12RootSignature *capture_compute_root_signature_ = nullptr;
    ID3D12RootSignature *capture_graphics_root_signature_ = nullptr;
    std::array<wchar_t, 32768> output_directory_ = {};
    d3d12_runtime_preset runtime_preset_;
    d3d12_runtime_preset_bundle runtime_preset_bundle_;
    d3d12_runtime_bundle_selector runtime_bundle_selector_;
    runtime_cluster_matcher runtime_matcher_;
    d3d12_runtime_preset_failure runtime_preset_failure_ = d3d12_runtime_preset_failure::none;
    d3d12_runtime_bundle_failure runtime_bundle_failure_ =
        d3d12_runtime_bundle_failure::none;
    std::size_t runtime_selected_bundle_candidate_ =
        d3d12_runtime_bundle_selector::no_candidate;
    std::array<std::uint32_t,
        d3d12_runtime_preset_bundle::maximum_candidates> runtime_candidate_observed_scores_ = {};
    std::array<bool,
        d3d12_runtime_preset_bundle::maximum_candidates> runtime_candidate_previewable_ = {};
    std::atomic<d3d12_runtime_match_state> runtime_state_ = d3d12_runtime_match_state::disabled;
    std::atomic<ID3D12GraphicsCommandList *> runtime_command_list_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D12Resource> runtime_a_source_;
    Microsoft::WRL::ComPtr<ID3D12Resource> runtime_b_source_;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, 16> runtime_relation_resources_ = {};
    static constexpr std::size_t maximum_deferred_relation_candidates = 64;
    runtime_relation_candidates<ID3D12Resource *,
        Microsoft::WRL::ComPtr<ID3D12Resource>, maximum_deferred_relation_candidates>
        runtime_deferred_relation_candidates_;
    std::size_t runtime_deferred_relation_source_token_ = d3d12_runtime_preset::maximum_actions;
    std::size_t runtime_deferred_relation_next_token_ = d3d12_runtime_preset::maximum_actions;
    std::uint8_t runtime_deferred_relation_role_ = d3d12_runtime_token::no_resource_role;
    Microsoft::WRL::ComPtr<ID3D12Resource> runtime_cluster_a_source_snapshot_;
    Microsoft::WRL::ComPtr<ID3D12Resource> runtime_cluster_b_source_snapshot_;
    std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, 16>
        runtime_cluster_relation_resources_snapshot_ = {};
    runtime_occurrence_probe runtime_cluster_probe_snapshot_;
    D3D12_RESOURCE_STATES runtime_a_source_state_ = D3D12_RESOURCE_STATE_COMMON;
    D3D12_RESOURCE_STATES runtime_b_source_state_ = D3D12_RESOURCE_STATE_COMMON;
    D3D12_RESOURCE_STATES runtime_cluster_a_source_state_snapshot_ =
        D3D12_RESOURCE_STATE_COMMON;
    D3D12_RESOURCE_STATES runtime_cluster_b_source_state_snapshot_ =
        D3D12_RESOURCE_STATE_COMMON;
    std::uint64_t runtime_lookback_bind_failures_ = 0;
    std::uint64_t runtime_superior_candidate_starts_ = 0;
    std::uint64_t runtime_required_condition_failures_ = 0;
    std::uint64_t runtime_condition_output_width_ = 0;
    std::uint64_t runtime_condition_output_height_ = 0;
    std::uint64_t runtime_condition_upstream_width_ = 0;
    std::uint64_t runtime_condition_upstream_height_ = 0;
    std::uint64_t runtime_candidate_lookback_sequence_ = 0;
    std::uint64_t runtime_foreign_command_list_actions_ = 0;
    std::uint64_t runtime_foreign_command_list_candidate_starts_ = 0;
    std::uint64_t runtime_transient_recoveries_ = 0;
    std::uint64_t runtime_occurrence_selections_ = 0;
    std::uint64_t runtime_occurrence_close_resets_ = 0;
    std::uint64_t runtime_occurrence_reset_short_lists_ = 0;
    std::uint64_t runtime_occurrence_reset_full_lists_ = 0;
    std::uint64_t runtime_occurrence_selected_starts_ = 0;
    std::uint64_t runtime_occurrence_selected_lookback_failures_ = 0;
    std::uint64_t runtime_occurrence_selected_rejections_ = 0;
    std::uint64_t runtime_occurrence_live_score_rejections_ = 0;
    std::uint32_t runtime_occurrence_last_live_score_ = 0;
    std::uint64_t runtime_occurrence_selected_completions_ = 0;
    std::uint32_t runtime_occurrence_last_selected_rejected_token_ = 0;
    d3d12_runtime_action_kind runtime_occurrence_last_selected_rejected_kind_ =
        d3d12_runtime_action_kind::other;
    bool runtime_occurrence_last_selected_rejected_same_a_ = false;
    std::array<std::uint32_t, 3> runtime_occurrence_last_selected_rejected_dispatch_ = {};
    std::uintptr_t runtime_occurrence_last_selected_rejected_pipeline_ = 0;
    std::array<std::uint32_t, 3> runtime_occurrence_last_matched_dispatch_ = {};
    std::uintptr_t runtime_occurrence_last_matched_pipeline_ = 0;
    mutable std::uint64_t runtime_barrier_sibling_skips_ = 0;
    std::uint64_t runtime_interleaved_dispatch_skips_ = 0;
    std::uint64_t runtime_uav_relation_bindings_ = 0;
    std::uint64_t runtime_uav_relation_missing_ = 0;
    d3d12_runtime_preferred_score runtime_provisional_anchor_score_ = {};
    std::array<std::uint64_t, 14> runtime_relation_probe_ = {};
    d3d12_input_origins<Microsoft::WRL::ComPtr<ID3D12Resource>> runtime_input_origins_;
    std::uint64_t runtime_after_call_barrier_batches_ = 0;
    std::uint32_t runtime_last_after_call_barrier_count_ = 0;
    std::uint32_t runtime_last_after_call_barrier_index_ = 0;
    std::uint32_t runtime_callback_state_failure_mask_ = 0;
    struct pending_barrier_batch_probe
    {
        ID3D12GraphicsCommandList *command_list = nullptr;
        d3d12_runtime_barrier_batch_probe value = {};
    };
    pending_barrier_batch_probe runtime_pending_barrier_batch_probe_ = {};
    d3d12_runtime_barrier_batch_probe runtime_callback_failure_barrier_batch_probe_ = {};
    std::uint64_t runtime_observed_resets_ = 0;
    std::uint64_t runtime_observed_clear_states_ = 0;
    std::uint64_t runtime_observed_actions_ = 0;
    std::uint64_t runtime_observed_clear_uav_float_ = 0;
    std::uint64_t runtime_first_kind_observations_ = 0;
    std::uint64_t runtime_first_token_rejections_ = 0;
    std::uint64_t runtime_last_first_token_values_hash_ = 0;
    std::uint64_t runtime_first_near_observations_ = 0;
    std::array<std::uint64_t, 11> runtime_last_first_near_values_ = {};
    d3d12_runtime_action_kind runtime_last_rejected_kind_ = d3d12_runtime_action_kind::other;
    std::uint32_t runtime_last_rejected_value_count_ = 0;
    std::array<std::uint64_t, 16> runtime_last_rejected_values_ = {};
    d3d12_runtime_capture_failure_stage runtime_capture_failure_stage_ =
        d3d12_runtime_capture_failure_stage::none;
    HRESULT runtime_capture_failure_hresult_ = S_OK;
    std::uint32_t runtime_capture_failure_action_ = 0;
    D3D12_RESOURCE_DESC runtime_capture_failure_desc_ = {};
    D3D12_RESOURCE_DESC runtime_capture_failure_target_desc_ = {};
    std::uint64_t runtime_probe_complete_matches_ = 0;
    std::uint64_t runtime_probe_a_width_ = 0;
    std::uint32_t runtime_probe_a_height_ = 0;
    std::uint32_t runtime_probe_a_format_ = 0;
    D3D12_RESOURCE_STATES runtime_probe_a_initial_state_ = D3D12_RESOURCE_STATE_COMMON;
    D3D12_RESOURCE_STATES runtime_probe_a_final_state_ = D3D12_RESOURCE_STATE_COMMON;
    std::uint32_t runtime_probe_a_transition_count_ = 0;
    std::uint32_t runtime_probe_a_action_reference_count_ = 0;
    runtime_occurrence_resolver runtime_occurrences_;
    runtime_occurrence_probe runtime_occurrence_pending_probe_ = {};
    bool runtime_occurrence_pending_probe_active_ = false;
    std::uint32_t runtime_occurrence_current_ordinal_ = UINT32_MAX;
    std::atomic<ID3D12GraphicsCommandList *> runtime_occurrence_command_list_ = nullptr;
    static constexpr std::size_t runtime_lookback_context_capacity = 8;
    std::array<runtime_transition_lookback_context, runtime_lookback_context_capacity>
        runtime_transition_lookback_ = {};
    std::uint64_t runtime_lookback_generation_ = 0;
    static constexpr std::size_t runtime_command_state_capacity = 16;
    std::array<runtime_command_restore_state, runtime_command_state_capacity>
        runtime_command_states_ = {};
    std::uint64_t runtime_command_state_generation_ = 0;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> runtime_submitted_queue_;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> runtime_last_matched_queue_;
    std::array<ID3D12CommandList *, 16> runtime_closed_composition_lists_ = {};
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> latest_direct_queue_;
    Microsoft::WRL::ComPtr<ID3D12Fence> runtime_completion_fence_;
    UINT64 runtime_completion_value_ = 0;
    Microsoft::WRL::ComPtr<ID3D12Device> runtime_device_;
    // A is captured at its native effect-input dimensions. The separate A
    // output is normalized to the canonical B/audience surface dimensions.
    Microsoft::WRL::ComPtr<ID3D12Resource> runtime_a_resource_;
    Microsoft::WRL::ComPtr<ID3D12Resource> runtime_a_output_resource_;
    Microsoft::WRL::ComPtr<ID3D12Resource> runtime_b_resource_;
    d3d12_boundary_compositor runtime_compositor_;
    std::atomic<display_mode> runtime_composition_mode_ = display_mode::full_b;
    std::atomic<float> runtime_wipe_position_ = 0.5F;
    std::atomic<float> runtime_crop_position_ = 0.5F;
    std::atomic_bool runtime_show_divider_ = true;
    std::atomic_bool runtime_writeback_enabled_ = true;
    std::atomic_bool runtime_jitter_automatic_ = true;
    std::atomic_bool runtime_jitter_enabled_ = true;
    std::atomic_bool runtime_jitter_flip_x_ = false;
    std::atomic_bool runtime_jitter_flip_y_ = false;
    HANDLE runtime_a_shared_handle_ = nullptr;
    HANDLE runtime_b_shared_handle_ = nullptr;
    D3D12_RESOURCE_DESC runtime_a_surface_desc_ = {};
    D3D12_RESOURCE_DESC runtime_a_output_surface_desc_ = {};
    D3D12_RESOURCE_DESC runtime_b_surface_desc_ = {};
    std::uint64_t runtime_surface_generation_ = 0;
    std::uint32_t runtime_present_width_ = 0;
    std::uint32_t runtime_present_height_ = 0;
    std::uint64_t runtime_completed_pairs_ = 0;
    std::uint64_t runtime_last_acquired_pair_ = 0;
    d3d12_runtime_composition_snapshot runtime_pending_composition_ = {};
    d3d12_runtime_composition_snapshot runtime_completed_composition_ = {};
    void **hooked_vtable_ = nullptr;
    void **hooked_device_vtable_ = nullptr;
    void **hooked_vtable4_ = nullptr;
    void **hooked_queue_vtable_ = nullptr;
    void **hooked_swap_chain_vtable_ = nullptr;
    present_callback present_callback_ = nullptr;
    void *present_callback_context_ = nullptr;
};
}
