#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace twinmeleon
{
enum class runtime_condition_mode : std::uint8_t
{
    off,
    preferred,
    required,
};

struct runtime_candidate_condition
{
    runtime_condition_mode mode = runtime_condition_mode::preferred;
    bool passed = false;
    std::uint16_t weight = 0;
};

struct runtime_candidate_evaluation
{
    bool eligible = false;
    std::uint64_t score = 0;
    std::uint64_t score_maximum = 0;
    std::uint32_t normalized_score = 0;
};

enum class runtime_candidate_selection_reason : std::uint8_t
{
    selected,
    no_eligible_candidate,
    below_minimum_score,
    insufficient_winning_margin,
    insufficient_consistent_observations,
};

struct runtime_candidate_selection_policy
{
    std::uint32_t minimum_score = 60;
    std::uint32_t minimum_winning_margin = 1;
};

struct runtime_candidate_selection
{
    static constexpr std::size_t no_candidate = std::numeric_limits<std::size_t>::max();

    std::size_t selected_candidate = no_candidate;
    std::size_t best_candidate = no_candidate;
    std::size_t runner_up_candidate = no_candidate;
    std::uint32_t best_score = 0;
    std::uint32_t runner_up_score = 0;
    std::uint32_t winning_margin = 0;
    runtime_candidate_selection_reason reason =
        runtime_candidate_selection_reason::no_eligible_candidate;
};

inline runtime_candidate_evaluation evaluate_runtime_candidate(
    std::span<const runtime_candidate_condition> conditions) noexcept
{
    runtime_candidate_evaluation result;
    result.eligible = true;
    for (const runtime_candidate_condition &condition : conditions)
    {
        if (condition.mode == runtime_condition_mode::off)
            continue;
        result.score_maximum += condition.weight;
        if (condition.passed)
            result.score += condition.weight;
        else if (condition.mode == runtime_condition_mode::required)
            result.eligible = false;
    }
    if (result.score_maximum != 0)
    {
        result.normalized_score = static_cast<std::uint32_t>(
            (result.score * 100 + result.score_maximum / 2) / result.score_maximum);
    }
    return result;
}

inline runtime_candidate_selection select_runtime_candidate(
    std::span<const runtime_candidate_evaluation> candidates,
    runtime_candidate_selection_policy policy = {}) noexcept
{
    runtime_candidate_selection result;
    for (std::size_t index = 0; index < candidates.size(); ++index)
    {
        const runtime_candidate_evaluation &candidate = candidates[index];
        if (!candidate.eligible)
            continue;
        if (result.best_candidate == runtime_candidate_selection::no_candidate ||
            candidate.normalized_score > result.best_score)
        {
            result.runner_up_candidate = result.best_candidate;
            result.runner_up_score = result.best_score;
            result.best_candidate = index;
            result.best_score = candidate.normalized_score;
        }
        else if (result.runner_up_candidate == runtime_candidate_selection::no_candidate ||
                 candidate.normalized_score > result.runner_up_score)
        {
            result.runner_up_candidate = index;
            result.runner_up_score = candidate.normalized_score;
        }
    }

    if (result.best_candidate == runtime_candidate_selection::no_candidate)
        return result;

    result.winning_margin = result.best_score - result.runner_up_score;
    if (result.best_score < policy.minimum_score)
    {
        result.reason = runtime_candidate_selection_reason::below_minimum_score;
        return result;
    }
    if (result.runner_up_candidate != runtime_candidate_selection::no_candidate &&
        result.winning_margin < policy.minimum_winning_margin)
    {
        result.reason = runtime_candidate_selection_reason::insufficient_winning_margin;
        return result;
    }

    result.selected_candidate = result.best_candidate;
    result.reason = runtime_candidate_selection_reason::selected;
    return result;
}
} // namespace twinmeleon
