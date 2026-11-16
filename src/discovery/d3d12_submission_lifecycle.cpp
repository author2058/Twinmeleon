#include "d3d12_action_recorder_internal.hpp"
#include "d3d12_action_hook_state.hpp"

#include <algorithm>
#include <new>

namespace twinmeleon
{

void d3d12_action_recorder::finish_frame(
    ID3D12GraphicsCommandList *command_list,
    HRESULT close_result) noexcept
{
    std::scoped_lock lock(mutex_);
    if (FAILED(close_result))
    {
        runtime_compositor_.discard_recording(command_list);
        runtime_jitter_source_.discard_recording(command_list);
    }
    if (runtime_state_.load(std::memory_order_relaxed) ==
        d3d12_runtime_match_state::selecting_bundle)
    {
        const runtime_candidate_selection selection =
            runtime_bundle_selector_.finish_command_list(
                reinterpret_cast<std::uintptr_t>(command_list),
                SUCCEEDED(close_result));
        if (selection.reason == runtime_candidate_selection_reason::selected)
        {
            if (!activate_runtime_bundle_candidate_locked(selection.selected_candidate))
            {
                runtime_capture_failure_stage_ =
                    d3d12_runtime_capture_failure_stage::bundle_activation;
                runtime_capture_failure_hresult_ = E_FAIL;
                fail_runtime_match_locked();
            }
        }
    }
    const d3d12_runtime_token *a_boundary =
        runtime_preset_.token(runtime_preset_.capture_a_index());
    const bool deferred_dispatch_a = a_boundary != nullptr &&
        a_boundary->kind == d3d12_runtime_action_kind::dispatch &&
        runtime_preset_.capture_a_resource_index() < runtime_preset_.capture_a_index();
    if (runtime_occurrence_command_list_.load(std::memory_order_relaxed) == command_list)
    {
        const auto resolution = runtime_occurrences_.finish_scope(SUCCEEDED(close_result),
            runtime_preset_.scores_live_occurrences(), deferred_dispatch_a);
        if (resolution == runtime_occurrence_scope_result::selected)
        {
            ++runtime_occurrence_selections_;
        }
        else if (resolution == runtime_occurrence_scope_result::rediscover_short_scope ||
                 resolution == runtime_occurrence_scope_result::rediscover_full_scope)
        {
            ++runtime_occurrence_close_resets_;
            if (resolution == runtime_occurrence_scope_result::rediscover_short_scope)
                ++runtime_occurrence_reset_short_lists_;
            else
                ++runtime_occurrence_reset_full_lists_;
        }
        runtime_occurrence_command_list_.store(nullptr, std::memory_order_release);
        runtime_occurrence_current_ordinal_ = UINT32_MAX;
        runtime_occurrence_pending_probe_ = {};
        runtime_occurrence_pending_probe_active_ = false;
    }
    if (runtime_command_list_.load(std::memory_order_relaxed) == command_list)
    {
        const d3d12_runtime_match_state runtime_state =
            runtime_state_.load(std::memory_order_relaxed);
        if (runtime_state == d3d12_runtime_match_state::matched_waiting_for_close)
        {
            if (SUCCEEDED(close_result))
            {
                for (ID3D12CommandList *&pending : runtime_closed_composition_lists_)
                {
                    if (pending == nullptr)
                    {
                        pending = command_list;
                        break;
                    }
                }
                ++runtime_completed_pairs_;
                if (runtime_completed_pairs_ == 0)
                    ++runtime_completed_pairs_;
                runtime_completed_composition_ = runtime_pending_composition_;
                runtime_completed_composition_.serial = runtime_completed_pairs_;
                runtime_command_list_.store(nullptr, std::memory_order_release);
                runtime_a_source_.Reset();
                runtime_b_source_.Reset();
                clear_runtime_relation_roles_locked();
                runtime_matcher_.reset();
                runtime_state_.store(d3d12_runtime_match_state::seeking, std::memory_order_release);
            }
            else
            {
                runtime_capture_failure_stage_ =
                    d3d12_runtime_capture_failure_stage::command_list_close;
                runtime_capture_failure_hresult_ = close_result;
                fail_runtime_match_locked();
            }
        }
        else if (runtime_state == d3d12_runtime_match_state::matching)
        {
            runtime_command_list_.store(nullptr, std::memory_order_release);
            runtime_a_source_.Reset();
            runtime_b_source_.Reset();
            clear_runtime_relation_roles_locked();
            runtime_matcher_.reset();
            runtime_state_.store(d3d12_runtime_match_state::seeking, std::memory_order_release);
        }
    }

    if (sweep_batch_mode_)
    {
        for (std::size_t index = 0; index < sweep_active_lists_.size(); ++index)
        {
            auto &entry = sweep_active_lists_[index];
            if (entry == nullptr || entry->command_list != command_list)
                continue;
            sweep_recording_list_on_thread = command_list;
            append(action_kind::close, { static_cast<std::uint32_t>(close_result) });
            if (state_.load(std::memory_order_relaxed) == discovery_capture_state::failed)
                return;
            entry->closed = true;
            entry->close_result = close_result;
            if (FAILED(close_result))
            {
                ++generic_sweep_incomplete_list_skips_;
                fail_recording(discovery_capture_failure::incomplete_lists);
                return;
            }
            sweep_closed_lists_[index] = std::move(entry);
            return;
        }
        return;
    }

    if (state_.load(std::memory_order_relaxed) != discovery_capture_state::recording ||
        active_command_list_.load(std::memory_order_relaxed) != command_list)
        return;
    append(action_kind::close, { static_cast<std::uint32_t>(close_result) });
    active_command_list_.store(nullptr, std::memory_order_release);
    active_command_list4_.store(nullptr, std::memory_order_release);
    if (state_.load(std::memory_order_relaxed) == discovery_capture_state::failed)
        return;
    closed_command_list_ = command_list;
    close_result_ = close_result;
}

void d3d12_action_recorder::finish_submission(
    ID3D12CommandQueue *queue,
    UINT command_list_count,
    ID3D12CommandList *const *command_lists,
    std::uint64_t observation_begin,
    std::uint64_t observation_end) noexcept
{
    if (queue == nullptr || command_lists == nullptr)
        return;

    std::scoped_lock lock(mutex_);
    runtime_compositor_.finish_submission(
        queue, command_list_count, command_lists, original_queue_signal);
    runtime_jitter_source_.finish_submission(queue, command_list_count, command_lists, original_queue_signal);
    if (queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT)
        latest_direct_queue_ = queue;
    for (UINT index = 0; index < command_list_count; ++index)
    {
        for (ID3D12CommandList *&pending : runtime_closed_composition_lists_)
        {
            if (pending != nullptr && pending == command_lists[index])
            {
                runtime_last_matched_queue_ = queue;
                pending = nullptr;
            }
        }
    }

    if (sweep_batch_mode_ &&
        state_.load(std::memory_order_relaxed) == discovery_capture_state::recording)
    {
        const D3D12_COMMAND_QUEUE_DESC desc = queue->GetDesc();
        for (UINT submitted_index = 0; submitted_index < command_list_count; ++submitted_index)
        {
            for (auto &entry : sweep_closed_lists_)
            {
                if (entry == nullptr || entry->command_list != command_lists[submitted_index])
                    continue;
                try
                {
                    entry->actions.push_back({
                        action_kind::execute_command_lists,
                        { static_cast<std::uint64_t>(desc.Type),
                          static_cast<std::uint64_t>(desc.Priority),
                          static_cast<std::uint64_t>(desc.Flags), desc.NodeMask,
                          command_list_count, submitted_index,
                          fnv1a(&queue, sizeof(queue)), GetCurrentThreadId(),
                          observation_begin, observation_end },
                    });
                }
                catch (const std::bad_alloc &)
                {
                    fail_recording(discovery_capture_failure::action_capacity);
                    return;
                }
                entry->submitted = true;
                ++sweep_submitted_lists_;
                enqueue_sweep_list_locked(std::move(entry));
                if (state_.load(std::memory_order_relaxed) == discovery_capture_state::failed)
                    return;
                break;
            }
        }
    }
    if (runtime_state_.load(std::memory_order_relaxed) ==
            d3d12_runtime_match_state::waiting_for_submit &&
        runtime_command_list_.load(std::memory_order_relaxed) != nullptr)
    {
        ID3D12CommandList *const matched = static_cast<ID3D12CommandList *>(
            runtime_command_list_.load(std::memory_order_relaxed));
        for (UINT index = 0; index < command_list_count; ++index)
        {
            if (command_lists[index] == matched)
            {
                runtime_submitted_queue_ = queue;
                runtime_last_matched_queue_ = queue;
                runtime_state_.store(
                    d3d12_runtime_match_state::waiting_for_signal,
                    std::memory_order_release);
                break;
            }
        }
    }

    if (state_.load(std::memory_order_relaxed) != discovery_capture_state::recording ||
        closed_command_list_ == nullptr)
    {
        return;
    }

    UINT matched_index = command_list_count;
    ID3D12CommandList *const captured = static_cast<ID3D12CommandList *>(closed_command_list_);
    for (UINT index = 0; index < command_list_count; ++index)
    {
        if (command_lists[index] == captured)
        {
            matched_index = index;
            break;
        }
    }
    if (matched_index == command_list_count)
        return;

    const D3D12_COMMAND_QUEUE_DESC desc = queue->GetDesc();
    append(
        action_kind::execute_command_lists,
        { static_cast<std::uint64_t>(desc.Type), static_cast<std::uint64_t>(desc.Priority),
          static_cast<std::uint64_t>(desc.Flags), desc.NodeMask, command_list_count, matched_index });
    closed_command_list_ = nullptr;
    if (state_.load(std::memory_order_relaxed) == discovery_capture_state::failed)
        return;
    submitted_queue_ = queue;
}

void d3d12_action_recorder::observe_present(IDXGISwapChain *swap_chain) noexcept
{
    present_callback callback = nullptr;
    void *context = nullptr;
    ComPtr<ID3D12CommandQueue> queue;
    {
        std::scoped_lock lock(mutex_);
        ++generic_dxgi_present_calls_;
        runtime_jitter_source_.poll();
        if (sweep_batch_mode_ &&
            state_.load(std::memory_order_relaxed) == discovery_capture_state::recording)
        {
            if (generic_sweep_waiting_for_present_)
            {
                generic_sweep_waiting_for_present_ = false;
                generic_sweep_frame_open_ = true;
                generic_sweep_seen_resets_ = 0;
            }
            else if (generic_sweep_frame_open_)
            {
                generic_sweep_terminal_target_ordinal_ = generic_sweep_target_ordinal_;
                generic_sweep_terminal_seen_resets_ = generic_sweep_seen_resets_;
                ++generic_sweep_repetition_;
                if (generic_sweep_repetition_ >= generic_sweep_repetitions)
                {
                    generic_sweep_frame_open_ = false;
                    sweep_collecting_done_ = true;
                    sweep_drain_presents_remaining_ = 2;
                    finish_sweep_if_ready_locked();
                }
                else
                {
                    generic_sweep_seen_resets_ = 0;
                    generic_sweep_target_ordinal_ = 0;
                }
            }
            else if (sweep_collecting_done_ && sweep_drain_presents_remaining_ != 0)
            {
                --sweep_drain_presents_remaining_;
                if (sweep_drain_presents_remaining_ == 0)
                {
                    for (auto &entry : sweep_active_lists_)
                    {
                        if (entry != nullptr)
                        {
                            ++generic_sweep_incomplete_list_skips_;
                            --sweep_recorded_lists_;
                            entry.reset();
                        }
                    }
                    for (auto &entry : sweep_closed_lists_)
                    {
                        if (entry != nullptr)
                        {
                            ++generic_sweep_incomplete_list_skips_;
                            --sweep_recorded_lists_;
                            entry.reset();
                        }
                    }
                    finish_sweep_if_ready_locked();
                }
            }
        }
        if (!sweep_batch_mode_ && generic_sweep_active_ &&
            state_.load(std::memory_order_relaxed) == discovery_capture_state::recording &&
            (active_command_list_.load(std::memory_order_relaxed) != nullptr ||
             (closed_command_list_ != nullptr && submitted_queue_ == nullptr)) &&
            generic_sweep_frame_open_ && !generic_sweep_waiting_for_present_)
        {
            // A Reset or Close is not proof that a list will be submitted. Do not
            // let an unsubmitted list hold the per-frame discovery sweep forever.
            ++generic_sweep_incomplete_list_skips_;
            active_command_list_.store(nullptr, std::memory_order_release);
            active_command_list4_.store(nullptr, std::memory_order_release);
            closed_command_list_ = nullptr;
            submitted_queue_.Reset();
            completion_fence_.Reset();
            completion_value_ = 0;
            action_count_ = 0;
            capture_compute_root_signature_ = nullptr;
            capture_graphics_root_signature_ = nullptr;
            descriptor_probe_count_ = 0;
            descriptor_probe_overflow_ = false;
            resource_count_ = 0;
            sweep_resource_count_ = 0;
            pipeline_count_ = 0;
            meta_command_count_ = 0;
            ++generic_sweep_target_ordinal_;
            generic_sweep_repetition_ = 0;
            generic_sweep_frame_open_ = false;
            generic_sweep_waiting_for_present_ = true;
            if (generic_sweep_target_ordinal_ >= generic_sweep_maximum_command_lists)
            {
                generic_sweep_active_ = false;
                generic_sweep_waiting_for_present_ = false;
                state_.store(discovery_capture_state::captured, std::memory_order_release);
            }
            else
            {
                state_.store(discovery_capture_state::armed, std::memory_order_release);
            }
        }
        if (!sweep_batch_mode_ && generic_sweep_active_ &&
            state_.load(std::memory_order_relaxed) == discovery_capture_state::armed)
        {
            if (generic_sweep_frame_open_ && !generic_sweep_waiting_for_present_)
            {
                generic_sweep_terminal_target_ordinal_ = generic_sweep_target_ordinal_;
                generic_sweep_terminal_seen_resets_ = generic_sweep_seen_resets_;
                generic_sweep_active_ = false;
                generic_sweep_frame_open_ = false;
                state_.store(discovery_capture_state::captured, std::memory_order_release);
            }
            else if (generic_sweep_waiting_for_present_)
            {
                generic_sweep_waiting_for_present_ = false;
                generic_sweep_frame_open_ = true;
                generic_sweep_seen_resets_ = 0;
            }
        }
        callback = present_callback_;
        context = present_callback_context_;
        queue = latest_direct_queue_;
    }
    if (callback != nullptr && swap_chain != nullptr)
        callback(swap_chain, queue.Get(), context);
}

void d3d12_action_recorder::finish_queue_signal(
    ID3D12CommandQueue *queue,
    ID3D12Fence *fence,
    UINT64 value,
    HRESULT signal_result) noexcept
{
    if (queue == nullptr || fence == nullptr)
        return;

    std::scoped_lock lock(mutex_);
    if (runtime_state_.load(std::memory_order_relaxed) ==
            d3d12_runtime_match_state::waiting_for_signal &&
        runtime_submitted_queue_.Get() == queue)
    {
        const UINT64 completed_at_signal = fence->GetCompletedValue();
        if (FAILED(signal_result) || completed_at_signal == ~UINT64{ 0 })
        {
            runtime_capture_failure_stage_ = d3d12_runtime_capture_failure_stage::queue_signal;
            runtime_capture_failure_hresult_ = FAILED(signal_result) ? signal_result : DXGI_ERROR_DEVICE_REMOVED;
            fail_runtime_match_locked();
        }
        else
        {
            runtime_completion_fence_ = fence;
            runtime_completion_value_ = value;
            runtime_state_.store(
                d3d12_runtime_match_state::waiting_for_completion,
                std::memory_order_release);
        }
    }

    if (state_.load(std::memory_order_relaxed) != discovery_capture_state::recording ||
        submitted_queue_.Get() != queue || completion_fence_ != nullptr)
    {
        return;
    }

    D3D12_FENCE_FLAGS fence_flags = D3D12_FENCE_FLAG_NONE;
    ComPtr<ID3D12Fence1> fence1;
    if (SUCCEEDED(fence->QueryInterface(IID_PPV_ARGS(&fence1))) && fence1 != nullptr)
        fence_flags = fence1->GetCreationFlags();
    const UINT64 completed_at_signal = fence->GetCompletedValue();
    append(
        action_kind::queue_signal,
        { static_cast<std::uint64_t>(fence_flags), value,
          static_cast<std::uint32_t>(signal_result), completed_at_signal });
    if (FAILED(signal_result) || completed_at_signal == ~UINT64{ 0 })
    {
        fail_recording(discovery_capture_failure::synchronization);
        return;
    }
    completion_fence_ = fence;
    completion_value_ = value;
}

void d3d12_action_recorder::poll_completion() noexcept
{
    std::scoped_lock lock(mutex_);
    if (runtime_state_.load(std::memory_order_relaxed) ==
            d3d12_runtime_match_state::waiting_for_completion &&
        runtime_completion_fence_ != nullptr)
    {
        const UINT64 completed = runtime_completion_fence_->GetCompletedValue();
        if (completed == ~UINT64{ 0 })
        {
            runtime_capture_failure_stage_ = d3d12_runtime_capture_failure_stage::fence_completion;
            runtime_capture_failure_hresult_ = DXGI_ERROR_DEVICE_REMOVED;
            fail_runtime_match_locked();
        }
        else if (completed >= runtime_completion_value_)
        {
            ++runtime_completed_pairs_;
            if (runtime_completed_pairs_ == 0)
                ++runtime_completed_pairs_;
            runtime_completed_composition_ = runtime_pending_composition_;
            runtime_completed_composition_.serial = runtime_completed_pairs_;
            runtime_state_.store(d3d12_runtime_match_state::ready, std::memory_order_release);
        }
    }

    if (state_.load(std::memory_order_relaxed) != discovery_capture_state::recording ||
        completion_fence_ == nullptr)
    {
        return;
    }

    const UINT64 completed = completion_fence_->GetCompletedValue();
    if (completed == ~UINT64{ 0 })
    {
        fail_recording(discovery_capture_failure::synchronization);
        return;
    }
    if (completed < completion_value_)
        return;

    append(action_kind::fence_completed, { completion_value_, completed });
    submitted_queue_.Reset();
    completion_fence_.Reset();
    completion_value_ = 0;
    if (state_.load(std::memory_order_relaxed) == discovery_capture_state::failed)
        return;
    if (write_capture(close_result_))
    {
        failure_ = discovery_capture_failure::none;
        if (generic_sweep_active_)
        {
            ++generic_sweep_repetition_;
            if (generic_sweep_repetition_ >= generic_sweep_repetitions)
            {
                generic_sweep_repetition_ = 0;
                ++generic_sweep_target_ordinal_;
            }

            action_count_ = 0;
            capture_compute_root_signature_ = nullptr;
            capture_graphics_root_signature_ = nullptr;
            descriptor_probe_count_ = 0;
            descriptor_probe_overflow_ = false;
            resource_count_ = 0;
            pipeline_count_ = 0;
            meta_command_count_ = 0;
            active_command_list_.store(nullptr, std::memory_order_release);
            active_command_list4_.store(nullptr, std::memory_order_release);
            closed_command_list_ = nullptr;
            close_result_ = S_OK;
            generic_sweep_frame_open_ = false;
            generic_sweep_waiting_for_present_ = true;
            if (generic_sweep_target_ordinal_ >= generic_sweep_maximum_command_lists)
            {
                generic_sweep_active_ = false;
                generic_sweep_waiting_for_present_ = false;
                state_.store(discovery_capture_state::captured, std::memory_order_release);
            }
            else
            {
                state_.store(discovery_capture_state::armed, std::memory_order_release);
            }
        }
        else
        {
            state_.store(discovery_capture_state::captured, std::memory_order_release);
        }
    }
    else
    {
        failure_ = discovery_capture_failure::output_write;
        state_.store(discovery_capture_state::failed, std::memory_order_release);
    }
}



} // namespace twinmeleon
