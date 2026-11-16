#pragma once

#include "d3d12_runtime_preset.hpp"

namespace twinmeleon
{
// A singleton state anchor is provisional until the first image copy. Later
// matches compete by preference, not arrival order or recorded resolution.
inline bool can_reselect_input_anchor(const d3d12_runtime_preset &preset,
    std::size_t next_token) noexcept
{
    const auto *first = preset.token(0);
    if (!preset.scores_live_occurrences() || first == nullptr ||
        first->kind != d3d12_runtime_action_kind::transition_barrier ||
        first->resource_role == d3d12_runtime_token::no_resource_role ||
        preset.capture_a_uses_lookback_selector() ||
        preset.capture_a_resource_index() != 0 ||
        preset.capture_b_resource_index() != 0 ||
        !preset.is_cluster_start(1) || next_token == 0)
        return false;
    // Do not invalidate an identity already consumed by another matched token.
    const bool identity_replaceable = runtime_candidate_identity_replaceable(next_token,
        [&](std::size_t index) noexcept {
            return preset.resource_role(index) != d3d12_runtime_token::no_resource_role;
        });
    return runtime_candidate_can_replace({
        runtime_candidate_phase::provisional, runtime_candidate_phase::provisional,
        runtime_candidate_tie::take_later,
        next_token <= preset.capture_a_index(), identity_replaceable});
}

}
