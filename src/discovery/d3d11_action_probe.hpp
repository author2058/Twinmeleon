#pragma once

#include "d3d11_runtime_preset.hpp"
#include "effect_capture_state.hpp"
#include "runtime_cluster_matcher.hpp"
#include "runtime_candidate_competition.hpp"
#include "runtime_occurrence_resolver.hpp"

#include <Windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string_view>
#include <vector>

namespace twinmeleon
{
enum class d3d11_probe_label : std::uint8_t
{
    effect_off,
    effect_on,
    troubleshoot,
};

using d3d11_probe_state = effect_capture_state;

struct d3d11_probe_status
{
    bool installed = false;
    d3d11_probe_state state = d3d11_probe_state::idle;
    d3d11_probe_label label = d3d11_probe_label::effect_off;
    std::uint64_t frame_id = 0;
    std::size_t action_count = 0;
    std::size_t decision_count = 0;
    bool overflowed = false;
    bool coverage_incomplete = false;
    std::uint64_t observer_events_dropped = 0;
    std::uint64_t sweep_id = 0;
    std::uint32_t sweep_frame = 0;
    std::uint32_t sweep_frames_completed = 0;
    std::uint32_t sweep_frames_total = 0;
};

struct d3d11_probe_health
{
    bool installed = false;
    bool same_context = false;
    bool same_vtable = false;
    bool hooks_intact = false;
    bool suppressed_on_caller_thread = false;
    std::uintptr_t probe_context = 0;
    std::uintptr_t present_context = 0;
    std::uintptr_t probe_vtable = 0;
    std::uintptr_t present_vtable = 0;
    std::uint64_t hook_entries = 0;
    std::uint64_t hook_accepted = 0;
    std::uint64_t hook_context_rejected = 0;
    std::uint64_t hook_suppressed = 0;
    std::uint64_t capture_hook_entries = 0;
    std::uint64_t capture_hook_accepted = 0;
    std::uint64_t capture_hook_rejected = 0;
    std::uint64_t capture_hook_suppressed = 0;
};

// Read-only metadata for the opt-in native-source diagnostic. These addresses
// describe observation hooks, not TWAB resources or effect-boundary rules.
struct d3d11_native_hook_slot
{
    std::uint32_t index = 0;
    std::uintptr_t address = 0;
    std::uintptr_t current = 0;
    std::uintptr_t expected = 0;
    std::uintptr_t original = 0;
    bool operator==(const d3d11_native_hook_slot &) const = default;
};

enum class d3d11_runtime_match_state : std::uint8_t
{
    disabled,
    seeking,
    matching,
};

struct d3d11_runtime_match_status
{
    d3d11_runtime_match_state state = d3d11_runtime_match_state::disabled;
    std::uint64_t first_kind_observations = 0;
    std::uint64_t first_value_rejections = 0;
    std::uint64_t first_relation_rejections = 0;
    std::array<std::uint64_t, 7> last_first_values = {};
    std::size_t last_first_value_count = 0;
    bool last_first_resource_described = false;
    std::uint64_t candidate_starts = 0;
    std::uint64_t candidate_rejections = 0;
    std::uint64_t provisional_replacements = 0;
    std::uint64_t cluster_binding_replacements = 0;
    std::uint64_t complete_matches = 0;
    // Last successful GPU pair, not the resolver's discovery-time metadata.
    std::array<std::uint32_t, 6> last_pair = {}; // A w,h,format; B w,h,format
    std::uint64_t probe_complete_matches = 0;
    std::uint64_t occurrence_selections = 0;
    std::uint64_t occurrence_resets = 0;
    runtime_occurrence_snapshot occurrences;
    std::size_t last_rejected_action = 0;
    std::size_t last_frame_next_token = 0;
    std::size_t last_frame_max_next_token = 0;
};

struct d3d11_runtime_pair_candidate
{
    ID3D11DeviceContext *context = nullptr;
    ID3D11ShaderResourceView *a = nullptr;
    ID3D11ShaderResourceView *b = nullptr;
    ID3D11Resource *b_resource = nullptr;
    std::uint32_t a_width = 0;
    std::uint32_t a_height = 0;
    DXGI_FORMAT a_format = DXGI_FORMAT_UNKNOWN;
    std::uint32_t b_width = 0;
    std::uint32_t b_height = 0;
    DXGI_FORMAT b_format = DXGI_FORMAT_UNKNOWN;
};

using d3d11_runtime_pair_callback = bool (*)(
    void *context,
    const d3d11_runtime_pair_candidate &candidate) noexcept;

enum class d3d11_a_checkpoint { input_bound, image_captured };

class d3d11_action_probe
{
public:
    struct runtime_callback_dispatch
    {
        d3d11_runtime_pair_callback callback = nullptr;
        void *context = nullptr;
        d3d11_runtime_pair_candidate candidate = {};
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> a_view;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> b_view;
        Microsoft::WRL::ComPtr<ID3D11Resource> b_resource;
        d3d11_action_probe *owner = nullptr;
        std::uint64_t troubleshoot_sequence = 0;
    };

