#include "d3d12_action_recorder_internal.hpp"
#include "d3d12_action_hook_state.hpp"
#include "d3d12_provisional_anchor.hpp"
#include "../diagnostics/runtime_cost_probe.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

namespace twinmeleon
{

d3d12_runtime_observation d3d12_action_recorder::observe_runtime_action_before(
    ID3D12GraphicsCommandList *command_list,
    d3d12_runtime_action_kind kind,
    std::span<const std::uint64_t> values,
    ID3D12Resource *capture_source,
    D3D12_RESOURCE_STATES capture_source_state) noexcept
{
    if (!observation_enabled_.load(std::memory_order_acquire) ||
        command_list == nullptr || kind == d3d12_runtime_action_kind::other)
        return d3d12_runtime_observation::none;

    const d3d12_runtime_match_state snapshot = runtime_state_.load(std::memory_order_acquire);
    runtime_cost_probe cost(runtime_cost_stage::match, true);
    if (snapshot == d3d12_runtime_match_state::selecting_bundle)
    {
        std::scoped_lock lock(mutex_);
        if (runtime_state_.load(std::memory_order_relaxed) ==
            d3d12_runtime_match_state::selecting_bundle)
        {
            ++runtime_observed_actions_;
            if (kind == d3d12_runtime_action_kind::clear_uav_float)
                ++runtime_observed_clear_uav_float_;
            runtime_bundle_selector_.observe(
                reinterpret_cast<std::uintptr_t>(command_list),
                kind,
                values,
                reinterpret_cast<std::uintptr_t>(capture_source),
                runtime_present_width_,
                runtime_present_height_);
        }
        return d3d12_runtime_observation::none;
    }
    if (snapshot == d3d12_runtime_match_state::matched_waiting_for_close)
    {
        std::scoped_lock lock(mutex_);
        if (runtime_state_.load(std::memory_order_relaxed) ==
                d3d12_runtime_match_state::matched_waiting_for_close &&
            runtime_command_list_.load(std::memory_order_relaxed) != command_list)
        {
            ++runtime_foreign_command_list_actions_;
            if (runtime_relation_token_matches_locked(0, kind, values, capture_source))
                ++runtime_foreign_command_list_candidate_starts_;
        }
        return d3d12_runtime_observation::none;
    }
    if (snapshot != d3d12_runtime_match_state::seeking &&
        snapshot != d3d12_runtime_match_state::matching)
    {
        return d3d12_runtime_observation::none;
    }
    if (snapshot == d3d12_runtime_match_state::seeking)
    {
        const d3d12_runtime_token *first = runtime_preset_.token(0);
        const bool transition_lookback = runtime_preset_.capture_a_uses_lookback_selector() &&
            kind == d3d12_runtime_action_kind::transition_barrier &&
            capture_source != nullptr;
        if ((first == nullptr || first->kind != kind) && !transition_lookback)
            return d3d12_runtime_observation::none;
    }

    std::scoped_lock lock(mutex_);
    d3d12_runtime_match_state state = runtime_state_.load(std::memory_order_relaxed);
    if (state != d3d12_runtime_match_state::seeking && state != d3d12_runtime_match_state::matching)
        return d3d12_runtime_observation::none;

    ++runtime_observed_actions_;
    if (state == d3d12_runtime_match_state::matching &&
        runtime_command_list_.load(std::memory_order_relaxed) == command_list &&
        runtime_matcher_.state() == runtime_cluster_state::seeking_next_cluster &&
        can_reselect_input_anchor(runtime_preset_, runtime_matcher_.next_token()) &&
        kind == d3d12_runtime_action_kind::transition_barrier && capture_source != nullptr)
    {
        d3d12_runtime_preferred_score score;
        if (runtime_preset_.matches(0, kind, values,
                runtime_present_width_, runtime_present_height_, &score) &&
            runtime_preset_.preferred_score_passes(0, score, true))
        {
            if (uses_descriptor_input_origin(runtime_preset_))
            {
                if (!runtime_input_origins_.remember(capture_source, score,
                        static_cast<std::uint32_t>(capture_source_state)))
                    ++runtime_relation_probe_[12];
            }
            else if (runtime_candidate_wins(score, runtime_provisional_anchor_score_,
                {runtime_candidate_phase::provisional, runtime_candidate_phase::provisional,
                    runtime_candidate_tie::take_later}))
            {
            // No pixels have been saved yet. Keep the strongest state-bearing
            // origin instead of letting the first unrelated barrier monopolize A.
            runtime_a_source_ = capture_source;
            runtime_b_source_ = capture_source;
            runtime_a_source_state_ = capture_source_state;
            runtime_b_source_state_ = capture_source_state;
            runtime_relation_resources_[runtime_preset_.resource_role(0)] = capture_source;
            if (runtime_occurrence_pending_probe_active_)
            {
                auto &probe = runtime_occurrence_pending_probe_;
                probe.preferred_score = probe.preferred_score -
                    runtime_provisional_anchor_score_.score + score.score;
                probe.preferred_maximum = probe.preferred_maximum -
                    runtime_provisional_anchor_score_.maximum + score.maximum;
                const auto desc = capture_source->GetDesc();
                probe.a_resource = reinterpret_cast<std::uintptr_t>(capture_source);
                probe.a_width = desc.Width;
                probe.a_height = desc.Height;
                probe.a_format = static_cast<std::uint32_t>(desc.Format);
                probe.a_flags = static_cast<std::uint32_t>(desc.Flags);
                probe.a_state = static_cast<std::uint32_t>(capture_source_state);
            }
            runtime_provisional_anchor_score_ = score;
            ++runtime_relation_probe_[0];
            }
        }
    }
    if (kind == d3d12_runtime_action_kind::clear_uav_float)
        ++runtime_observed_clear_uav_float_;
    if (state == d3d12_runtime_match_state::matching &&
        kind == d3d12_runtime_action_kind::dispatch &&
        runtime_command_list_.load(std::memory_order_relaxed) == command_list &&
        runtime_occurrence_last_matched_pipeline_ != 0)
    {
        const d3d12_runtime_token *next = runtime_preset_.token(runtime_matcher_.next_token());
        const runtime_command_restore_state *command_state =
            runtime_restore_state_locked(command_list, false);
        const std::uintptr_t current_pipeline = command_state != nullptr
            ? reinterpret_cast<std::uintptr_t>(command_state->pipeline_state.Get())
            : 0;
        if (next != nullptr &&
            next->kind == d3d12_runtime_action_kind::set_descriptor_heaps &&
            current_pipeline != 0 &&
            current_pipeline != runtime_occurrence_last_matched_pipeline_)
        {
            ++runtime_interleaved_dispatch_skips_;
            return d3d12_runtime_observation::none;
        }
    }
    if (state == d3d12_runtime_match_state::seeking)
    {
        const d3d12_runtime_token *first = runtime_preset_.token(0);
        if (first != nullptr && first->kind == kind)
        {
            ++runtime_first_kind_observations_;
            if (!runtime_relation_token_matches_locked(0, kind, values, capture_source))
            {
                ++runtime_first_token_rejections_;
                runtime_last_first_token_values_hash_ = values.empty()
                    ? 0
                    : fnv1a(values.data(), values.size_bytes());
                if (first->value_count == 11 && values.size() == 11 &&
                    values[0] == first->values[0] && values[5] == first->values[5] &&
                    values[6] == first->values[6] && values[8] == first->values[8] &&
                    values[9] == first->values[9])
                {
                    ++runtime_first_near_observations_;
                    std::copy_n(values.begin(), 11, runtime_last_first_near_values_.begin());
                }
            }
        }
    }

    if (state == d3d12_runtime_match_state::seeking &&
        runtime_preset_.capture_a_uses_lookback_selector() &&
        kind == d3d12_runtime_action_kind::transition_barrier &&
        capture_source != nullptr &&
        !runtime_relation_token_matches_locked(0, kind, values, capture_source))
    {
        record_runtime_transition_lookback_locked(command_list, capture_source, values);
    }

    const d3d12_runtime_token *a_boundary =
        runtime_preset_.token(runtime_preset_.capture_a_index());
    const bool deferred_dispatch_a = a_boundary != nullptr &&
        a_boundary->kind == d3d12_runtime_action_kind::dispatch &&
        runtime_preset_.capture_a_resource_index() < runtime_preset_.capture_a_index();
    auto bind_resource = [&](std::size_t index) noexcept {
        if (capture_source == nullptr)
            return;
        if (!runtime_preset_.capture_a_uses_lookback_selector() &&
            index == runtime_preset_.capture_a_resource_index())
        {
            runtime_a_source_ = capture_source;
            runtime_a_source_state_ = capture_source_state;
        }
        if (index == runtime_preset_.capture_b_resource_index())
        {
            runtime_b_source_ = capture_source;
            runtime_b_source_state_ = capture_source_state;
        }
    };

    bool capture_a_after_call = false;
    auto capture_a = [&](std::size_t index) noexcept -> bool {
        if (index != runtime_preset_.capture_a_index())
            return true;
        if (!runtime_occurrences_.captures_candidate(runtime_occurrence_current_ordinal_,
                runtime_preset_.scores_live_occurrences(), deferred_dispatch_a))
            return true;
        runtime_capture_failure_action_ = static_cast<std::uint32_t>(index);
        if (!runtime_occurrences_.discovering())
            runtime_jitter_source_.freeze(command_list,generic_dxgi_present_calls_,d3d12_jitter_commands());
        if (runtime_a_source_ == nullptr)
        {
            runtime_capture_failure_stage_ = d3d12_runtime_capture_failure_stage::missing_source;
            runtime_capture_failure_hresult_ = E_POINTER;
            return false;
        }
        // Only a transition of A itself changes A's synchronization/state: copy
        // after that transition. If the anchor transitions a different output,
        // preserve A's own recorded state and copy before the output transition.
        if (kind == d3d12_runtime_action_kind::transition_barrier && values.size() == 11 &&
            capture_source == runtime_a_source_.Get())
        {
            runtime_a_source_state_ = static_cast<D3D12_RESOURCE_STATES>(values[9]);
            capture_a_after_call = true;
            return true;
        }
        return ensure_runtime_surface(
                runtime_a_source_.Get(),
                nullptr,
                runtime_a_resource_,
                runtime_a_surface_desc_) &&
            copy_runtime_surface(
                command_list,
                runtime_a_resource_.Get(),
                runtime_a_source_.Get(),
                runtime_a_source_state_);
    };

    const auto clear_candidate_resources = [&]() noexcept {
        runtime_command_list_.store(nullptr, std::memory_order_release);
        runtime_a_source_.Reset();
        runtime_b_source_.Reset();
        clear_runtime_relation_roles_locked();
        runtime_cluster_a_source_snapshot_.Reset();
        runtime_cluster_b_source_snapshot_.Reset();
        for (Microsoft::WRL::ComPtr<ID3D12Resource> &resource :
            runtime_cluster_relation_resources_snapshot_)
        {
            resource.Reset();
        }
        runtime_cluster_a_source_state_snapshot_ = D3D12_RESOURCE_STATE_COMMON;
        runtime_cluster_b_source_state_snapshot_ = D3D12_RESOURCE_STATE_COMMON;
        runtime_cluster_probe_snapshot_ = {};
        runtime_candidate_lookback_sequence_ = 0;
    };
    const auto begin_candidate = [&]() noexcept {
        clear_candidate_resources();
        if (runtime_occurrence_command_list_.load(std::memory_order_relaxed) != command_list)
        {
            runtime_occurrence_command_list_.store(command_list, std::memory_order_release);
            runtime_occurrences_.begin_scope();
        }
        const std::uint32_t ordinal = runtime_occurrences_.begin_candidate();
        runtime_occurrence_current_ordinal_ = ordinal;
        runtime_occurrence_pending_probe_ = {};
        runtime_occurrence_pending_probe_active_ = false;
        if (runtime_occurrences_.discovering() || runtime_preset_.scores_live_occurrences())
        {
            runtime_occurrence_pending_probe_active_ = true;
            runtime_occurrence_pending_probe_.ordinal = ordinal;
        }
        if (!runtime_occurrences_.observes_start())
            return false;
        if (runtime_occurrences_.captures_candidate(ordinal,
                runtime_preset_.scores_live_occurrences(), deferred_dispatch_a))
            ++runtime_occurrence_selected_starts_;
        runtime_probe_a_transition_count_ = 0;
        runtime_probe_a_action_reference_count_ = 0;
        if (runtime_preset_.capture_a_uses_lookback_selector())
        {
            if (!bind_runtime_a_from_lookback_locked(command_list))
            {
                ++runtime_lookback_bind_failures_;
                if (!runtime_occurrences_.discovering())
                    ++runtime_occurrence_selected_lookback_failures_;
                return false;
            }
        }
        runtime_command_list_.store(command_list, std::memory_order_release);
        return true;
    };
    const auto begin_cluster_attempt = [&](std::size_t) noexcept {
        runtime_cluster_a_source_snapshot_ = runtime_a_source_;
        runtime_cluster_b_source_snapshot_ = runtime_b_source_;
        runtime_cluster_relation_resources_snapshot_ = runtime_relation_resources_;
        runtime_cluster_a_source_state_snapshot_ = runtime_a_source_state_;
        runtime_cluster_b_source_state_snapshot_ = runtime_b_source_state_;
        runtime_cluster_probe_snapshot_ = runtime_occurrence_pending_probe_;
    };
    const auto reject_cluster_attempt = [&](std::size_t) noexcept {
        runtime_a_source_ = runtime_cluster_a_source_snapshot_;
        runtime_b_source_ = runtime_cluster_b_source_snapshot_;
        runtime_relation_resources_ = runtime_cluster_relation_resources_snapshot_;
        runtime_a_source_state_ = runtime_cluster_a_source_state_snapshot_;
        runtime_b_source_state_ = runtime_cluster_b_source_state_snapshot_;
        runtime_occurrence_pending_probe_ = runtime_cluster_probe_snapshot_;
    };
    const auto reject_candidate = [&]() noexcept {
        if (!runtime_occurrences_.discovering() &&
            (deferred_dispatch_a ||
             runtime_occurrence_current_ordinal_ == runtime_occurrences_.selected_ordinal()))
        {
            ++runtime_occurrence_selected_rejections_;
            runtime_occurrence_last_selected_rejected_token_ =
                static_cast<std::uint32_t>(runtime_matcher_.last_rejected_token());
            runtime_occurrence_last_selected_rejected_kind_ = kind;
            runtime_occurrence_last_selected_rejected_same_a_ =
                capture_source != nullptr && capture_source == runtime_a_source_.Get();
            if (kind == d3d12_runtime_action_kind::dispatch && values.size() >= 3)
            {
                runtime_occurrence_last_selected_rejected_dispatch_ = {
                    static_cast<std::uint32_t>(values[0]),
                    static_cast<std::uint32_t>(values[1]),
                    static_cast<std::uint32_t>(values[2]),
                };
                const runtime_command_restore_state *command_state =
                    runtime_restore_state_locked(command_list, false);
                runtime_occurrence_last_selected_rejected_pipeline_ = command_state != nullptr
                    ? reinterpret_cast<std::uintptr_t>(command_state->pipeline_state.Get())
                    : 0;
            }
        }
        if (runtime_occurrence_pending_probe_active_)
        {
            runtime_occurrence_pending_probe_ = {};
            runtime_occurrence_pending_probe_active_ = false;
        }
        runtime_occurrence_current_ordinal_ = UINT32_MAX;
        clear_candidate_resources();
    };

    const auto capture_boundary_safe = [&](std::size_t index) noexcept {
        const bool direct_a_resource = !runtime_preset_.capture_a_uses_lookback_selector() &&
            index == runtime_preset_.capture_a_resource_index();
        const bool b_resource = index == runtime_preset_.capture_b_resource_index();
        const bool b_capture_transition = index == runtime_preset_.capture_b_index() &&
            capture_source != nullptr && capture_source == runtime_b_source_.Get();
        if ((!direct_a_resource && !b_resource && !b_capture_transition) ||
            valid_runtime_capture_boundary(kind, values, capture_source))
        {
            return true;
        }
        runtime_capture_failure_action_ = static_cast<std::uint32_t>(index);
        runtime_capture_failure_stage_ =
            d3d12_runtime_capture_failure_stage::invalid_source_description;
        runtime_capture_failure_hresult_ = E_INVALIDARG;
        return false;
    };

    if (state == d3d12_runtime_match_state::matching &&
        runtime_command_list_.load(std::memory_order_relaxed) != command_list)
    {
        ++runtime_foreign_command_list_actions_;
        if (runtime_relation_token_matches_locked(0, kind, values, capture_source))
            ++runtime_foreign_command_list_candidate_starts_;
        return d3d12_runtime_observation::none;
    }
    if (state == d3d12_runtime_match_state::matching &&
        runtime_matcher_.state() == runtime_cluster_state::seeking_next_cluster &&
        runtime_preset_.capture_a_uses_lookback_selector() &&
        runtime_preset_.scores_live_occurrences())
    {
        const d3d12_runtime_token *first = runtime_preset_.token(0);
        if (first != nullptr && first->kind == kind && capture_source != nullptr &&
            first->resource_role != d3d12_runtime_token::no_resource_role &&
            runtime_relation_resources_[first->resource_role].Get() != capture_source)
        {
            d3d12_runtime_preferred_score score;
            if (runtime_preset_.matches(0, kind, values,
                    runtime_present_width_, runtime_present_height_, &score) &&
                runtime_preset_.preferred_score_passes(0, score, true) &&
                runtime_replace_unfinished_candidate(runtime_matcher_, score,
                    runtime_provisional_anchor_score_, {}, clear_candidate_resources))
            {
                // A stronger start may replace an unfinished candidate on
                // this same list; equal scores retain their original order.
                ++runtime_superior_candidate_starts_;
            }
        }
    }

    if (runtime_deferred_relation_role_ != d3d12_runtime_token::no_resource_role &&
        runtime_matcher_.state() == runtime_cluster_state::seeking_next_cluster &&
        runtime_matcher_.next_token() == runtime_deferred_relation_next_token_ &&
        capture_source != nullptr &&
        runtime_relation_token_matches_locked(runtime_deferred_relation_source_token_,
            kind, values, capture_source))
    {
        // A one-token cluster can occur repeatedly for different resources.
        // Retain each matching identity until the next cluster identifies the
        // resource that actually continues through the declared relation.
        runtime_deferred_relation_candidates_.add(capture_source);
    }

    d3d12_runtime_preferred_score matched_preferred_score;
    std::size_t matched_preferred_token = 0;
    bool matched_preferred_resource = false;
    Microsoft::WRL::ComPtr<ID3D12Resource> matched_descriptor_resource;
    const d3d12_input_origins<Microsoft::WRL::ComPtr<ID3D12Resource>>::entry *matched_origin = nullptr;
    ID3D12Resource *matched_relation_resource = capture_source;
    const runtime_cluster_result result = runtime_matcher_.observe(
        runtime_preset_.action_count(),
        [&](std::size_t index) noexcept { return runtime_preset_.is_cluster_start(index); },
        [&](std::size_t index) noexcept {
            matched_preferred_token = index;
            matched_preferred_score = {};
            matched_preferred_resource = false;
            matched_descriptor_resource.Reset();
            matched_origin = nullptr;
            matched_relation_resource = capture_source;
            const auto *token = runtime_preset_.token(index);
            if (token != nullptr && token->uav_root != UINT32_MAX)
            {
                if (kind != d3d12_runtime_action_kind::dispatch)
                    return false;
                const auto missing_uav = [&](std::size_t reason) noexcept {
                    ++runtime_uav_relation_missing_;
                    ++runtime_relation_probe_[reason];
                    return false;
                };
                const auto *restore = runtime_restore_state_locked(command_list, false);
                if (restore == nullptr || token->uav_root >= restore->compute_root_bindings.size())
                    return missing_uav(3);
                const auto &binding = restore->compute_root_bindings[token->uav_root];
                if (binding.kind != runtime_compute_root_binding_kind::descriptor_table)
                    return missing_uav(4);
                std::scoped_lock descriptor_lock(descriptor_mutex_);
                std::uint32_t base = 0;
                const auto *heap = descriptor_heap_for_gpu_locked(binding.descriptor_table, base);
                if (heap == nullptr || base >= heap->descriptor_count ||
                    token->uav_offset >= heap->descriptor_count - base)
                    return missing_uav(5);
                const D3D12_CPU_DESCRIPTOR_HANDLE cpu = {heap->cpu_start +
                    (static_cast<std::size_t>(base) + token->uav_offset) * heap->increment};
                if (descriptor_kind_locked(cpu) != token->descriptor_view_kind)
                    return missing_uav(6);
                matched_descriptor_resource = descriptor_resource_locked(cpu);
                matched_relation_resource = matched_descriptor_resource.Get();
                if (matched_relation_resource == nullptr)
                    return missing_uav(7);
                ++runtime_relation_probe_[1];
                if (uses_descriptor_input_origin(runtime_preset_) &&
                    index == runtime_preset_.capture_a_index())
                {
                    matched_origin = runtime_input_origins_.find(matched_descriptor_resource);
                    if (matched_origin == nullptr) { ++runtime_relation_probe_[13]; return false; }
                    if (!valid_runtime_capture_source_desc(matched_descriptor_resource->GetDesc()))
                        return false;
                    // Identity comes from the observed SRV, not the best-looking
                    // texture. A matching state-bearing origin must already exist.
                    return runtime_preset_.matches(index,kind,values,
                        runtime_present_width_,runtime_present_height_,&matched_preferred_score) &&
                        runtime_preset_.preferred_score_passes(index,matched_preferred_score,true);
                }
                const auto role = token->resource_role;
                if (role != d3d12_runtime_token::no_resource_role &&
                    runtime_relation_resources_[role] != nullptr &&
                    runtime_relation_resources_[role].Get() != matched_relation_resource)
                {
                    ++runtime_relation_probe_[2];
                    const auto origin = runtime_relation_resources_[role]->GetDesc();
                    const auto output = matched_relation_resource->GetDesc();
                    runtime_relation_probe_[8] = origin.Width;
                    runtime_relation_probe_[9] = origin.Height;
                    runtime_relation_probe_[10] = output.Width;
                    runtime_relation_probe_[11] = output.Height;
                }
            }
            if (index == runtime_deferred_relation_next_token_ &&
                (runtime_deferred_relation_candidates_.overflowed() ||
                    !runtime_deferred_relation_candidates_.contains(capture_source)))
            {
                return false;
            }
            return runtime_relation_token_matches_locked(
                index,
                kind,
                values,
                matched_relation_resource,
                &matched_preferred_score,
                &matched_preferred_resource,
                index < runtime_matcher_.next_token());
        },
        begin_candidate,
        begin_cluster_attempt,
        [&](std::size_t index) noexcept {
            if (matched_origin != nullptr)
            {
                runtime_a_source_ = matched_origin->resource;
                runtime_b_source_ = matched_origin->resource;
                runtime_a_source_state_ = static_cast<D3D12_RESOURCE_STATES>(matched_origin->state);
                runtime_b_source_state_ = runtime_a_source_state_;
                runtime_relation_resources_[runtime_preset_.resource_role(index)] = matched_origin->resource;
                if (runtime_occurrence_pending_probe_active_)
                {
                    auto &probe = runtime_occurrence_pending_probe_;
                    probe.preferred_score = probe.preferred_score -
                        runtime_provisional_anchor_score_.score + matched_origin->score.score;
                    probe.preferred_maximum = probe.preferred_maximum -
                        runtime_provisional_anchor_score_.maximum + matched_origin->score.maximum;
                    const auto desc = runtime_a_source_->GetDesc();
                    probe.a_resource = reinterpret_cast<std::uintptr_t>(runtime_a_source_.Get());
                    probe.a_width = desc.Width; probe.a_height = desc.Height;
                    probe.a_format = static_cast<std::uint32_t>(desc.Format);
                    probe.a_flags = static_cast<std::uint32_t>(desc.Flags);
                    probe.a_state = matched_origin->state;
                }
                runtime_provisional_anchor_score_ = matched_origin->score;
                ++runtime_relation_probe_[0];
            }
            if (!capture_boundary_safe(index))
                return runtime_token_acceptance::capture_failed;
            if (!runtime_occurrences_.discovering() &&
                kind == d3d12_runtime_action_kind::dispatch && values.size() >= 3)
            {
                runtime_occurrence_last_matched_dispatch_ = {
                    static_cast<std::uint32_t>(values[0]),
                    static_cast<std::uint32_t>(values[1]),
                    static_cast<std::uint32_t>(values[2]),
                };
                const runtime_command_restore_state *command_state =
                    runtime_restore_state_locked(command_list, false);
                runtime_occurrence_last_matched_pipeline_ = command_state != nullptr
                    ? reinterpret_cast<std::uintptr_t>(command_state->pipeline_state.Get())
                    : 0;
            }
            const d3d12_runtime_token *current_token = runtime_preset_.token(index);
            if (current_token != nullptr && current_token->uav_root != UINT32_MAX)
                ++runtime_uav_relation_bindings_;
            const d3d12_runtime_token *following_token = runtime_preset_.token(index + 1);
            const bool defer_relation =
                current_token != nullptr && following_token != nullptr &&
                current_token->uav_root == UINT32_MAX &&
                current_token->resource_role != d3d12_runtime_token::no_resource_role &&
                current_token->resource_role == following_token->resource_role &&
                current_token->resource_role_mode == runtime_condition_mode::required &&
                following_token->resource_role_mode == runtime_condition_mode::required &&
                runtime_preset_.is_cluster_start(index + 1) &&
                index != runtime_preset_.capture_a_resource_index() &&
                index != runtime_preset_.capture_b_resource_index() &&
                runtime_deferred_relation_role_ == d3d12_runtime_token::no_resource_role &&
                runtime_relation_resources_[current_token->resource_role] == nullptr &&
                capture_source != nullptr;
            if (defer_relation)
            {
                runtime_deferred_relation_role_ = current_token->resource_role;
                runtime_deferred_relation_source_token_ = index;
                runtime_deferred_relation_next_token_ = index + 1;
                runtime_deferred_relation_candidates_.add(capture_source);
            }
            else
            {
                bind_runtime_relation_role_locked(index, matched_relation_resource);
            }
            bind_resource(index);
            if (index == 0)
            {
                runtime_provisional_anchor_score_ = matched_preferred_score;
                if (uses_descriptor_input_origin(runtime_preset_) && capture_source != nullptr &&
                    !runtime_input_origins_.remember(capture_source, matched_preferred_score,
                        static_cast<std::uint32_t>(capture_source_state)))
                    ++runtime_relation_probe_[12];
            }
            if (runtime_occurrence_pending_probe_active_)
            {
                const d3d12_runtime_token *token = runtime_preset_.token(index);
                auto &probe = runtime_occurrence_pending_probe_;
                probe.preferred_score += matched_preferred_score.score;
                probe.preferred_maximum += matched_preferred_score.maximum;
                if (token != nullptr &&
                    token->resource_role_mode == runtime_condition_mode::preferred)
                {
                    probe.preferred_maximum += 100;
                    if (matched_preferred_resource)
                        probe.preferred_score += 100;
                }
            }
            const bool occurrence_a_binding_point =
                (runtime_preset_.capture_a_uses_lookback_selector() && index == 0) ||
                (!runtime_preset_.capture_a_uses_lookback_selector() &&
                    index == runtime_preset_.capture_a_resource_index());
            if (runtime_occurrences_.discovering())
            {
                if (occurrence_a_binding_point &&
                    runtime_occurrence_pending_probe_active_ &&
                    runtime_a_source_ != nullptr)
                {
                    auto &probe = runtime_occurrence_pending_probe_;
                    const D3D12_RESOURCE_DESC desc = runtime_a_source_->GetDesc();
                    probe.a_resource = reinterpret_cast<std::uintptr_t>(runtime_a_source_.Get());
                    probe.a_width = desc.Width;
                    probe.a_height = desc.Height;
                    probe.a_format = static_cast<std::uint32_t>(desc.Format);
                    probe.a_flags = static_cast<std::uint32_t>(desc.Flags);
                    probe.a_state = static_cast<std::uint32_t>(runtime_a_source_state_);
                }
            }
            else if (occurrence_a_binding_point && runtime_occurrences_.captures_candidate(
                    runtime_occurrence_current_ordinal_,
                    runtime_preset_.scores_live_occurrences(), deferred_dispatch_a))
            {
                if (runtime_a_source_ == nullptr)
                    return runtime_token_acceptance::capture_failed;
            }
            return capture_a(index) ? runtime_token_acceptance::accepted
                                    : runtime_token_acceptance::capture_failed;
        },
        reject_cluster_attempt,
        reject_candidate,
        [&]() noexcept {
            auto score = matched_preferred_score;
            // Relation evidence belongs to the same score as field evidence.
            const auto *token = runtime_preset_.token(matched_preferred_token);
            if (token != nullptr && token->resource_role_mode == runtime_condition_mode::preferred)
            {
                score.maximum += 100;
                score.score += matched_preferred_resource ? 100U : 0U;
            }
            return score;
        },
        [&](std::size_t index) noexcept {
            // DX12 bindings carry state-bearing resource identities, unlike
            // DX11 output extents. Only an unconsumed metadata role may change;
            // copy/barrier and descriptor-origin boundaries retain their facts.
            const auto *token = runtime_preset_.token(index);
            return runtime_preset_.scores_live_occurrences() && token != nullptr &&
                token->uav_root == UINT32_MAX &&
                index != runtime_preset_.capture_a_index() &&
                index != runtime_preset_.capture_a_resource_index() &&
                index != runtime_preset_.capture_b_resource_index() &&
                runtime_deferred_relation_role_ == d3d12_runtime_token::no_resource_role &&
                (token->resource_role == d3d12_runtime_token::no_resource_role ||
                    runtime_cluster_relation_resources_snapshot_[token->resource_role] == nullptr);
        });

    if ((result.outcome == runtime_cluster_outcome::cluster_completed ||
         result.outcome == runtime_cluster_outcome::candidate_completed) &&
        runtime_deferred_relation_role_ != d3d12_runtime_token::no_resource_role &&
        runtime_relation_resources_[runtime_deferred_relation_role_] != nullptr &&
        (result.outcome == runtime_cluster_outcome::candidate_completed ||
            runtime_matcher_.next_token() > runtime_deferred_relation_next_token_))
    {
        runtime_deferred_relation_candidates_.clear();
        runtime_deferred_relation_source_token_ = d3d12_runtime_preset::maximum_actions;
        runtime_deferred_relation_next_token_ = d3d12_runtime_preset::maximum_actions;
        runtime_deferred_relation_role_ = d3d12_runtime_token::no_resource_role;
    }

    if (result.rejected_token != runtime_cluster_result::no_token)
    {
        runtime_last_rejected_kind_ = kind;
        runtime_last_rejected_value_count_ =
            static_cast<std::uint32_t>(std::min(values.size(), runtime_last_rejected_values_.size()));
        runtime_last_rejected_values_.fill(0);
        std::copy_n(
            values.begin(), runtime_last_rejected_value_count_, runtime_last_rejected_values_.begin());
    }

    if (result.outcome == runtime_cluster_outcome::invalid_configuration)
    {
        runtime_capture_failure_stage_ = d3d12_runtime_capture_failure_stage::invalid_preset;
        runtime_capture_failure_hresult_ = E_INVALIDARG;
        fail_runtime_match_locked();
        return d3d12_runtime_observation::none;
    }
    if (result.acceptance == runtime_token_acceptance::capture_failed)
    {
        // capture_a is the only capture performed by the token-acceptance callback.
        // All of its fallible checks complete before copy_runtime_surface emits GPU
        // commands, and runtime_cluster_matcher has already rejected and cleared the
        // candidate. Keep the diagnostic failure details, but continue seeking instead
        // of turning an unsuitable transient resource into a process-lifetime failure.
        runtime_state_.store(d3d12_runtime_match_state::seeking, std::memory_order_release);
        return d3d12_runtime_observation::none;
    }
    if (result.outcome == runtime_cluster_outcome::candidate_completed)
    {
        if (!runtime_required_conditions_pass_locked(command_list))
        {
            ++runtime_required_condition_failures_;
            clear_candidate_resources();
            runtime_state_.store(
                d3d12_runtime_match_state::seeking,
                std::memory_order_release);
            return d3d12_runtime_observation::none;
        }
        if (runtime_occurrences_.discovering())
        {
            ++runtime_probe_complete_matches_;
            if (runtime_occurrence_pending_probe_active_ &&
                runtime_candidate_rankable(true,
                    runtime_occurrence_pending_probe_.a_width,
                    runtime_occurrence_pending_probe_.a_height))
            {
                if (runtime_b_source_ != nullptr)
                {
                    const D3D12_RESOURCE_DESC desc = runtime_b_source_->GetDesc();
                    runtime_occurrence_pending_probe_.b_resource =
                        reinterpret_cast<std::uintptr_t>(runtime_b_source_.Get());
                    runtime_occurrence_pending_probe_.b_width = desc.Width;
                    runtime_occurrence_pending_probe_.b_height = desc.Height;
                    runtime_occurrence_pending_probe_.b_format =
                        static_cast<std::uint32_t>(desc.Format);
                    runtime_occurrence_pending_probe_.b_flags =
                        static_cast<std::uint32_t>(desc.Flags);
                    runtime_occurrence_pending_probe_.b_state =
                        static_cast<std::uint32_t>(runtime_b_source_state_);
                }
                runtime_occurrence_pending_probe_.completed = true;
                runtime_occurrences_.record_completed(runtime_occurrence_pending_probe_);
            }
            runtime_occurrence_pending_probe_ = {};
            runtime_occurrence_pending_probe_active_ = false;
            clear_candidate_resources();
            runtime_state_.store(
                d3d12_runtime_match_state::seeking,
                std::memory_order_release);
            return d3d12_runtime_observation::none;
        }
        const std::uint32_t live_score = runtime_occurrence_score(
            runtime_occurrence_pending_probe_.preferred_score,
            runtime_occurrence_pending_probe_.preferred_maximum);
        if (runtime_preset_.scores_live_occurrences())
        {
            runtime_occurrence_last_live_score_ = live_score;
        }
        runtime_occurrence_pending_probe_ = {};
        runtime_occurrence_pending_probe_active_ = false;
        if (!runtime_occurrences_.accepts_completed(runtime_occurrence_current_ordinal_,
                live_score, runtime_preset_.scores_live_occurrences(), deferred_dispatch_a))
        {
            // Unselected origins still complete in the same observer stream;
            // they neither copy B nor publish/compose an unintended pair.
            if (runtime_occurrences_.captures_candidate(runtime_occurrence_current_ordinal_,
                    runtime_preset_.scores_live_occurrences(), deferred_dispatch_a))
                ++runtime_occurrence_live_score_rejections_;
            clear_candidate_resources();
            runtime_occurrence_current_ordinal_ = UINT32_MAX;
            runtime_state_.store(
                d3d12_runtime_match_state::seeking,
                std::memory_order_release);
            return d3d12_runtime_observation::none;
        }
        runtime_occurrences_.completed();
        ++runtime_occurrence_selected_completions_;
        runtime_occurrence_current_ordinal_ = UINT32_MAX;
        runtime_state_.store(
            d3d12_runtime_match_state::matched_waiting_for_close,
            std::memory_order_release);
        return capture_a_after_call
            ? d3d12_runtime_observation::capture_a_and_b_after_call
            : d3d12_runtime_observation::capture_b_after_call;
    }
    runtime_state_.store(
        runtime_matcher_.state() == runtime_cluster_state::seeking_candidate
            ? d3d12_runtime_match_state::seeking
            : d3d12_runtime_match_state::matching,
        std::memory_order_release);
    return capture_a_after_call
        ? d3d12_runtime_observation::capture_a_after_call
        : d3d12_runtime_observation::none;
}


void d3d12_action_recorder::note_runtime_after_call_barrier_batch(
    ID3D12GraphicsCommandList *command_list,
    UINT count,
    UINT index,
    const D3D12_RESOURCE_BARRIER *barriers) noexcept
{
    std::scoped_lock lock(mutex_);
    ++runtime_after_call_barrier_batches_;
    runtime_last_after_call_barrier_count_ = count;
    runtime_last_after_call_barrier_index_ = index;
    runtime_pending_barrier_batch_probe_ = {};
    if (command_list == nullptr || barriers == nullptr || index >= count)
        return;

    auto resource_for = [](const D3D12_RESOURCE_BARRIER &barrier) noexcept {
        if (barrier.Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)
            return barrier.Transition.pResource;
        if (barrier.Type == D3D12_RESOURCE_BARRIER_TYPE_UAV)
            return barrier.UAV.pResource;
        return static_cast<ID3D12Resource *>(nullptr);
    };

    d3d12_runtime_barrier_batch_probe probe;
    probe.valid = true;
    probe.count = count;
    probe.capture_index = index;
    probe.capture_type = static_cast<std::uint32_t>(barriers[index].Type);
    ID3D12Resource *const capture_resource = resource_for(barriers[index]);
    probe.capture_resource = reinterpret_cast<std::uintptr_t>(capture_resource);
    probe.capture_is_a = capture_resource != nullptr && capture_resource == runtime_a_source_.Get();
    if (index + 1 < count)
    {
        const D3D12_RESOURCE_BARRIER &next = barriers[index + 1];
        probe.next_type = static_cast<std::uint32_t>(next.Type);
        ID3D12Resource *const next_resource = resource_for(next);
        probe.next_resource = reinterpret_cast<std::uintptr_t>(next_resource);
        probe.next_is_capture_resource =
            capture_resource != nullptr && next_resource == capture_resource;
        probe.next_is_a = next_resource != nullptr && next_resource == runtime_a_source_.Get();
        probe.next_flags = static_cast<std::uint32_t>(next.Flags);
        if (next.Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)
        {
            probe.next_state_before = static_cast<std::uint32_t>(next.Transition.StateBefore);
            probe.next_state_after = static_cast<std::uint32_t>(next.Transition.StateAfter);
        }
    }
    runtime_pending_barrier_batch_probe_.command_list = command_list;
    runtime_pending_barrier_batch_probe_.value = probe;
}

bool d3d12_action_recorder::runtime_barrier_sibling_can_advance(
    d3d12_runtime_action_kind kind) const noexcept
{
    std::scoped_lock lock(mutex_);
    const d3d12_runtime_match_state state = runtime_state_.load(std::memory_order_relaxed);
    if (state == d3d12_runtime_match_state::matched_waiting_for_close)
    {
        ++runtime_barrier_sibling_skips_;
        return false;
    }
    if (state != d3d12_runtime_match_state::matching)
        return true;
    const d3d12_runtime_token *next = runtime_preset_.token(runtime_matcher_.next_token());
    const bool can_advance = next == nullptr || next->kind == kind ||
        (kind == d3d12_runtime_action_kind::transition_barrier &&
            runtime_matcher_.state() == runtime_cluster_state::seeking_next_cluster &&
            can_reselect_input_anchor(runtime_preset_, runtime_matcher_.next_token()));
    if (!can_advance)
        ++runtime_barrier_sibling_skips_;
    return can_advance;
}

UINT d3d12_action_recorder::preferred_runtime_capture_a_barrier_sibling(
    ID3D12GraphicsCommandList *command_list,
    UINT count,
    const D3D12_RESOURCE_BARRIER *barriers) const noexcept
{
    if (command_list == nullptr || barriers == nullptr || count < 2)
        return UINT_MAX;

    std::scoped_lock lock(mutex_);
    if (!runtime_preset_.scores_live_occurrences() ||
        runtime_state_.load(std::memory_order_relaxed) != d3d12_runtime_match_state::matching ||
        runtime_command_list_.load(std::memory_order_relaxed) != command_list ||
        runtime_matcher_.state() != runtime_cluster_state::seeking_next_cluster ||
        runtime_matcher_.next_token() != runtime_preset_.capture_a_resource_index())
    {
        return UINT_MAX;
    }

    UINT best_index = UINT_MAX;
    std::uint32_t best_score = 0;
    std::uint32_t matches = 0;
    for (UINT index = 0; index < count; ++index)
    {
        const D3D12_RESOURCE_BARRIER &barrier = barriers[index];
        if (barrier.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION ||
            barrier.Transition.pResource == nullptr)
            continue;
        std::array<std::uint64_t, 16> values = {};
        std::size_t value_count = append_resource_signature(
            barrier.Transition.pResource, values);
        values[value_count++] = barrier.Transition.Subresource;
        values[value_count++] = static_cast<std::uint64_t>(barrier.Transition.StateBefore);
        values[value_count++] = static_cast<std::uint64_t>(barrier.Transition.StateAfter);
        values[value_count++] = static_cast<std::uint64_t>(barrier.Flags);
        d3d12_runtime_preferred_score score;
        if (!runtime_relation_token_matches_locked(
                runtime_matcher_.next_token(),
                d3d12_runtime_action_kind::transition_barrier,
                std::span<const std::uint64_t>(values.data(), value_count),
                barrier.Transition.pResource,
                &score) || score.maximum == 0)
        {
            continue;
        }
        const std::uint32_t normalized =
            (score.score * 100U + score.maximum / 2U) / score.maximum;
        ++matches;
        if (best_index == UINT_MAX || runtime_candidate_wins(
                {normalized, 100}, {best_score, 100}))
        {
            best_index = index;
            best_score = normalized;
        }
    }
    return matches > 1 ? best_index : UINT_MAX;
}

void d3d12_action_recorder::update_runtime_resource_states_after(
    ID3D12GraphicsCommandList *command_list,
    UINT count,
    const D3D12_RESOURCE_BARRIER *barriers) noexcept
{
    if (barriers == nullptr)
        return;
    std::scoped_lock lock(mutex_);
    auto *restore=runtime_restore_state_locked(command_list,true);
    for (UINT index = 0; index < count; ++index)
    {
        const D3D12_RESOURCE_BARRIER &barrier = barriers[index];
        if (barrier.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)
            continue;
        if(!suppress_device_observation && restore && barrier.Transition.pResource &&
            barrier.Transition.pResource->GetDesc().Dimension==D3D12_RESOURCE_DIMENSION_BUFFER)
        {
            auto &states=restore->buffer_states;
            auto it=std::find_if(states.begin(),states.end(),[&](const auto &v) { return v.first==barrier.Transition.pResource; });
            const UINT value=barrier.Flags==D3D12_RESOURCE_BARRIER_FLAG_NONE?
                static_cast<UINT>(barrier.Transition.StateAfter):UINT_MAX;
            if(it==states.end()) states.emplace_back(barrier.Transition.pResource,value);
            else it->second=value;
        }
        runtime_input_origins_.transition(barrier.Transition.pResource,
            static_cast<std::uint32_t>(barrier.Transition.StateAfter),
            barrier.Transition.Subresource == D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES &&
                barrier.Flags == D3D12_RESOURCE_BARRIER_FLAG_NONE);
        if (barrier.Transition.pResource == runtime_a_source_.Get())
        {
            runtime_a_source_state_ = barrier.Transition.StateAfter;
        }
        if (barrier.Transition.pResource == runtime_b_source_.Get())
        {
            runtime_b_source_state_ = barrier.Transition.StateAfter;
        }
    }
}


void d3d12_action_recorder::record_runtime_transition_lookback_locked(
    ID3D12GraphicsCommandList *command_list,
    ID3D12Resource *resource,
    std::span<const std::uint64_t> values) noexcept
{
    if (command_list == nullptr || resource == nullptr || values.size() < 11 ||
        values[7] != D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES ||
        values[10] != D3D12_RESOURCE_BARRIER_FLAG_NONE)
        return;

    runtime_transition_lookback_context *context = nullptr;
    for (runtime_transition_lookback_context &candidate : runtime_transition_lookback_)
    {
        if (candidate.command_list == command_list)
        {
            context = &candidate;
            break;
        }
    }
    if (context == nullptr)
    {
        for (runtime_transition_lookback_context &candidate : runtime_transition_lookback_)
        {
            if (candidate.command_list == nullptr)
            {
                context = &candidate;
                break;
            }
        }
    }
    if (context == nullptr)
    {
        context = &*std::min_element(
            runtime_transition_lookback_.begin(),
            runtime_transition_lookback_.end(),
            [](const runtime_transition_lookback_context &left,
                const runtime_transition_lookback_context &right) {
                return left.last_used < right.last_used;
            });
        *context = {};
    }
    if (context->command_list == nullptr)
        context->command_list = command_list;

    runtime_transition_lookback_entry &entry = context->entries[context->next_entry];
    entry = {};
    entry.resource = resource;
    entry.descriptor = resource->GetDesc();
    entry.state_after = static_cast<D3D12_RESOURCE_STATES>(values[9]);
    entry.sequence = ++context->next_sequence;
    if (context->next_sequence == 0)
        entry.sequence = ++context->next_sequence;
    context->next_entry = (context->next_entry + 1) % context->entries.size();
    context->entry_count = std::min(context->entry_count + 1, context->entries.size());
    context->last_used = ++runtime_lookback_generation_;
    if (runtime_lookback_generation_ == 0)
        context->last_used = ++runtime_lookback_generation_;
}

bool d3d12_action_recorder::bind_runtime_a_from_lookback_locked(
    ID3D12GraphicsCommandList *command_list) noexcept
{
    const d3d12_runtime_token *output = runtime_preset_.token(
        runtime_preset_.capture_b_resource_index());
    if (command_list == nullptr || output == nullptr ||
        output->kind != d3d12_runtime_action_kind::transition_barrier ||
        output->value_count < 7)
    {
        return false;
    }

    D3D12_RESOURCE_DESC output_descriptor = {};
    output_descriptor.Dimension = static_cast<D3D12_RESOURCE_DIMENSION>(output->values[0]);
    output_descriptor.Width = output->values[1];
    output_descriptor.Height = static_cast<UINT>(output->values[2]);
    if (runtime_preset_.surface_follows_present())
    {
        output_descriptor.Width = runtime_present_width_;
        output_descriptor.Height = runtime_present_height_;
    }
    output_descriptor.DepthOrArraySize = static_cast<UINT16>(output->values[3]);
    output_descriptor.MipLevels = static_cast<UINT16>(output->values[4]);
    output_descriptor.Format = static_cast<DXGI_FORMAT>(output->values[5]);
    output_descriptor.Flags = static_cast<D3D12_RESOURCE_FLAGS>(output->values[6]);
    if (output_descriptor.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        output_descriptor.Width == 0 || output_descriptor.Height == 0 ||
        output_descriptor.Format == DXGI_FORMAT_UNKNOWN)
    {
        return false;
    }

    runtime_transition_lookback_context *context = nullptr;
    for (runtime_transition_lookback_context &candidate : runtime_transition_lookback_)
    {
        if (candidate.command_list == command_list)
        {
            context = &candidate;
            break;
        }
    }
    if (context == nullptr)
        return false;

    const std::uint64_t lookback_limit = runtime_preset_.capture_a_lookback_limit();
    const std::uint64_t first_sequence = context->next_sequence > lookback_limit
        ? context->next_sequence - lookback_limit + 1
        : 1;
    const D3D12_RESOURCE_STATES color_states = static_cast<D3D12_RESOURCE_STATES>(
        D3D12_RESOURCE_STATE_RENDER_TARGET |
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS |
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE |
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    runtime_transition_lookback_entry *selected = nullptr;
    std::uint64_t selected_area = 0;
    for (runtime_transition_lookback_entry &entry : context->entries)
    {
        const D3D12_RESOURCE_DESC &descriptor = entry.descriptor;
        if (entry.resource == nullptr || entry.sequence < first_sequence ||
            !valid_runtime_capture_source_desc(descriptor) ||
            descriptor.Format != output_descriptor.Format || descriptor.Width == 0 ||
            descriptor.Height == 0 || descriptor.Width > output_descriptor.Width ||
            descriptor.Height > output_descriptor.Height ||
            (entry.state_after & color_states) == 0)
        {
            continue;
        }
        const long double left = static_cast<long double>(descriptor.Width) *
            static_cast<long double>(output_descriptor.Height);
        const long double right = static_cast<long double>(descriptor.Height) *
            static_cast<long double>(output_descriptor.Width);
        const long double scale = std::max(left, right);
        if (scale == 0.0L || std::abs(left - right) * 100.0L > scale)
            continue;

        const std::uint64_t area = descriptor.Width * descriptor.Height;
        if (selected == nullptr || area > selected_area ||
            (area == selected_area && entry.sequence > selected->sequence))
        {
            selected = &entry;
            selected_area = area;
        }
    }
    if (selected == nullptr)
        return false;

    runtime_a_source_ = selected->resource;
    runtime_a_source_state_ = selected->state_after;
    runtime_probe_a_width_ = selected->descriptor.Width;
    runtime_probe_a_height_ = selected->descriptor.Height;
    runtime_probe_a_format_ = static_cast<std::uint32_t>(selected->descriptor.Format);
    runtime_probe_a_initial_state_ = selected->state_after;
    runtime_probe_a_final_state_ = selected->state_after;
    runtime_candidate_lookback_sequence_ = context->next_sequence;
    return true;
}

bool d3d12_action_recorder::runtime_required_conditions_pass_locked(
    ID3D12GraphicsCommandList *command_list) noexcept
{
    if (runtime_preset_.condition_count() == 0)
        return true;
    bool has_required_condition = false;
    for (std::size_t index = 0; index < runtime_preset_.condition_count(); ++index)
    {
        const d3d12_runtime_condition *condition = runtime_preset_.condition(index);
        has_required_condition = has_required_condition ||
            (condition != nullptr && condition->mode == runtime_condition_mode::required);
    }
    // Preferred conditions are identification evidence only. They are scored
    // while the bundle is resolved and must never become an implicit runtime
    // gate merely because their diagnostic inputs are unavailable later.
    if (!has_required_condition)
        return true;
    if (command_list == nullptr || runtime_b_source_ == nullptr ||
        runtime_candidate_lookback_sequence_ == 0)
    {
        return false;
    }

    runtime_transition_lookback_context *context = nullptr;
    for (runtime_transition_lookback_context &candidate : runtime_transition_lookback_)
    {
        if (candidate.command_list == command_list)
        {
            context = &candidate;
            break;
        }
    }
    if (context == nullptr)
        return false;

    const D3D12_RESOURCE_DESC output = runtime_b_source_->GetDesc();
    runtime_condition_output_width_ = output.Width;
    runtime_condition_output_height_ = output.Height;
    runtime_condition_upstream_width_ = 0;
    runtime_condition_upstream_height_ = 0;
    if (output.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        output.Width == 0 || output.Height == 0 || output.Format == DXGI_FORMAT_UNKNOWN)
    {
        return false;
    }
    const std::uint64_t limit = runtime_preset_.capture_a_lookback_limit();
    const std::uint64_t first_sequence = runtime_candidate_lookback_sequence_ > limit
        ? runtime_candidate_lookback_sequence_ - limit + 1
        : 1;
    const D3D12_RESOURCE_STATES color_states = static_cast<D3D12_RESOURCE_STATES>(
        D3D12_RESOURCE_STATE_RENDER_TARGET |
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS |
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE |
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    const runtime_transition_lookback_entry *selected = nullptr;
    std::uint64_t selected_area = 0;
    for (const runtime_transition_lookback_entry &entry : context->entries)
    {
        const D3D12_RESOURCE_DESC &descriptor = entry.descriptor;
        if (entry.resource == nullptr || entry.resource.Get() == runtime_b_source_.Get() ||
            entry.sequence < first_sequence ||
            entry.sequence > runtime_candidate_lookback_sequence_ ||
            !valid_runtime_capture_source_desc(descriptor) ||
            descriptor.Format != output.Format || descriptor.Width == 0 ||
            descriptor.Height == 0 || descriptor.Width > output.Width ||
            descriptor.Height > output.Height || (entry.state_after & color_states) == 0)
        {
            continue;
        }
        const long double left = static_cast<long double>(descriptor.Width) *
            static_cast<long double>(output.Height);
        const long double right = static_cast<long double>(descriptor.Height) *
            static_cast<long double>(output.Width);
        const long double scale = std::max(left, right);
        if (scale == 0.0L || std::abs(left - right) * 100.0L > scale)
            continue;
        const std::uint64_t area = descriptor.Width * descriptor.Height;
        if (selected == nullptr || area > selected_area ||
            (area == selected_area && entry.sequence > selected->sequence))
        {
            selected = &entry;
            selected_area = area;
        }
    }

    if (selected != nullptr)
    {
        runtime_condition_upstream_width_ = selected->descriptor.Width;
        runtime_condition_upstream_height_ = selected->descriptor.Height;
    }

    for (std::size_t index = 0; index < runtime_preset_.condition_count(); ++index)
    {
        const d3d12_runtime_condition *condition = runtime_preset_.condition(index);
        if (condition == nullptr || condition->mode == runtime_condition_mode::off)
            continue;
        bool passed = false;
        if (condition->kind ==
                d3d12_runtime_condition_kind::upstream_resource_strictly_smaller &&
            selected != nullptr)
        {
            passed = selected->descriptor.Width < output.Width &&
                selected->descriptor.Height < output.Height;
        }
        if (!passed && condition->mode == runtime_condition_mode::required)
            return false;
    }
    return true;
}

void d3d12_action_recorder::clear_runtime_lookback_locked(
    ID3D12GraphicsCommandList *command_list) noexcept
{
    for (runtime_transition_lookback_context &context : runtime_transition_lookback_)
    {
        if (command_list == nullptr || context.command_list == command_list)
            context = {};
    }
    if (command_list == nullptr)
        runtime_lookback_generation_ = 0;
}

bool d3d12_action_recorder::runtime_relation_token_matches_locked(
    std::size_t index,
    d3d12_runtime_action_kind kind,
    std::span<const std::uint64_t> values,
    ID3D12Resource *resource,
    d3d12_runtime_preferred_score *observed_preferred_score,
    bool *observed_preferred_resource_matches,
    bool provisional_binding) const noexcept
{
    d3d12_runtime_preferred_score preferred_score;
    if (!runtime_preset_.matches(index, kind, values,
            runtime_present_width_, runtime_present_height_, &preferred_score))
        return false;
    const std::uint8_t role = runtime_preset_.resource_role(index);
    const auto &resources = provisional_binding ?
        runtime_cluster_relation_resources_snapshot_ : runtime_relation_resources_;
    const bool resource_matches = role == d3d12_runtime_token::no_resource_role ||
        (resource != nullptr &&
        (resources[role] == nullptr || resources[role].Get() == resource));
    if (!runtime_preset_.preferred_score_passes(
            index, preferred_score, resource_matches))
        return false;
    if (runtime_preset_.resource_role_mode(index) == runtime_condition_mode::required &&
        !resource_matches)
    {
        return false;
    }
    if (observed_preferred_score != nullptr)
        *observed_preferred_score = preferred_score;
    if (observed_preferred_resource_matches != nullptr)
        *observed_preferred_resource_matches = resource_matches;
    return true;
}

void d3d12_action_recorder::bind_runtime_relation_role_locked(
    std::size_t index,
    ID3D12Resource *resource) noexcept
{
    const std::uint8_t role = runtime_preset_.resource_role(index);
    if (role != d3d12_runtime_token::no_resource_role && resource != nullptr &&
        runtime_relation_resources_[role] == nullptr)
    {
        runtime_relation_resources_[role] = resource;
    }
}

void d3d12_action_recorder::clear_runtime_relation_roles_locked() noexcept
{
    runtime_input_origins_.clear();
    for (Microsoft::WRL::ComPtr<ID3D12Resource> &resource : runtime_relation_resources_)
        resource.Reset();
    runtime_deferred_relation_candidates_.clear();
    runtime_deferred_relation_source_token_ = d3d12_runtime_preset::maximum_actions;
    runtime_deferred_relation_next_token_ = d3d12_runtime_preset::maximum_actions;
    runtime_deferred_relation_role_ = d3d12_runtime_token::no_resource_role;
}
} // namespace twinmeleon
