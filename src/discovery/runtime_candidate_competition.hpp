#pragma once

#include "runtime_cluster_matcher.hpp"
#include "runtime_match_score.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace twinmeleon
{
enum class runtime_candidate_phase : std::uint8_t
{
    provisional,
    completed,
};

enum class runtime_candidate_tie : std::uint8_t
{
    keep_earlier,
    take_later,
};

struct runtime_candidate_competition
{
    runtime_candidate_phase incumbent = runtime_candidate_phase::provisional;
    runtime_candidate_phase challenger = runtime_candidate_phase::provisional;
    runtime_candidate_tie tie = runtime_candidate_tie::keep_earlier;
    // The API adapter owns the evidence: a copy may be replayable in scratch
    // storage, while a consumed relation or published image is not.
    bool capture_replaceable = true;
    bool identity_replaceable = true;
};

inline bool runtime_candidate_can_replace(
    runtime_candidate_competition competition) noexcept
{
    return competition.capture_replaceable && competition.identity_replaceable &&
        (competition.incumbent != runtime_candidate_phase::completed ||
            competition.challenger == runtime_candidate_phase::completed);
}

template <typename HasConsumedIdentity>
bool runtime_candidate_identity_replaceable(std::size_t next_token,
    HasConsumedIdentity &&has_consumed_identity) noexcept
{
    for (std::size_t index = 1; index < next_token; ++index)
        if (has_consumed_identity(index))
            return false;
    return true;
}

inline bool runtime_candidate_wins(runtime_candidate_score challenger,
    runtime_candidate_score incumbent,
    runtime_candidate_competition competition = {}) noexcept
{
    if (!runtime_candidate_can_replace(competition))
        return false;
    if (challenger.maximum == 0 || incumbent.maximum == 0)
    {
        if (challenger.maximum != incumbent.maximum)
            return challenger.maximum > incumbent.maximum;
        return competition.tie == runtime_candidate_tie::take_later;
    }
    const auto left = static_cast<std::uint64_t>(challenger.score) * incumbent.maximum;
    const auto right = static_cast<std::uint64_t>(incumbent.score) * challenger.maximum;
    return runtime_score_strictly_better(challenger, incumbent) || (left == right &&
        competition.tie == runtime_candidate_tie::take_later);
}

inline bool runtime_candidate_rankable(bool completed,
    std::uint64_t a_width, std::uint32_t a_height) noexcept
{
    return completed && a_width != 0 && a_height != 0;
}

// A stream without preferred resource metadata can still compete on evidence
// already matched in this occurrence. This does not borrow D3D12 weights.
inline runtime_candidate_score runtime_candidate_progress_score(
    std::size_t matched_tokens, std::size_t token_count) noexcept
{
    return {static_cast<std::uint32_t>(std::min(matched_tokens, token_count)),
        static_cast<std::uint32_t>(token_count)};
}

// Both API adapters call this before feeding the challenger action back into
// the shared matcher. ResetIdentity only releases that API's candidate state;
// GPU copies, command observation and resource decoding stay in the adapter.
template <typename ResetIdentity>
bool runtime_replace_unfinished_candidate(runtime_cluster_matcher &matcher,
    runtime_candidate_score challenger, runtime_candidate_score incumbent,
    runtime_candidate_competition competition,
    ResetIdentity &&reset_identity) noexcept
{
    if (matcher.state() != runtime_cluster_state::seeking_next_cluster ||
        !runtime_candidate_wins(challenger, incumbent, competition))
        return false;
    reset_identity();
    matcher.reset();
    return true;
}

// Only completed candidates enter a bounded ranking. Equal scores keep the
// earlier occurrence even when the storage slots have been reused.
inline bool runtime_completed_candidate_wins(runtime_candidate_score challenger,
    std::uint32_t challenger_ordinal, runtime_candidate_score incumbent,
    std::uint32_t incumbent_ordinal) noexcept
{
    const runtime_candidate_competition completed = {
        runtime_candidate_phase::completed, runtime_candidate_phase::completed};
    if (runtime_candidate_wins(challenger, incumbent, completed))
        return true;
    if (runtime_candidate_wins(incumbent, challenger, completed))
        return false;
    return challenger_ordinal < incumbent_ordinal;
}
} // namespace twinmeleon