    d3d11_action_probe();
    ~d3d11_action_probe();

    d3d11_action_probe(const d3d11_action_probe &) = delete;
    d3d11_action_probe &operator=(const d3d11_action_probe &) = delete;

    void set_output_directory(const wchar_t *directory) noexcept;
    void set_external_event_drop_counter(
        const std::atomic<std::uint64_t> *counter) noexcept;
    void set_runtime_pair_callback(
        d3d11_runtime_pair_callback callback,
        void *context) noexcept;
    // The resource bind and actual image copy are distinct checkpoints: a
    // ClearState event can expose the latter only after constants are cleared.
    void set_runtime_a_callback(void (*callback)(void *, ID3D11DeviceContext *, d3d11_a_checkpoint) noexcept,
        void *owner) noexcept;
    d3d11_runtime_preset_load_result load_runtime_preset(
        const wchar_t *path,
        const runtime_preset_environment *environment = nullptr) noexcept;
    d3d11_runtime_preset_load_result load_runtime_preset_content(
        std::string_view content,
        const runtime_preset_environment *environment = nullptr) noexcept;
    d3d11_runtime_match_status runtime_status() const noexcept;
    bool select_runtime_occurrence(std::uint32_t index) noexcept;
    bool install(ID3D11DeviceContext *context) noexcept;
    bool install_native_diagnostic(ID3D11DeviceContext *context, std::string &error);
    bool refresh_native_diagnostic(std::string &error);
    bool attach_event_source(ID3D11DeviceContext *context) noexcept;
    bool request_capture(d3d11_probe_label label,
        std::uint64_t sweep_id = 0, std::uint32_t sweep_frame = 0) noexcept;
    void observe_present_before(std::uint64_t frame_id, ID3D11DeviceContext *present_context,
        ID3D11Texture2D *back_buffer) noexcept;
    d3d11_probe_status status() const noexcept;
    d3d11_probe_health health(ID3D11DeviceContext *present_context) const noexcept;
    std::array<d3d11_native_hook_slot, 9> native_hook_slots(
        ID3D11DeviceContext *context) const noexcept;

