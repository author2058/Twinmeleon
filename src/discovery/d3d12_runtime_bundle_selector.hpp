#pragma once

#include "d3d12_runtime_preset_bundle.hpp"
#include "runtime_candidate_selector.hpp"
#include "runtime_cluster_matcher.hpp"

#include <array>
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <span>

namespace twinmeleon
{
class d3d12_runtime_bundle_selector
{
public:
    static constexpr std::size_t no_candidate = runtime_candidate_selection::no_candidate;

    bool configure(const d3d12_runtime_preset_bundle *bundle) noexcept
    {
        reset();
        if (bundle == nullptr || !bundle->loaded() || bundle->candidate_count() == 0)
            return false;
        bundle_ = bundle;
        return true;
    }

    void reset() noexcept
    {
        for (candidate_context &context : contexts_)
            context = {};
        bundle_ = nullptr;
        selected_candidate_ = no_candidate;
        last_selection_ = {};
        last_candidate_scores_.fill(0);
        last_candidate_previewable_.fill(false);
        completed_observations_ = 0;
        first_kind_observations_ = 0;
        first_token_matches_ = 0;
        candidate_starts_ = 0;
        last_rejected_token_ = 0;
        required_condition_failures_ = 0;
        last_condition_candidate_ = no_candidate;
        last_condition_output_width_ = 0;
        last_condition_output_height_ = 0;
        last_condition_upstream_width_ = 0;
        last_condition_upstream_height_ = 0;
        pending_candidate_ = no_candidate;
        consistent_observations_ = 0;
        lookback_contexts_.fill({});
    }

    bool active() const noexcept
    {
        return bundle_ != nullptr && selected_candidate_ == no_candidate;
    }

    std::size_t selected_candidate() const noexcept { return selected_candidate_; }
    const runtime_candidate_selection &last_selection() const noexcept
    {
        return last_selection_;
    }
    std::uint32_t last_candidate_score(std::size_t index) const noexcept
    {
        return index < last_candidate_scores_.size() ? last_candidate_scores_[index] : 0;
    }
    bool candidate_previewable(std::size_t index) const noexcept
    {
        return index < last_candidate_previewable_.size() &&
            last_candidate_previewable_[index];
    }
    std::uint64_t completed_observations() const noexcept
    {
        return completed_observations_;
    }
    std::uint64_t first_kind_observations() const noexcept { return first_kind_observations_; }
    std::uint64_t first_token_matches() const noexcept { return first_token_matches_; }
    std::uint64_t candidate_starts() const noexcept { return candidate_starts_; }
    std::size_t last_rejected_token() const noexcept { return last_rejected_token_; }
    std::uint64_t required_condition_failures() const noexcept
    {
        return required_condition_failures_;
    }
    std::uint32_t consistent_observations() const noexcept
    {
        return consistent_observations_;
    }
    std::size_t last_condition_candidate() const noexcept
    {
        return last_condition_candidate_;
    }
    std::uint64_t last_condition_output_width() const noexcept
    {
        return last_condition_output_width_;
    }
    std::uint64_t last_condition_output_height() const noexcept
    {
        return last_condition_output_height_;
    }
    std::uint64_t last_condition_upstream_width() const noexcept
    {
        return last_condition_upstream_width_;
    }
    std::uint64_t last_condition_upstream_height() const noexcept
    {
        return last_condition_upstream_height_;
    }

