#include "d3d12_action_recorder_internal.hpp"
#include "d3d12_action_hook_state.hpp"
#include "d3d12_downstream_replay.hpp"
#include "../diagnostics/logging.hpp"

#include <algorithm>
#include <cstring>
#include <memory>
#include <new>

namespace twinmeleon
{
namespace
{
bool runtime_surface_contract(
    const d3d12_runtime_preset &preset,
    std::uint32_t &width,
    std::uint32_t &height,
    DXGI_FORMAT &format,
    std::uint32_t present_width = 0,
    std::uint32_t present_height = 0) noexcept
{
    const d3d12_runtime_token *output = preset.token(preset.capture_b_resource_index());
    if (output == nullptr ||
        (output->kind != d3d12_runtime_action_kind::transition_barrier &&
            output->kind != d3d12_runtime_action_kind::uav_barrier) ||
        output->value_count < 7 || output->values[0] != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        output->values[1] == 0 || output->values[1] > UINT32_MAX ||
        output->values[2] == 0 || output->values[2] > UINT32_MAX)
    {
        return false;
    }
    width = static_cast<std::uint32_t>(output->values[1]);
    height = static_cast<std::uint32_t>(output->values[2]);
    if (preset.surface_follows_present())
    {
        if (present_width == 0 || present_height == 0)
            return false;
        width = present_width;
        height = present_height;
    }
    format = static_cast<DXGI_FORMAT>(output->values[5]);
    return format != DXGI_FORMAT_UNKNOWN;
}

template <std::size_t Size>
void copy_runtime_text(std::array<char, Size> &destination, const std::string &source) noexcept
{
    static_assert(Size > 0);
    const std::size_t count = std::min(source.size(), Size - 1);
    if (count != 0)
        std::memcpy(destination.data(), source.data(), count);
    destination[count] = '\0';
}} // namespace

bool d3d12_generic_observer_probe_active_on_this_thread() noexcept
{
    return generic_observer_probe_active;
}

d3d12_action_recorder::~d3d12_action_recorder()
{
    {
        std::scoped_lock lock(sweep_writer_mutex_);
        sweep_writer_stop_ = true;
    }
    sweep_writer_condition_.notify_one();
    if (sweep_writer_thread_.joinable())
        sweep_writer_thread_.join();
    reset();
    d3d12_action_recorder *expected = this;
    active_recorder.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
}

bool d3d12_action_recorder::require_descriptor_observation() noexcept
{
    if(descriptor_content_enabled_.load(std::memory_order_acquire))return true;
    if(!downstream_replay::enabled()) {
        // Same contract as selecting the pipeline source after a normal startup
        // without replay: observe subsequent writes. The disabled catalog is
        // empty; never hand off stale G3 contents after an unobserved interval.
        descriptor_content_enabled_.store(true,std::memory_order_release);
        logging::Checkpoint(logging::Level::info,
            "{\"event\":\"descriptor_content_observation_started\",\"mode\":\"on_demand\",\"historical_contents\":false}");
        return true;
    }
    return downstream_replay::handoff_descriptor_contents(
        [](void* context,SIZE_T address,UINT kind,ID3D12Resource* resource,UINT64 signature) {
            auto& recorder=*static_cast<d3d12_action_recorder*>(context);
            std::scoped_lock lock(recorder.descriptor_mutex_);
            recorder.set_descriptor_signature_locked({address},signature,resource,static_cast<std::uint8_t>(kind));
        },this,descriptor_content_enabled_);
}

bool d3d12_action_recorder::set_observation_enabled(bool enabled) noexcept
{
    if (!enabled)
    {
        // Keep the hook owner and all GPU resources alive while pausing. Command
        // lists recorded before this UI action may still reference the shared
        // surfaces and compositor descriptors. Releasing them here caused a
        // D3D12 GPU watchdog reset when the master switch was turned off.
        observation_enabled_.store(false, std::memory_order_release);
        std::scoped_lock lock(mutex_);
        reset_runtime_match_locked(false);
        runtime_state_.store(d3d12_runtime_match_state::disabled, std::memory_order_release);
        active_command_list_.store(nullptr, std::memory_order_release);
        active_command_list4_.store(nullptr, std::memory_order_release);
        generic_sweep_active_ = false;
        sweep_batch_mode_ = false;
        sweep_collecting_done_ = false;
        generic_sweep_waiting_for_present_ = false;
        generic_sweep_frame_open_ = false;
        for (auto &entry : sweep_active_lists_)
            entry.reset();
        for (auto &entry : sweep_closed_lists_)
            entry.reset();
        state_.store(discovery_capture_state::idle, std::memory_order_release);
        return true;
    }
    if (hooked_device_vtable_ == nullptr || hooked_vtable_ == nullptr ||
        hooked_queue_vtable_ == nullptr || hooked_swap_chain_vtable_ == nullptr)
        return false;
    if(!require_descriptor_observation())return false;
    d3d12_action_recorder *expected = nullptr;
    if (!active_recorder.compare_exchange_strong(expected, this, std::memory_order_acq_rel) &&
        expected != this)
        return false;
    {
        std::scoped_lock lock(mutex_);
        reset_runtime_match_locked(false);
    }
    observation_enabled_.store(true, std::memory_order_release);
    return true;
}

bool d3d12_action_recorder::quiesce_runtime_gpu(std::uint32_t timeout_milliseconds) noexcept
{
    // A D3D11 ReShade runtime is destroyed and recreated around ResizeBuffers,
    // while an injected D3D12 effect queue may keep executing command lists that
    // reference Twinmeleon's shared surfaces. Stop recording new work first, then
    // put a fence behind every command list already submitted to the matched queue.
    observation_enabled_.store(false, std::memory_order_release);

    ComPtr<ID3D12CommandQueue> queue;
    bool has_runtime_resources = false;
    {
        std::scoped_lock lock(mutex_);
        has_runtime_resources = runtime_a_resource_ != nullptr ||
            runtime_a_output_resource_ != nullptr || runtime_b_resource_ != nullptr ||
            runtime_compositor_.descriptor_slots_used() != 0;
        queue = runtime_last_matched_queue_ != nullptr
            ? runtime_last_matched_queue_
            : (runtime_submitted_queue_ != nullptr ? runtime_submitted_queue_ : latest_direct_queue_);
    }

    bool idle = !has_runtime_resources;
    if (has_runtime_resources && queue != nullptr)
    {
        ComPtr<ID3D12Device> device;
        ComPtr<ID3D12Fence> fence;
        HANDLE event = nullptr;
        HRESULT result = queue->GetDevice(IID_PPV_ARGS(&device));
        if (SUCCEEDED(result) && device != nullptr)
            result = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
        if (SUCCEEDED(result) && fence != nullptr)
            event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (event == nullptr && SUCCEEDED(result))
            result = HRESULT_FROM_WIN32(GetLastError());
        if (SUCCEEDED(result))
        {
            result = original_queue_signal != nullptr
                ? original_queue_signal(queue.Get(), fence.Get(), 1)
                : queue->Signal(fence.Get(), 1);
        }
        if (SUCCEEDED(result))
            result = fence->SetEventOnCompletion(1, event);
        if (SUCCEEDED(result))
            idle = WaitForSingleObject(event, timeout_milliseconds) == WAIT_OBJECT_0;
        if (event != nullptr)
            CloseHandle(event);
    }

    // Hooks stay installed process-wide, but a recreated ReShade runtime must be
    // able to install a new recorder owner. The caller retains this recorder when
    // the fence cannot prove idleness, so clearing the active pointer is safe.
    d3d12_action_recorder *expected = this;
    active_recorder.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
    {
        // Drain callbacks that acquired this recorder before the active pointer was
        // cleared. They all serialize through the recorder mutex.
        std::scoped_lock lock(mutex_);
    }
    return idle;
}

void d3d12_action_recorder::set_output_directory(const wchar_t *directory) noexcept
{
    std::scoped_lock lock(mutex_);
    output_directory_.fill(L'\0');
    if (directory != nullptr)
        wcsncpy_s(output_directory_.data(), output_directory_.size(), directory, _TRUNCATE);
}

d3d12_runtime_preset_load_result d3d12_action_recorder::load_runtime_preset(
    const wchar_t *path,
    const runtime_preset_environment *environment) noexcept
{
    std::unique_ptr<d3d12_runtime_preset> pending_preset(
        new (std::nothrow) d3d12_runtime_preset());
    if (pending_preset == nullptr)
    {
        d3d12_runtime_preset_load_result result;
        result.failure = d3d12_runtime_preset_failure::allocation_failure;
        return result;
    }
    d3d12_runtime_preset_load_result result = pending_preset->load(path, environment);
    if (!result.loaded || (result.requires_environment_gate && environment == nullptr))
        return result;

    return install_runtime_preset(std::move(pending_preset), result);
}

d3d12_runtime_preset_load_result d3d12_action_recorder::load_runtime_preset_content(
    std::string_view content) noexcept
{
    std::unique_ptr<d3d12_runtime_preset> pending_preset(
        new (std::nothrow) d3d12_runtime_preset());
    if (pending_preset == nullptr)
    {
        d3d12_runtime_preset_load_result result;
        result.failure = d3d12_runtime_preset_failure::allocation_failure;
        return result;
    }
    d3d12_runtime_preset_load_result result = pending_preset->load_content(content);
    if (!result.loaded || result.requires_environment_gate)
        return result;
    return install_runtime_preset(std::move(pending_preset), result);
}

d3d12_runtime_preset_load_result d3d12_action_recorder::install_runtime_preset(
    std::unique_ptr<d3d12_runtime_preset> pending_preset,
    d3d12_runtime_preset_load_result result) noexcept
{

    std::scoped_lock lock(mutex_);
    // Matching discovers the live B dimensions before GPU capture. Keep the
    // previous surfaces alive here; generic_d3d12_capture::prepare() fences
    // their queue and rebuilds them if the newly selected B shape differs.
    runtime_bundle_selector_.reset();
    runtime_preset_bundle_.reset();
    runtime_bundle_failure_ = d3d12_runtime_bundle_failure::none;
    runtime_selected_bundle_candidate_ = d3d12_runtime_bundle_selector::no_candidate;
    runtime_candidate_observed_scores_.fill(0);
    runtime_candidate_previewable_.fill(false);
    reset_runtime_match_locked(false);
    runtime_preset_ = std::move(*pending_preset);
    runtime_preset_failure_ = result.failure;
    runtime_state_.store(
        result.loaded ? d3d12_runtime_match_state::seeking : d3d12_runtime_match_state::disabled,
        std::memory_order_release);
    runtime_matcher_.reset_statistics();
    runtime_lookback_bind_failures_ = 0;
    runtime_superior_candidate_starts_ = 0;
    runtime_required_condition_failures_ = 0;
    runtime_condition_output_width_ = 0;
    runtime_condition_output_height_ = 0;
    runtime_condition_upstream_width_ = 0;
    runtime_condition_upstream_height_ = 0;
    runtime_observed_resets_ = 0;
    runtime_observed_clear_states_ = 0;
    runtime_observed_actions_ = 0;
    runtime_observed_clear_uav_float_ = 0;
    runtime_required_condition_failures_ = 0;
    runtime_first_kind_observations_ = 0;
    runtime_first_token_rejections_ = 0;
    runtime_last_first_token_values_hash_ = 0;
    runtime_first_near_observations_ = 0;
    runtime_last_first_near_values_ = {};
    runtime_capture_failure_stage_ = d3d12_runtime_capture_failure_stage::none;
    runtime_capture_failure_hresult_ = S_OK;
    runtime_capture_failure_action_ = 0;
    runtime_capture_failure_desc_ = {};
    runtime_capture_failure_target_desc_ = {};
    runtime_probe_complete_matches_ = 0;
    runtime_probe_a_width_ = 0;
    runtime_probe_a_height_ = 0;
    runtime_probe_a_format_ = 0;
    runtime_probe_a_initial_state_ = D3D12_RESOURCE_STATE_COMMON;
    runtime_probe_a_final_state_ = D3D12_RESOURCE_STATE_COMMON;
    runtime_probe_a_transition_count_ = 0;
    runtime_probe_a_action_reference_count_ = 0;
    runtime_occurrences_.reset();
    runtime_occurrence_pending_probe_ = {};
    runtime_occurrence_pending_probe_active_ = false;
    runtime_occurrence_command_list_.store(nullptr, std::memory_order_release);
    return result;
}

d3d12_runtime_bundle_load_result d3d12_action_recorder::load_runtime_preset_bundle(
    const wchar_t *path) noexcept
{
    std::unique_ptr<d3d12_runtime_preset_bundle> pending_bundle(
        new (std::nothrow) d3d12_runtime_preset_bundle());
    if (pending_bundle == nullptr)
    {
        d3d12_runtime_bundle_load_result result;
        result.failure = d3d12_runtime_bundle_failure::allocation_failure;
        return result;
    }
    d3d12_runtime_bundle_load_result result = pending_bundle->load(path);
    if (!result.loaded || pending_bundle->candidate_count() == 0)
        return result;

    std::scoped_lock lock(mutex_);
    // A different branch can legitimately have a different live B shape.
    // Surface reuse is decided by prepare() after occurrence selection.
    reset_runtime_match_locked(false);
    runtime_preset_.reset();
    runtime_preset_failure_ = d3d12_runtime_preset_failure::none;
    runtime_bundle_selector_.reset();
    runtime_preset_bundle_ = std::move(*pending_bundle);
    runtime_bundle_failure_ = result.failure;
    runtime_selected_bundle_candidate_ = d3d12_runtime_bundle_selector::no_candidate;
    runtime_candidate_observed_scores_.fill(0);
    if (result.loaded && runtime_bundle_selector_.configure(&runtime_preset_bundle_))
    {
        runtime_state_.store(
            d3d12_runtime_match_state::selecting_bundle,
            std::memory_order_release);
    }
    else
    {
        runtime_state_.store(d3d12_runtime_match_state::disabled, std::memory_order_release);
    }
    runtime_observed_resets_ = 0;
    runtime_observed_clear_states_ = 0;
    runtime_observed_actions_ = 0;
    runtime_observed_clear_uav_float_ = 0;
    runtime_probe_complete_matches_ = 0;
    runtime_occurrences_.reset();
    runtime_occurrence_pending_probe_ = {};
    runtime_occurrence_pending_probe_active_ = false;
    runtime_occurrence_command_list_.store(nullptr, std::memory_order_release);
    return result;
}

bool d3d12_action_recorder::activate_runtime_bundle_candidate_locked(
    std::size_t index) noexcept
{
    const d3d12_runtime_bundle_candidate *candidate = runtime_preset_bundle_.candidate(index);
    if (candidate == nullptr)
        return false;

    std::unique_ptr<d3d12_runtime_preset> pending_preset(
        new (std::nothrow) d3d12_runtime_preset());
    if (pending_preset == nullptr)
    {
        runtime_bundle_failure_ = d3d12_runtime_bundle_failure::allocation_failure;
        return false;
    }
    try
    {
        *pending_preset = candidate->program;
    }
    catch (const std::bad_alloc &)
    {
        runtime_bundle_failure_ = d3d12_runtime_bundle_failure::allocation_failure;
        return false;
    }

    for (std::size_t candidate_index = 0;
         candidate_index < runtime_preset_bundle_.candidate_count(); ++candidate_index)
    {
        const std::uint32_t observed =
            runtime_bundle_selector_.last_candidate_score(candidate_index);
        if (observed != 0)
            runtime_candidate_observed_scores_[candidate_index] = observed;
        if (runtime_bundle_selector_.candidate_previewable(candidate_index))
            runtime_candidate_previewable_[candidate_index] = true;
    }
    if (!runtime_candidate_previewable_[index])
        return false;
    runtime_bundle_selector_.reset();
    runtime_preset_ = std::move(*pending_preset);
    runtime_preset_failure_ = d3d12_runtime_preset_failure::none;
    runtime_bundle_failure_ = d3d12_runtime_bundle_failure::none;
    runtime_selected_bundle_candidate_ = index;
    reset_runtime_match_locked(false);
    return true;
}

void d3d12_action_recorder::set_present_callback(present_callback callback, void *context) noexcept
{
    std::scoped_lock lock(mutex_);
    present_callback_ = callback;
    present_callback_context_ = context;
}

d3d12_runtime_match_status d3d12_action_recorder::runtime_status() const noexcept
{
    std::scoped_lock lock(mutex_);
    d3d12_runtime_match_status result;
    result.state = runtime_state_.load(std::memory_order_relaxed);
    result.preset_failure = runtime_preset_failure_;
    result.bundle_failure = runtime_bundle_failure_;
    result.matched_actions = static_cast<std::uint32_t>(
        result.state == d3d12_runtime_match_state::matched_waiting_for_close
            ? runtime_preset_.action_count()
            : runtime_matcher_.next_token());
    result.completed_pairs = runtime_completed_pairs_;
    result.descriptor_slots_used = runtime_compositor_.descriptor_slots_used();
    result.descriptor_recycles = runtime_compositor_.descriptor_recycles();
    result.candidate_starts = runtime_matcher_.candidate_starts();
    result.candidate_rejections = runtime_matcher_.candidate_rejections();
    result.foreign_command_list_actions = runtime_foreign_command_list_actions_;
    result.foreign_command_list_candidate_starts =
        runtime_foreign_command_list_candidate_starts_;
    result.transient_recoveries = runtime_transient_recoveries_;
    result.occurrence_selections = runtime_occurrence_selections_;
    result.occurrence_close_resets = runtime_occurrence_close_resets_;
    result.occurrence_reset_short_lists = runtime_occurrence_reset_short_lists_;
    result.occurrence_reset_full_lists = runtime_occurrence_reset_full_lists_;
    result.occurrence_selected_starts = runtime_occurrence_selected_starts_;
    result.occurrence_selected_lookback_failures = runtime_occurrence_selected_lookback_failures_;
    result.occurrence_selected_rejections = runtime_occurrence_selected_rejections_;
    result.occurrence_live_score_rejections = runtime_occurrence_live_score_rejections_;
    result.occurrence_last_live_score = runtime_occurrence_last_live_score_;
    result.occurrence_selected_completions = runtime_occurrence_selected_completions_;
    result.occurrence_last_selected_rejected_token =
        runtime_occurrence_last_selected_rejected_token_;
    result.occurrence_last_selected_rejected_kind =
        runtime_occurrence_last_selected_rejected_kind_;
    result.occurrence_last_selected_rejected_same_a =
        runtime_occurrence_last_selected_rejected_same_a_;
    result.occurrence_last_selected_rejected_dispatch =
        runtime_occurrence_last_selected_rejected_dispatch_;
    result.occurrence_last_selected_rejected_pipeline =
        runtime_occurrence_last_selected_rejected_pipeline_;
    result.occurrence_last_matched_dispatch = runtime_occurrence_last_matched_dispatch_;
    result.occurrence_last_matched_pipeline = runtime_occurrence_last_matched_pipeline_;
    result.barrier_sibling_skips = runtime_barrier_sibling_skips_;
    result.uav_relation_bindings = runtime_uav_relation_bindings_;
    result.uav_relation_missing = runtime_uav_relation_missing_;
    result.relation_probe = runtime_relation_probe_;
    result.interleaved_dispatch_skips = runtime_interleaved_dispatch_skips_;
    result.after_call_barrier_batches = runtime_after_call_barrier_batches_;
    result.last_after_call_barrier_count = runtime_last_after_call_barrier_count_;
    result.last_after_call_barrier_index = runtime_last_after_call_barrier_index_;
    result.callback_state_failure_mask = runtime_callback_state_failure_mask_;
    result.callback_failure_barrier_batch = runtime_callback_failure_barrier_batch_probe_;
    result.lookback_bind_failures = runtime_lookback_bind_failures_;
    result.superior_candidate_starts = runtime_superior_candidate_starts_;
    result.cluster_binding_replacements = runtime_matcher_.binding_replacements();
    result.required_condition_failures = runtime_required_condition_failures_;
    result.condition_output_width = runtime_condition_output_width_;
    result.condition_output_height = runtime_condition_output_height_;
    result.condition_upstream_width = runtime_condition_upstream_width_;
    result.condition_upstream_height = runtime_condition_upstream_height_;
    result.last_rejected_action = static_cast<std::uint32_t>(runtime_matcher_.last_rejected_token());
    result.last_rejected_kind = runtime_last_rejected_kind_;
    result.last_rejected_value_count = runtime_last_rejected_value_count_;
    result.last_rejected_values = runtime_last_rejected_values_;
    result.observed_resets = runtime_observed_resets_;
    result.observed_clear_states = runtime_observed_clear_states_;
    result.observed_actions = runtime_observed_actions_;
    result.observed_clear_uav_float = runtime_observed_clear_uav_float_;
    result.first_kind_observations = runtime_first_kind_observations_;
    result.first_token_rejections = runtime_first_token_rejections_;
    result.last_first_token_values_hash = runtime_last_first_token_values_hash_;
    result.present_width = runtime_present_width_;
    result.present_height = runtime_present_height_;
    result.present_sized_preset = runtime_preset_.surface_follows_present();
    if (const d3d12_runtime_token *reference = runtime_preset_.token(
            runtime_preset_.capture_b_resource_index()))
    {
        result.reference_kind = static_cast<std::uint32_t>(reference->kind);
        result.reference_count = reference->value_count;
        result.reference_dimension = reference->values[0];
        result.reference_width = reference->values[1];
        result.reference_height = reference->values[2];
        result.reference_format = reference->values[5];
    }
    result.first_near_observations = runtime_first_near_observations_;
    result.last_first_near_values = runtime_last_first_near_values_;
    result.capture_failure_stage = runtime_capture_failure_stage_;
    result.capture_failure_hresult = runtime_capture_failure_hresult_;
    result.capture_failure_action = runtime_capture_failure_action_;
    result.capture_failure_dimension =
        static_cast<std::uint32_t>(runtime_capture_failure_desc_.Dimension);
    result.capture_failure_width = runtime_capture_failure_desc_.Width;
    result.capture_failure_height = runtime_capture_failure_desc_.Height;
    result.capture_failure_depth_or_array_size = runtime_capture_failure_desc_.DepthOrArraySize;
    result.capture_failure_mip_levels = runtime_capture_failure_desc_.MipLevels;
    result.capture_failure_sample_count = runtime_capture_failure_desc_.SampleDesc.Count;
    result.capture_failure_sample_quality = runtime_capture_failure_desc_.SampleDesc.Quality;
    result.capture_failure_format =
        static_cast<std::uint32_t>(runtime_capture_failure_desc_.Format);
    result.capture_failure_flags =
        static_cast<std::uint32_t>(runtime_capture_failure_desc_.Flags);
    result.capture_failure_target_desc = runtime_capture_failure_target_desc_;
    result.capture_failure_compositor_reason = runtime_compositor_.last_failure_reason();
    result.capture_failure_normalization_a_desc = runtime_a_surface_desc_;
    result.capture_failure_normalization_b_desc = runtime_b_surface_desc_;
    result.capture_failure_normalization_output_desc = runtime_a_output_surface_desc_;
    result.probe_complete_matches = runtime_probe_complete_matches_;
    result.probe_a_width = runtime_probe_a_width_;
    result.probe_a_height = runtime_probe_a_height_;
    result.probe_a_format = runtime_probe_a_format_;
    result.probe_a_initial_state = static_cast<std::uint32_t>(runtime_probe_a_initial_state_);
    result.probe_a_final_state = static_cast<std::uint32_t>(runtime_probe_a_final_state_);
    result.probe_a_transition_count = runtime_probe_a_transition_count_;
    result.probe_a_action_reference_count = runtime_probe_a_action_reference_count_;
    result.bundle_candidate_count = static_cast<std::uint32_t>(
        runtime_preset_bundle_.candidate_count());
    result.bundle_selected_candidate = runtime_selected_bundle_candidate_ ==
            d3d12_runtime_bundle_selector::no_candidate
        ? UINT32_MAX
        : static_cast<std::uint32_t>(runtime_selected_bundle_candidate_);
    result.bundle_completed_observations =
        runtime_bundle_selector_.completed_observations();
    result.bundle_first_kind_observations =
        runtime_bundle_selector_.first_kind_observations();
    result.bundle_first_token_matches =
        runtime_bundle_selector_.first_token_matches();
    result.bundle_candidate_starts = runtime_bundle_selector_.candidate_starts();
    result.bundle_last_rejected_token = static_cast<std::uint32_t>(
        runtime_bundle_selector_.last_rejected_token());
    result.bundle_required_condition_failures =
        runtime_bundle_selector_.required_condition_failures();
    result.bundle_consistent_observations =
        runtime_bundle_selector_.consistent_observations();
    result.bundle_required_consistent_observations =
        runtime_preset_bundle_.minimum_consistent_observations();
    result.bundle_last_condition_candidate =
        runtime_bundle_selector_.last_condition_candidate() ==
                d3d12_runtime_bundle_selector::no_candidate
            ? UINT32_MAX
            : static_cast<std::uint32_t>(
                runtime_bundle_selector_.last_condition_candidate());
    result.bundle_condition_output_width =
        runtime_bundle_selector_.last_condition_output_width();
    result.bundle_condition_output_height =
        runtime_bundle_selector_.last_condition_output_height();
    result.bundle_condition_upstream_width =
        runtime_bundle_selector_.last_condition_upstream_width();
    result.bundle_condition_upstream_height =
        runtime_bundle_selector_.last_condition_upstream_height();
    const runtime_candidate_selection &bundle_selection =
        runtime_bundle_selector_.last_selection();
    result.bundle_selection_reason = bundle_selection.reason;
    result.bundle_best_score = bundle_selection.best_score;
    result.bundle_runner_up_score = bundle_selection.runner_up_score;
    result.bundle_winning_margin = bundle_selection.winning_margin;
    result.occurrences = runtime_occurrences_.snapshot();
    return result;
}

d3d12_runtime_candidate_snapshot d3d12_action_recorder::runtime_candidates() const noexcept
{
    std::scoped_lock lock(mutex_);
    d3d12_runtime_candidate_snapshot result;
    result.candidate_count = static_cast<std::uint32_t>(
        runtime_preset_bundle_.candidate_count());
    result.selected_candidate = runtime_selected_bundle_candidate_ ==
            d3d12_runtime_bundle_selector::no_candidate
        ? UINT32_MAX
        : static_cast<std::uint32_t>(runtime_selected_bundle_candidate_);
    result.anchor_preview = runtime_preset_bundle_.loaded() &&
        runtime_preset_bundle_.metadata().preset_id() ==
            "twinmeleon.d3d12.manual-anchor-preview";
    if (result.anchor_preview && runtime_preset_bundle_.candidate(0) != nullptr)
        result.anchor_action_count = static_cast<std::uint32_t>(
            runtime_preset_bundle_.candidate(0)->program.action_count());
    for (std::uint32_t index = 0; index < result.candidate_count; ++index)
    {
        const d3d12_runtime_bundle_candidate *candidate =
            runtime_preset_bundle_.candidate(index);
        if (candidate == nullptr)
            continue;
        d3d12_runtime_candidate_info &destination = result.candidates[index];
        copy_runtime_text(destination.candidate_id, candidate->candidate_id);
        copy_runtime_text(destination.validation_coverage, candidate->validation_coverage);
        copy_runtime_text(destination.program_sha256, candidate->program_sha256);
        destination.score = candidate->score;
        destination.observed_score = runtime_candidate_observed_scores_[index] != 0
            ? runtime_candidate_observed_scores_[index]
            : runtime_bundle_selector_.last_candidate_score(index);
        destination.preview_available = runtime_candidate_previewable_[index] ||
            runtime_bundle_selector_.candidate_previewable(index);
        result.anchor_actions[index] = static_cast<std::uint32_t>(
            candidate->program.capture_a_index());
        if (result.anchor_preview)
        {
            if (candidate->candidate_id.starts_with("a-") &&
                result.anchor_resource_count == index)
                ++result.anchor_resource_count;
            else if (candidate->candidate_id == "stable-independent-boundaries")
                result.anchor_stable_candidate = index;
        }
    }
    return result;
}

d3d12_anchor_pair_result d3d12_action_recorder::select_runtime_anchor_pair(
    std::uint32_t a_index,
    std::uint32_t b_index,
    std::uint32_t resource_index) noexcept
{
    std::scoped_lock lock(mutex_);
    if (!runtime_preset_bundle_.loaded() ||
        runtime_preset_bundle_.metadata().preset_id() !=
            "twinmeleon.d3d12.manual-anchor-preview" ||
        a_index > b_index)
        return d3d12_anchor_pair_result::invalid_pair;
    const d3d12_runtime_bundle_candidate *base = runtime_preset_bundle_.candidate(0);
    const d3d12_runtime_bundle_candidate *resource =
        runtime_preset_bundle_.candidate(resource_index);
    if (base == nullptr || resource == nullptr ||
        !resource->candidate_id.starts_with("a-") ||
        b_index >= base->program.action_count() ||
        resource->program.capture_a_index() > a_index)
        return d3d12_anchor_pair_result::invalid_pair;
    std::unique_ptr<d3d12_runtime_preset> pending(new (std::nothrow) d3d12_runtime_preset());
    if (pending == nullptr)
        return d3d12_anchor_pair_result::allocation_failure;
    try
    {
        *pending = base->program;
    }
    catch (const std::bad_alloc &)
    {
        return d3d12_anchor_pair_result::allocation_failure;
    }
    if (!pending->derive_anchor_interval(
            a_index, b_index, resource->program.capture_a_index()))
        return d3d12_anchor_pair_result::invalid_pair;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    if (!runtime_surface_contract(*pending, width, height, format,
            runtime_present_width_, runtime_present_height_))
        return d3d12_anchor_pair_result::output_surface_mismatch;
    if (runtime_device_ != nullptr)
    {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support = { format };
        if (FAILED(runtime_device_->CheckFeatureSupport(
                D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) ||
            (support.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_LOAD) == 0 ||
            (support.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE) == 0)
            return d3d12_anchor_pair_result::output_surface_mismatch;
    }
    runtime_bundle_selector_.reset();
    reset_runtime_match_locked(false);
    runtime_preset_ = std::move(*pending);
    runtime_selected_bundle_candidate_ = d3d12_runtime_bundle_selector::no_candidate;
    runtime_state_.store(d3d12_runtime_match_state::seeking, std::memory_order_release);
    return d3d12_anchor_pair_result::applied;
}

bool d3d12_action_recorder::select_runtime_candidate(std::uint32_t index) noexcept
{
    std::scoped_lock lock(mutex_);
    return activate_runtime_bundle_candidate_locked(index);
}

bool d3d12_action_recorder::select_runtime_occurrence(std::uint32_t index) noexcept
{
    std::scoped_lock lock(mutex_);
    if (!runtime_preset_.loaded() || !runtime_occurrences_.select(index))
        return false;
    // Selection changes metadata only. D3D12 abandons the unfinished recording;
    // the next list replays the chosen boundary with its own safe GPU copies.
    runtime_matcher_.reset();
    runtime_command_list_.store(nullptr, std::memory_order_release);
    runtime_occurrence_command_list_.store(nullptr, std::memory_order_release);
    runtime_occurrence_pending_probe_ = {};
    runtime_occurrence_pending_probe_active_ = false;
    runtime_a_source_.Reset();
    runtime_b_source_.Reset();
    clear_runtime_relation_roles_locked();
    runtime_state_.store(d3d12_runtime_match_state::seeking, std::memory_order_release);
    return true;
}

bool d3d12_action_recorder::selected_runtime_candidate_program(
    std::string &candidate_id,
    std::string &program_text) const noexcept
{
    std::scoped_lock lock(mutex_);
    const d3d12_runtime_bundle_candidate *candidate =
        runtime_preset_bundle_.candidate(runtime_selected_bundle_candidate_);
    if (candidate == nullptr || candidate->program_text.empty())
        return false;
    try
    {
        candidate_id = candidate->candidate_id;
        program_text = candidate->program_text;
        return true;
    }
    catch (const std::bad_alloc &)
    {
        candidate_id.clear();
        program_text.clear();
        return false;
    }
}

bool d3d12_action_recorder::runtime_surface_requirement(
    d3d12_runtime_surface_requirement &requirement,
    std::uint32_t,
    std::uint32_t) const noexcept
{
    std::scoped_lock lock(mutex_);
    // Relation scoring intentionally permits the recorded dimensions and format to
    // differ from the live effect resources. Do not turn those preferred values
    // back into a hard surface contract after the candidate matched. Discovery can
    // run without shared surfaces, so wait for its selected live B resource and use
    // that resource's geometry for the cross-API surfaces.
    const auto &selected = runtime_occurrences_.selected();
    const bool has_b = selected.b_width != 0 && selected.b_height != 0 &&
        selected.b_format != static_cast<std::uint32_t>(DXGI_FORMAT_UNKNOWN);
    const auto width = has_b ? selected.b_width : selected.a_width;
    const auto height = has_b ? selected.b_height : selected.a_height;
    const auto format = has_b ? selected.b_format : selected.a_format;
    if (runtime_occurrences_.discovering() || width == 0 || width > UINT32_MAX ||
        height == 0 || format == static_cast<std::uint32_t>(DXGI_FORMAT_UNKNOWN))
    {
        return false;
    }
    requirement.width = static_cast<std::uint32_t>(width);
    requirement.height = height;
    requirement.format = static_cast<DXGI_FORMAT>(format);
    return true;
}

void d3d12_action_recorder::set_runtime_present_dimensions(
    std::uint32_t width, std::uint32_t height) noexcept
{
    if (width == 0 || height == 0)
        return;
    std::scoped_lock lock(mutex_);
    if (runtime_present_width_ == width && runtime_present_height_ == height)
        return;
    runtime_present_width_ = width;
    runtime_present_height_ = height;
    if (runtime_bundle_selector_.active())
        runtime_bundle_selector_.configure(&runtime_preset_bundle_);
    reset_runtime_match_locked(false);
}

bool d3d12_action_recorder::configure_runtime_shared_surfaces(
    HANDLE a_shared_handle,
    HANDLE b_shared_handle,
    std::uint64_t surface_generation,
    std::uint32_t present_width,
    std::uint32_t present_height) noexcept
{
    if (a_shared_handle == nullptr || b_shared_handle == nullptr || surface_generation == 0)
        return false;
    std::scoped_lock lock(mutex_);
    if (!runtime_preset_.loaded())
        return false;
    if (runtime_preset_.surface_follows_present() &&
        (present_width == 0 || present_height == 0))
        return false;
    runtime_a_resource_.Reset();
    runtime_a_output_resource_.Reset();
    runtime_b_resource_.Reset();
    runtime_a_surface_desc_ = {};
    runtime_a_output_surface_desc_ = {};
    runtime_b_surface_desc_ = {};
    runtime_device_.Reset();
    runtime_a_shared_handle_ = a_shared_handle;
    runtime_b_shared_handle_ = b_shared_handle;
    runtime_surface_generation_ = surface_generation;
    runtime_present_width_ = present_width;
    runtime_present_height_ = present_height;
    runtime_last_acquired_pair_ = runtime_completed_pairs_;
    runtime_pending_composition_ = {};
    runtime_completed_composition_ = {};
    runtime_compositor_.reset();
    clear_runtime_lookback_locked();
    runtime_matcher_.reset();
    // The already selected live B defines these surfaces. Preserve that
    // metadata (including a manual choice) while replacing GPU storage.
    reset_runtime_occurrence_binding_locked(true);
    runtime_state_.store(d3d12_runtime_match_state::seeking, std::memory_order_release);
    return true;
}

void d3d12_action_recorder::set_runtime_composition(
    display_mode mode,
    float wipe_position,
    bool show_divider,
    bool writeback_enabled, float crop_position) noexcept
{
    runtime_composition_mode_.store(mode, std::memory_order_release);
    runtime_wipe_position_.store(std::clamp(wipe_position, 0.0F, 1.0F), std::memory_order_release);
    runtime_crop_position_.store(std::clamp(crop_position, 0.0F, 1.0F), std::memory_order_release);
    runtime_show_divider_.store(show_divider, std::memory_order_release);
    runtime_writeback_enabled_.store(writeback_enabled, std::memory_order_release);
}

void d3d12_action_recorder::set_runtime_stabilization_mode(
    temporal_jitter_compensation_mode mode) noexcept
{
    const temporal_jitter_axis_flip flip = temporal_jitter_axis_flip_for(mode);
    runtime_jitter_automatic_.store(flip.automatic, std::memory_order_release);
    runtime_jitter_enabled_.store(flip.enabled, std::memory_order_release);
    runtime_jitter_flip_x_.store(flip.x, std::memory_order_release);
    runtime_jitter_flip_y_.store(flip.y, std::memory_order_release);
}

bool d3d12_action_recorder::acquire_runtime_pair(d3d12_runtime_pair &pair) noexcept
{
    std::scoped_lock lock(mutex_);
    if (runtime_completed_pairs_ == 0 || runtime_completed_pairs_ == runtime_last_acquired_pair_ ||
        runtime_a_shared_handle_ == nullptr || runtime_b_shared_handle_ == nullptr ||
        runtime_a_output_resource_ == nullptr || runtime_b_resource_ == nullptr)
    {
        return false;
    }

    pair.a_shared_handle = runtime_a_shared_handle_;
    pair.b_shared_handle = runtime_b_shared_handle_;
    pair.serial = runtime_completed_pairs_;
    pair.surface_generation = runtime_surface_generation_;
    pair.width = static_cast<std::uint32_t>(runtime_b_surface_desc_.Width);
    pair.height = runtime_b_surface_desc_.Height;
    pair.format = runtime_b_surface_desc_.Format;
    pair.composition = runtime_completed_composition_;
    runtime_last_acquired_pair_ = runtime_completed_pairs_;
    return true;
}

bool d3d12_action_recorder::latest_runtime_composition(
    d3d12_runtime_composition_snapshot &snapshot) const noexcept
{
    std::scoped_lock lock(mutex_);
    if (runtime_completed_composition_.serial == 0)
        return false;
    snapshot = runtime_completed_composition_;
    return true;
}

Microsoft::WRL::ComPtr<ID3D12CommandQueue>
d3d12_action_recorder::runtime_descriptor_recovery_queue() const noexcept
{
    std::scoped_lock lock(mutex_);
    if (runtime_state_.load(std::memory_order_relaxed) != d3d12_runtime_match_state::failed ||
        runtime_capture_failure_stage_ !=
            d3d12_runtime_capture_failure_stage::descriptor_capacity_exhausted)
        return {};
    return runtime_last_matched_queue_;
}

bool d3d12_action_recorder::recover_runtime_descriptor_capacity_after_gpu_idle(
    ID3D12CommandQueue *queue) noexcept
{
    std::scoped_lock lock(mutex_);
    if (runtime_state_.load(std::memory_order_relaxed) != d3d12_runtime_match_state::failed ||
        runtime_capture_failure_stage_ !=
            d3d12_runtime_capture_failure_stage::descriptor_capacity_exhausted ||
        !runtime_compositor_.can_reset_after_queue_idle(queue))
    {
        return false;
    }

    runtime_compositor_.reset();
    reset_runtime_match_locked(false);
    runtime_capture_failure_stage_ = d3d12_runtime_capture_failure_stage::none;
    runtime_capture_failure_hresult_ = S_OK;
    runtime_capture_failure_action_ = 0;
    runtime_capture_failure_desc_ = {};
    runtime_capture_failure_target_desc_ = {};
    return true;
}


} // namespace twinmeleon