    bool is_recording(ID3D11DeviceContext *context) const noexcept;
    bool observes(ID3D11DeviceContext *context) const noexcept;
    void record_draw_indexed(UINT index_count, UINT start_index, INT base_vertex) noexcept;
    void record_draw(UINT vertex_count, UINT start_vertex) noexcept;
    void record_draw_indexed_instanced(
        UINT index_count_per_instance,
        UINT instance_count,
        UINT start_index,
        INT base_vertex,
        UINT start_instance) noexcept;
    void record_draw_instanced(
        UINT vertex_count_per_instance,
        UINT instance_count,
        UINT start_vertex,
        UINT start_instance) noexcept;
    void record_draw_auto_or_zero() noexcept;
    void record_draw_indexed_instanced_indirect(ID3D11Buffer *arguments, UINT offset) noexcept;
    void record_draw_instanced_indirect(ID3D11Buffer *arguments, UINT offset) noexcept;
    void record_dispatch(UINT x, UINT y, UINT z) noexcept;
    void record_dispatch_indirect(ID3D11Buffer *arguments, UINT offset) noexcept;
    void record_copy_subresource_region(
        ID3D11Resource *destination,
        UINT destination_subresource,
        UINT destination_x,
        UINT destination_y,
        UINT destination_z,
        ID3D11Resource *source,
        UINT source_subresource,
        const D3D11_BOX *source_box) noexcept;
    void record_copy_resource(ID3D11Resource *destination, ID3D11Resource *source) noexcept;
    void record_copy_buffer_region(ID3D11Resource *destination, std::uint64_t destination_offset,
        ID3D11Resource *source, std::uint64_t source_offset, std::uint64_t size) noexcept;
    void record_update_subresource(
        ID3D11Resource *destination,
        UINT destination_subresource,
        const D3D11_BOX *destination_box,
        UINT source_row_pitch,
        UINT source_depth_pitch) noexcept;
    void record_update_buffer_region(ID3D11Resource *destination,
        std::uint64_t offset, std::uint64_t size) noexcept;
    void record_copy_structure_count(
        ID3D11Buffer *destination,
        UINT destination_offset,
        ID3D11UnorderedAccessView *source) noexcept;
    void record_clear_uav_uint(ID3D11UnorderedAccessView *view, const UINT values[4]) noexcept;
    void record_clear_uav_float(ID3D11UnorderedAccessView *view, const FLOAT values[4]) noexcept;
    void record_clear_rtv(ID3D11RenderTargetView *view, const FLOAT values[4]) noexcept;
    void record_clear_dsv(ID3D11DepthStencilView *view,
        const FLOAT *depth, const UINT8 *stencil) noexcept;
    void record_generate_mips(ID3D11ShaderResourceView *view) noexcept;
    void record_resource_destroyed(ID3D11Resource *resource) noexcept;
    void record_resource_mapped(ID3D11Resource *resource,
        UINT subresource, bool writable) noexcept;
    void record_resource_unmapped(ID3D11Resource *resource,
        UINT subresource) noexcept;
    void record_resolve_subresource(
        ID3D11Resource *destination,
        UINT destination_subresource,
        ID3D11Resource *source,
        UINT source_subresource,
        std::uint64_t format) noexcept;
    void record_execute_command_list(ID3D11CommandList *command_list, BOOL restore_state) noexcept;
    runtime_callback_dispatch record_cs_set_shader_resources(
        UINT start_slot,
        UINT count,
        ID3D11ShaderResourceView *const *views) noexcept;
    runtime_callback_dispatch record_cs_set_unordered_access_views(
        UINT start_slot,
        UINT count,
        ID3D11UnorderedAccessView *const *views,
        const UINT *initial_counts) noexcept;
    runtime_callback_dispatch record_cs_set_shader(
        ID3D11ComputeShader *shader, UINT class_instance_count) noexcept;
    runtime_callback_dispatch record_ps_set_shader(ID3D11PixelShader *shader) noexcept;
    void record_graphics_shader_stage(std::uint32_t stage,
        ID3D11DeviceChild *shader) noexcept;
    void record_graphics_stage_shader_resources(std::uint32_t stage,
        UINT start_slot, UINT count,
        ID3D11ShaderResourceView *const *views) noexcept;
    void record_shader_stage_constant_buffers(std::uint32_t stage,
        UINT start_slot, UINT count, ID3D11Buffer *const *buffers) noexcept;
    void record_stream_output_buffers(UINT count, ID3D11Buffer *const *buffers) noexcept;
    runtime_callback_dispatch record_cs_set_constant_buffers(
        UINT start_slot,
        UINT count,
        ID3D11Buffer *const *buffers) noexcept;
    runtime_callback_dispatch record_ps_set_shader_resources(
        UINT start_slot,
        UINT count,
        ID3D11ShaderResourceView *const *views) noexcept;
    runtime_callback_dispatch record_om_set_render_targets(
        UINT render_target_count,
        ID3D11RenderTargetView *const *render_targets,
        ID3D11DepthStencilView *depth_stencil) noexcept;
    void record_om_set_unordered_access_views(
        UINT start_slot, UINT count,
        ID3D11UnorderedAccessView *const *views) noexcept;
    void finish_runtime_action_after(runtime_callback_dispatch &dispatch) noexcept;
    void record_om_set_render_targets_and_uavs(
        UINT render_target_count,
        ID3D11RenderTargetView *const *render_targets,
        ID3D11DepthStencilView *depth_stencil,
        UINT uav_start_slot,
        UINT uav_count,
        ID3D11UnorderedAccessView *const *uavs,
        const UINT *initial_counts) noexcept;

private:
    enum class action_kind : std::uint8_t
    {
        resource_definition,
        initial_binding_snapshot,
        draw_indexed,
        draw,
        draw_indexed_instanced,
        draw_instanced,
        draw_auto_or_zero,
        draw_indexed_instanced_indirect,
        draw_instanced_indirect,
        dispatch,
        dispatch_indirect,
        copy_subresource_region,
        copy_resource,
        copy_buffer_region,
        update_subresource,
        update_buffer_region,
        copy_structure_count,
        clear_uav_uint,
        clear_uav_float,
        clear_rtv,
        clear_dsv,
        generate_mips,
        resource_destroy,
        mapped_write,
        resolve_subresource,
        execute_command_list,
        cs_set_shader_resources,
        cs_set_unordered_access_views,
        cs_set_shader,
        cs_set_constant_buffers,
        ps_set_shader_resources,
        ps_set_shader,
        graphics_shader_stage,
        graphics_shader_stage_resources,
        shader_stage_constant_buffers,
        stream_output_buffers,
        ia_vertex_buffers,
        ia_index_buffer,
        sampler_bindings,
        graphics_fixed_state,
        om_set_render_targets,
        om_set_unordered_access_views,
        om_set_render_targets_and_uavs,
        present_target,
    };