    void observe(
        std::uintptr_t command_list,
        d3d12_runtime_action_kind kind,
        std::span<const std::uint64_t> values,
        std::uintptr_t resource,
        std::uint32_t present_width = 0,
        std::uint32_t present_height = 0) noexcept
    {
        if (!active() || command_list == 0 || kind == d3d12_runtime_action_kind::other)
            return;
        for (std::size_t index = 0; index < bundle_->candidate_count(); ++index)
        {
            candidate_context &context = contexts_[index];
            const d3d12_runtime_bundle_candidate *candidate = bundle_->candidate(index);
            if (candidate == nullptr || context.completed ||
                (context.command_list != 0 && context.command_list != command_list))
            {
                continue;
            }
            const d3d12_runtime_token *first = candidate->program.token(0);
            if (first != nullptr && first->kind == kind)
                ++first_kind_observations_;

            d3d12_runtime_preferred_score preferred_score;
            const auto token_matches = [&](std::size_t token_index) noexcept {
                preferred_score = {};
                if (!candidate->program.matches(
                        token_index, kind, values,
                        present_width, present_height, &preferred_score))
                    return false;
                const std::uint8_t role = candidate->program.resource_role(token_index);
                const runtime_condition_mode role_mode =
                    candidate->program.resource_role_mode(token_index);
                const auto &resources = token_index < context.matcher.next_token() ?
                    context.resource_snapshot : context.resources;
                const bool resource_matches = role == d3d12_runtime_token::no_resource_role ||
                    (resource != 0 &&
                        (resources[role] == 0 || resources[role] == resource));
                if (token_index == 0 && resource_matches)
                    ++first_token_matches_;
                if (!candidate->program.preferred_score_passes(
                        token_index, preferred_score, resource_matches))
                    return false;
                if (role_mode == runtime_condition_mode::preferred)
                {
                    preferred_score.score += resource_matches ? 100U : 0U;
                    preferred_score.maximum += 100;
                }
                return role_mode != runtime_condition_mode::required || resource_matches;
            };
            const runtime_cluster_result result = context.matcher.observe(
                candidate->program.action_count(),
                [&](std::size_t token_index) noexcept {
                    return candidate->program.is_cluster_start(token_index);
                },
                token_matches,
                [&]() noexcept {
                    context.command_list = command_list;
                    context.resources.fill(0);
                    context.resource_snapshot.fill(0);
                    context.output_resource = 0;
                    context.output_descriptor = {};
                    context.preferred_score = 0;
                    context.preferred_maximum = 0;
                    context.lookback_sequence = lookback_sequence(command_list);
                    return true;
                },
                [&](std::size_t) noexcept {
                    context.resource_snapshot = context.resources;
                    context.output_resource_snapshot = context.output_resource;
                    context.output_descriptor_snapshot = context.output_descriptor;
                    context.preferred_score_snapshot = context.preferred_score;
                    context.preferred_maximum_snapshot = context.preferred_maximum;
                },
                [&](std::size_t token_index) noexcept {
                    const d3d12_runtime_token *token = candidate->program.token(token_index);
                    if (token != nullptr)
                    {
                        constexpr std::uint32_t field_weight = 10;
                        context.preferred_score +=
                            (preferred_score.score * field_weight + 50U) / 100U;
                        context.preferred_maximum +=
                            (preferred_score.maximum * field_weight + 50U) / 100U;
                    }
                    const std::uint8_t role = candidate->program.resource_role(token_index);
                    if (role != d3d12_runtime_token::no_resource_role && resource != 0 &&
                        context.resources[role] == 0)
                    {
                        context.resources[role] = resource;
                    }
                    if (token_index == candidate->program.capture_b_resource_index() &&
                        resource != 0 && values.size() >= 7)
                    {
                        context.output_resource = resource;
                        context.output_descriptor = descriptor_from_values(values);
                    }
                    return runtime_token_acceptance::accepted;
                },
                [&](std::size_t) noexcept {
                    context.resources = context.resource_snapshot;
                    context.output_resource = context.output_resource_snapshot;
                    context.output_descriptor = context.output_descriptor_snapshot;
                    context.preferred_score = context.preferred_score_snapshot;
                    context.preferred_maximum = context.preferred_maximum_snapshot;
                },
                [&]() noexcept {
                    context.command_list = 0;
                    context.resources.fill(0);
                    context.resource_snapshot.fill(0);
                },
                [&]() noexcept { return preferred_score; },
                [&](std::size_t token_index) noexcept {
                    // Bundle selection observes metadata only; unlike the GPU
                    // adapter there is no image/state boundary to roll back.
                    const auto *token = candidate->program.token(token_index);
                    return token != nullptr && token->uav_root == UINT32_MAX &&
                        (token->resource_role == d3d12_runtime_token::no_resource_role ||
                            context.resource_snapshot[token->resource_role] == 0);
                });
            if (result.outcome == runtime_cluster_outcome::candidate_started ||
                result.outcome == runtime_cluster_outcome::candidate_restarted ||
                result.outcome == runtime_cluster_outcome::candidate_completed)
                ++candidate_starts_;
            if (result.rejected_token != runtime_cluster_result::no_token)
                last_rejected_token_ = result.rejected_token;
            if (result.outcome == runtime_cluster_outcome::candidate_completed)
            {
                context.completed = true;
                context.command_list = command_list;
                context.evaluation = evaluate_candidate(index, *candidate, context);
                if (!context.evaluation.eligible)
                    ++required_condition_failures_;
                ++completed_observations_;
            }
        }
        if (kind == d3d12_runtime_action_kind::transition_barrier)
            record_transition(command_list, values, resource);
    }

