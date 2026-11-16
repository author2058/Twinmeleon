#pragma once
#include "../../core/startup_observation_policy.hpp"
#include "../../discovery/d3d12_downstream_replay.hpp"

namespace twinmeleon::game_post_effects_session
{
inline startup_observation_policy policy;
// Product registration calls this once. Device/runtime initialization only
// applies the saved request below, so it cannot rearm an incomplete observer.
// The policy tracks continuous metadata, not whether audience output is on.
inline void start(bool requested, bool output_enabled = true) noexcept
{
    policy.start(requested);
    downstream_replay::retain_cpu_metadata.store(policy.active(),std::memory_order_relaxed);
    downstream_replay::configure(policy.active() && output_enabled);
}

inline void apply(bool requested, bool output_enabled = true) noexcept
{
    if (!requested)
        policy.disable();
    downstream_replay::retain_cpu_metadata.store(policy.active(),std::memory_order_relaxed);
    downstream_replay::configure(policy.active() && requested && output_enabled);
}

inline bool restart_required(bool requested) noexcept
{
    return policy.restart_required(requested);
}
}