    struct action
    {
        action_kind kind = action_kind::dispatch;
        std::uint8_t value_count = 0;
        std::array<std::uint64_t, 32> values = {};
    };

    struct resource_entry
    {
        ID3D11Resource *resource = nullptr;
        std::uint32_t id = 0;
    };

    struct object_entry
    {
        const void *object = nullptr;
        std::uint32_t id = 0;
    };

    struct mapped_entry
    {
        ID3D11Resource *resource = nullptr;
        UINT subresource = 0;
        bool writable = false;
    };

    enum class troubleshoot_outcome : std::uint8_t
    {
        seeking_miss,
        candidate_started,
        candidate_start_failed,
        token_advanced,
        cluster_completed,
        cluster_search_miss,
        cluster_attempt_rejected,
        cluster_attempt_restarted,
        candidate_completed,
        candidate_rejected,
        candidate_restarted,
        candidate_restart_failed,
        bind_failed,
        capture_failed,
        invalid_configuration,
    };

    struct troubleshoot_decision
    {
        std::uint64_t sequence = 0;
        std::size_t source_action_index = 0;
        d3d11_runtime_action_kind kind = d3d11_runtime_action_kind::cs_shader_resource;
        std::array<std::uint64_t, 8> values = {};
        std::size_t value_count = 0;
        d3d11_runtime_match_state state_before = d3d11_runtime_match_state::disabled;
        d3d11_runtime_match_state state_after = d3d11_runtime_match_state::disabled;
        std::size_t expected_token_before = 0;
        std::size_t expected_token_after = 0;
        bool expected_values_match = false;
        bool expected_relation_match = false;
        bool first_values_match = false;
        bool first_relation_match = false;
        bool expected_is_cluster_start = false;
        troubleshoot_outcome outcome = troubleshoot_outcome::seeking_miss;
        std::uint64_t starts_after = 0;
        std::uint64_t rejections_after = 0;
        std::uint64_t complete_after = 0;
        bool callback_invoked = false;
        bool callback_succeeded = false;
    };

    static const char *action_name(action_kind kind) noexcept;
    static const char *runtime_action_name(d3d11_runtime_action_kind kind) noexcept;
    static const char *troubleshoot_outcome_name(troubleshoot_outcome outcome) noexcept;
    void append_locked(action_kind kind, const std::uint64_t *values, std::size_t value_count) noexcept;
    void snapshot_initial_bindings_locked() noexcept;
    std::uint32_t resource_id_locked(ID3D11Resource *resource) noexcept;
    std::uint32_t object_id_locked(const void *object) noexcept;
    std::uint32_t srv_resource_id_locked(ID3D11ShaderResourceView *view, std::uint64_t &view_hash) noexcept;
    std::uint32_t uav_resource_id_locked(ID3D11UnorderedAccessView *view, std::uint64_t &view_hash) noexcept;
    std::uint32_t rtv_resource_id_locked(ID3D11RenderTargetView *view, std::uint64_t &view_hash) noexcept;
    std::uint32_t dsv_resource_id_locked(ID3D11DepthStencilView *view, std::uint64_t &view_hash) noexcept;
    bool write_capture_locked() noexcept;
    void reset_capture_locked(d3d11_probe_label label) noexcept;
    d3d11_probe_health health_locked(ID3D11DeviceContext *present_context) const noexcept;
    void reset_runtime_candidate_locked() noexcept;
    void activate_runtime_preset_locked(d3d11_runtime_preset &&preset) noexcept;
    bool describe_srv_texture(
        ID3D11ShaderResourceView *view,
        Microsoft::WRL::ComPtr<ID3D11Texture2D> &texture,
        D3D11_TEXTURE2D_DESC &desc) const noexcept;
    bool describe_uav_texture(
        ID3D11UnorderedAccessView *view,
        Microsoft::WRL::ComPtr<ID3D11Texture2D> &texture,
        D3D11_TEXTURE2D_DESC &desc) const noexcept;
    bool describe_rtv_texture(
        ID3D11RenderTargetView *view,
        Microsoft::WRL::ComPtr<ID3D11Texture2D> &texture,
        D3D11_TEXTURE2D_DESC &desc) const noexcept;
    bool snapshot_runtime_a_locked() noexcept;
    bool runtime_relation_matches_locked(
        d3d11_runtime_resource_relation relation,
        const D3D11_TEXTURE2D_DESC *resource_desc) const noexcept;
    runtime_callback_dispatch observe_runtime_action_locked(
        d3d11_runtime_action_kind kind,
        const std::uint64_t *values,
        std::size_t value_count,
        ID3D11ShaderResourceView *srv,
        ID3D11Resource *resource,
        const D3D11_TEXTURE2D_DESC *resource_desc) noexcept;
    static void dispatch_runtime_callback(runtime_callback_dispatch &dispatch) noexcept;
    void record_runtime_callback_result(std::uint64_t sequence, bool succeeded,
        const d3d11_runtime_pair_candidate &pair) noexcept;