    runtime_candidate_selection finish_command_list(
        std::uintptr_t command_list,
        bool succeeded) noexcept
    {
        runtime_candidate_selection selection;
        if (!active() || command_list == 0)
            return selection;

        std::array<runtime_candidate_evaluation,
            d3d12_runtime_preset_bundle::maximum_candidates> evaluations = {};
        bool has_completed_candidate = false;
        for (std::size_t index = 0; index < bundle_->candidate_count(); ++index)
        {
            candidate_context &context = contexts_[index];
            if (succeeded && context.completed && context.command_list == command_list)
            {
                const d3d12_runtime_bundle_candidate *candidate = bundle_->candidate(index);
                if (candidate != nullptr)
                {
                    evaluations[index] = context.evaluation;
                    last_candidate_scores_[index] = context.evaluation.normalized_score;
                    last_candidate_previewable_[index] = context.evaluation.eligible;
                    has_completed_candidate = true;
                }
            }
        }
        if (has_completed_candidate)
        {
            runtime_candidate_selection_policy policy;
            policy.minimum_score = bundle_->minimum_score();
            policy.minimum_winning_margin = bundle_->minimum_margin();
            selection = select_runtime_candidate(
                std::span<const runtime_candidate_evaluation>(
                    evaluations.data(), bundle_->candidate_count()),
                policy);
            if (selection.reason == runtime_candidate_selection_reason::selected)
            {
                if (pending_candidate_ == selection.selected_candidate)
                    ++consistent_observations_;
                else
                {
                    pending_candidate_ = selection.selected_candidate;
                    consistent_observations_ = 1;
                }
                if (consistent_observations_ >=
                    bundle_->minimum_consistent_observations())
                {
                    selected_candidate_ = selection.selected_candidate;
                }
                else
                {
                    selection.selected_candidate = no_candidate;
                    selection.reason = runtime_candidate_selection_reason::
                        insufficient_consistent_observations;
                }
            }
            else
            {
                pending_candidate_ = no_candidate;
                consistent_observations_ = 0;
            }
            last_selection_ = selection;
        }

        for (candidate_context &context : contexts_)
        {
            if (context.command_list == command_list)
                context = {};
        }
        clear_lookback(command_list);
        return selection;
    }

private:
    struct candidate_context
    {
        runtime_cluster_matcher matcher;
        std::uintptr_t command_list = 0;
        std::array<std::uintptr_t, 16> resources = {};
        std::array<std::uintptr_t, 16> resource_snapshot = {};
        std::uintptr_t output_resource = 0;
        struct resource_descriptor
        {
            std::uint64_t dimension = 0;
            std::uint64_t width = 0;
            std::uint64_t height = 0;
            std::uint64_t format = 0;
        } output_descriptor;
        std::uintptr_t output_resource_snapshot = 0;
        resource_descriptor output_descriptor_snapshot;
        std::uint64_t lookback_sequence = 0;
        runtime_candidate_evaluation evaluation;
        std::uint32_t preferred_score = 0;
        std::uint32_t preferred_maximum = 0;
        std::uint32_t preferred_score_snapshot = 0;
        std::uint32_t preferred_maximum_snapshot = 0;
        bool completed = false;
    };