    static constexpr std::size_t maximum_actions = 65536;
    static constexpr std::size_t maximum_resources = 8192;
    static constexpr std::size_t maximum_objects = 4096;
    static constexpr std::size_t maximum_troubleshoot_decisions = 65536;

    mutable std::mutex mutex_;
    std::array<wchar_t, 32768> output_directory_ = {};
    ID3D11DeviceContext *context_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    void **hooked_vtable_ = nullptr;
    bool event_source_attached_ = false;
    bool native_function_source_ = false;
    d3d11_probe_state state_ = d3d11_probe_state::idle;
    d3d11_probe_label label_ = d3d11_probe_label::effect_off;
    std::uint64_t frame_id_ = 0;
    bool overflowed_ = false;
    bool coverage_incomplete_ = false;
    const std::atomic<std::uint64_t> *external_event_drop_counter_ = nullptr;
    std::uint64_t external_event_drops_at_start_ = 0;
    std::uint64_t observer_events_dropped_ = 0;
    std::uint64_t sweep_id_ = 0;
    std::uint32_t sweep_frame_ = 0;
    std::vector<action> actions_;
    std::vector<resource_entry> resources_;
    std::vector<object_entry> objects_;
    std::vector<mapped_entry> mapped_;
    std::vector<troubleshoot_decision> troubleshoot_decisions_;
    std::uint64_t troubleshoot_sequence_ = 0;
    d3d11_probe_health troubleshoot_health_start_ = {};
    d3d11_probe_health troubleshoot_health_end_ = {};
    d3d11_runtime_preset runtime_preset_;
    runtime_cluster_matcher runtime_matcher_;
    runtime_occurrence_resolver runtime_occurrences_;
    runtime_occurrence_probe runtime_occurrence_pending_;
    runtime_occurrence_probe runtime_cluster_probe_snapshot_;
    runtime_candidate_score runtime_first_preferred_score_;
    std::uint64_t runtime_completed_pairs_ = 0;
    std::array<std::uint32_t, 6> runtime_last_pair_ = {};
    std::uint64_t runtime_occurrence_selections_ = 0;
    std::uint64_t runtime_occurrence_resets_ = 0;
    d3d11_runtime_pair_callback runtime_callback_ = nullptr;
    void *runtime_callback_context_ = nullptr;
    void (*runtime_a_callback_)(void *, ID3D11DeviceContext *, d3d11_a_checkpoint) noexcept = nullptr;
    void *runtime_a_callback_owner_ = nullptr;
    d3d11_runtime_match_state runtime_state_ = d3d11_runtime_match_state::disabled;
    std::uint64_t runtime_first_kind_observations_ = 0;
    std::uint64_t runtime_first_value_rejections_ = 0;
    std::uint64_t runtime_first_relation_rejections_ = 0;
    std::uint64_t runtime_provisional_replacements_ = 0;
    std::size_t runtime_frame_max_next_token_ = 0;
    std::size_t runtime_last_frame_next_token_ = 0;
    std::size_t runtime_last_frame_max_next_token_ = 0;
    std::array<std::uint64_t, 7> runtime_last_first_values_ = {};
    std::size_t runtime_last_first_value_count_ = 0;
    bool runtime_last_first_resource_described_ = false;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> runtime_a_source_;
    Microsoft::WRL::ComPtr<ID3D11Resource> runtime_candidate_first_resource_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> runtime_cluster_a_source_snapshot_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> runtime_a_texture_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> runtime_a_view_;
    D3D11_TEXTURE2D_DESC runtime_a_desc_ = {};
    D3D11_TEXTURE2D_DESC runtime_output_desc_ = {};
    D3D11_TEXTURE2D_DESC runtime_cluster_a_desc_snapshot_ = {};
    D3D11_TEXTURE2D_DESC runtime_cluster_output_desc_snapshot_ = {};
};
} // namespace twinmeleon