    using resource_descriptor = candidate_context::resource_descriptor;

    struct transition_observation
    {
        std::uintptr_t resource = 0;
        resource_descriptor descriptor;
        std::uint64_t state_after = 0;
        std::uint64_t sequence = 0;
    };

    struct lookback_context
    {
        std::uintptr_t command_list = 0;
        std::array<transition_observation,
            d3d12_runtime_preset::maximum_lookback_transitions> entries = {};
        std::size_t next_entry = 0;
        std::size_t entry_count = 0;
        std::uint64_t next_sequence = 0;
    };

    static resource_descriptor descriptor_from_values(
        std::span<const std::uint64_t> values) noexcept
    {
        resource_descriptor result;
        if (values.size() >= 7)
        {
            result.dimension = values[0];
            result.width = values[1];
            result.height = values[2];
            result.format = values[5];
        }
        return result;
    }

    lookback_context *find_lookback(std::uintptr_t command_list, bool create) noexcept
    {
        for (lookback_context &context : lookback_contexts_)
        {
            if (context.command_list == command_list)
                return &context;
        }
        if (!create)
            return nullptr;
        for (lookback_context &context : lookback_contexts_)
        {
            if (context.command_list == 0)
            {
                context.command_list = command_list;
                return &context;
            }
        }
        return nullptr;
    }

    std::uint64_t lookback_sequence(std::uintptr_t command_list) noexcept
    {
        const lookback_context *context = find_lookback(command_list, false);
        return context == nullptr ? 0 : context->next_sequence;
    }

    void record_transition(
        std::uintptr_t command_list,
        std::span<const std::uint64_t> values,
        std::uintptr_t resource) noexcept
    {
        if (resource == 0 || values.size() < 10)
            return;
        lookback_context *context = find_lookback(command_list, true);
        if (context == nullptr)
            return;
        transition_observation &entry = context->entries[context->next_entry];
        entry = {};
        entry.resource = resource;
        entry.descriptor = descriptor_from_values(values);
        entry.state_after = values[9];
        entry.sequence = ++context->next_sequence;
        if (context->next_sequence == 0)
            entry.sequence = ++context->next_sequence;
        context->next_entry = (context->next_entry + 1) % context->entries.size();
        context->entry_count = std::min(context->entry_count + 1, context->entries.size());
    }

    const transition_observation *select_upstream(
        const d3d12_runtime_bundle_candidate &candidate,
        const candidate_context &candidate_state) noexcept
    {
        const lookback_context *lookback =
            find_lookback(candidate_state.command_list, false);
        if (lookback == nullptr || candidate_state.output_resource == 0 ||
            candidate_state.output_descriptor.dimension != 3 ||
            candidate_state.output_descriptor.width == 0 ||
            candidate_state.output_descriptor.height == 0 ||
            candidate_state.output_descriptor.format == 0)
        {
            return nullptr;
        }

        const std::uint64_t limit = candidate.program.capture_a_lookback_limit();
        const std::uint64_t first_sequence = candidate_state.lookback_sequence > limit
            ? candidate_state.lookback_sequence - limit + 1
            : 1;
        const transition_observation *selected = nullptr;
        std::uint64_t selected_area = 0;
        constexpr std::uint64_t color_states = 4 | 8 | 64 | 128;
        for (const transition_observation &entry : lookback->entries)
        {
            const resource_descriptor &descriptor = entry.descriptor;
            if (entry.resource == 0 || entry.resource == candidate_state.output_resource ||
                entry.sequence < first_sequence ||
                entry.sequence > candidate_state.lookback_sequence ||
                descriptor.dimension != 3 ||
                descriptor.format != candidate_state.output_descriptor.format ||
                descriptor.width == 0 || descriptor.height == 0 ||
                descriptor.width > candidate_state.output_descriptor.width ||
                descriptor.height > candidate_state.output_descriptor.height ||
                (entry.state_after & color_states) == 0)
            {
                continue;
            }
            const long double left = static_cast<long double>(descriptor.width) *
                static_cast<long double>(candidate_state.output_descriptor.height);
            const long double right = static_cast<long double>(descriptor.height) *
                static_cast<long double>(candidate_state.output_descriptor.width);
            const long double scale = std::max(left, right);
            if (scale == 0.0L || std::abs(left - right) * 100.0L > scale)
                continue;
            const std::uint64_t area = descriptor.width * descriptor.height;
            if (selected == nullptr || area > selected_area ||
                (area == selected_area && entry.sequence > selected->sequence))
            {
                selected = &entry;
                selected_area = area;
            }
        }
        return selected;
    }

    runtime_candidate_evaluation evaluate_candidate(
        std::size_t candidate_index,
        const d3d12_runtime_bundle_candidate &candidate,
        const candidate_context &context) noexcept
    {
        runtime_candidate_evaluation result;
        result.eligible = true;
        result.score = candidate.score;
        result.score_maximum = 100;
        result.score += context.preferred_score;
        result.score_maximum += context.preferred_maximum;
        const transition_observation *upstream = nullptr;
        for (std::size_t index = 0; index < candidate.program.condition_count(); ++index)
        {
            const d3d12_runtime_condition *condition = candidate.program.condition(index);
            if (condition == nullptr || condition->mode == runtime_condition_mode::off)
                continue;
            if (upstream == nullptr)
                upstream = select_upstream(candidate, context);
            last_condition_candidate_ = candidate_index;
            last_condition_output_width_ = context.output_descriptor.width;
            last_condition_output_height_ = context.output_descriptor.height;
            last_condition_upstream_width_ =
                upstream == nullptr ? 0 : upstream->descriptor.width;
            last_condition_upstream_height_ =
                upstream == nullptr ? 0 : upstream->descriptor.height;
            bool passed = false;
            if (condition->kind ==
                    d3d12_runtime_condition_kind::upstream_resource_strictly_smaller &&
                upstream != nullptr)
            {
                passed = upstream->descriptor.width < context.output_descriptor.width &&
                    upstream->descriptor.height < context.output_descriptor.height;
            }
            result.score_maximum += condition->weight;
            if (passed)
                result.score += condition->weight;
            else if (condition->mode == runtime_condition_mode::required)
                result.eligible = false;
        }
        if (result.score_maximum != 0)
        {
            result.normalized_score = static_cast<std::uint32_t>(
                (result.score * 100 + result.score_maximum / 2) /
                result.score_maximum);
        }
        return result;
    }

    void clear_lookback(std::uintptr_t command_list) noexcept
    {
        if (lookback_context *context = find_lookback(command_list, false);
            context != nullptr)
        {
            *context = {};
        }
    }

    const d3d12_runtime_preset_bundle *bundle_ = nullptr;
    std::array<candidate_context, d3d12_runtime_preset_bundle::maximum_candidates> contexts_ = {};
    std::array<lookback_context, 8> lookback_contexts_ = {};
    std::size_t selected_candidate_ = no_candidate;
    runtime_candidate_selection last_selection_;
    std::array<std::uint32_t,
        d3d12_runtime_preset_bundle::maximum_candidates> last_candidate_scores_ = {};
    std::array<bool,
        d3d12_runtime_preset_bundle::maximum_candidates> last_candidate_previewable_ = {};
    std::uint64_t completed_observations_ = 0;
    std::uint64_t first_kind_observations_ = 0;
    std::uint64_t first_token_matches_ = 0;
    std::uint64_t candidate_starts_ = 0;
    std::size_t last_rejected_token_ = 0;
    std::uint64_t required_condition_failures_ = 0;
    std::size_t last_condition_candidate_ = no_candidate;
    std::uint64_t last_condition_output_width_ = 0;
    std::uint64_t last_condition_output_height_ = 0;
    std::uint64_t last_condition_upstream_width_ = 0;
    std::uint64_t last_condition_upstream_height_ = 0;
    std::size_t pending_candidate_ = no_candidate;
    std::uint32_t consistent_observations_ = 0;
};
} // namespace twinmeleon
