#pragma once

#include "runtime_candidate_competition.hpp"

#include <array>
#include <limits>

namespace twinmeleon
{
// Resource addresses are diagnostic identities for this resolver session only.
// flags/state retain their backend meaning; this layer never issues GPU commands.
struct runtime_occurrence_probe
{
    std::uint32_t ordinal = 0;
    std::uint32_t boundary_score = 0;
    std::uint32_t preferred_score = 0;
    std::uint32_t preferred_maximum = 0;
    std::uintptr_t a_resource = 0;
    std::uint64_t a_width = 0;
    std::uint32_t a_height = 0;
    std::uint32_t a_format = 0;
    std::uint32_t a_flags = 0;
    std::uint32_t a_state = 0;
    std::uintptr_t b_resource = 0;
    std::uint64_t b_width = 0;
    std::uint32_t b_height = 0;
    std::uint32_t b_format = 0;
    std::uint32_t b_flags = 0;
    std::uint32_t b_state = 0;
    std::uint32_t rejected_token = std::numeric_limits<std::uint32_t>::max();
    bool completed = false;
    bool rejected = false;
};

struct runtime_occurrence_snapshot
{
    static constexpr std::size_t capacity = 20;
    std::array<runtime_occurrence_probe, capacity> probes = {};
    std::uint32_t count = 0;
    runtime_occurrence_probe selected = {};
    bool discovering = true;
    bool manual = false;
    std::uint64_t manual_missed_scopes = 0;
};

enum class runtime_occurrence_scope_result : std::uint8_t
{
    unchanged,
    selected,
    rediscover_short_scope,
    rediscover_full_scope,
    manual_scope_miss,
};

inline std::uint32_t runtime_occurrence_score(
    std::uint32_t score, std::uint32_t maximum) noexcept
{
    return runtime_normalized_score({score, maximum});
}

// The backend supplies the observation scope: an immediate-context frame in
// D3D11, a successfully closed command list in D3D12. Only metadata is retained;
// the selected occurrence is captured when it executes again in a later scope.
class runtime_occurrence_resolver
{
public:
    static constexpr std::uint32_t no_ordinal =
        std::numeric_limits<std::uint32_t>::max();

    runtime_occurrence_resolver() noexcept { reset(); }

    void reset() noexcept
    {
        snapshot_ = {};
        snapshot_.selected.ordinal = no_ordinal;
        selection_pending_ = false;
        restart_scope();
    }

    void begin_scope() noexcept
    {
        restart_scope();
        selection_pending_ = false;
        if (snapshot_.discovering)
        {
            snapshot_.probes.fill({});
            snapshot_.count = 0;
        }
    }

    // Surface replacement resets GPU work, not the already resolved metadata.
    void restart_scope() noexcept
    {
        next_ordinal_ = 0;
        completed_this_scope_ = false;
    }

    std::uint32_t begin_candidate() noexcept { return next_ordinal_++; }
    bool discovering() const noexcept { return snapshot_.discovering; }
    bool manual() const noexcept { return snapshot_.manual; }
    std::uint32_t selected_ordinal() const noexcept { return snapshot_.selected.ordinal; }
    std::uint32_t selected_score() const noexcept { return snapshot_.selected.boundary_score; }
    const runtime_occurrence_probe &selected() const noexcept { return snapshot_.selected; }
    runtime_occurrence_snapshot snapshot() const noexcept { return snapshot_; }

    // Observation cannot depend on the chosen ordinal: rejecting an earlier
    // start changes the matcher's path and renumbers the chosen later start.
    // Adapters keep matching every origin, but only capture eligible ones.
    bool observes_start() const noexcept { return !selection_pending_; }

    bool captures_candidate(std::uint32_t ordinal, bool live_score = false,
        bool flexible_anchor = false) const noexcept
    {
        if (snapshot_.discovering || selection_pending_)
            return false;
        return ordinal == snapshot_.selected.ordinal ||
            (!snapshot_.manual && (live_score || flexible_anchor));
    }

    bool accepts_completed(std::uint32_t ordinal, std::uint32_t score,
        bool live_score = false, bool flexible_anchor = false) const noexcept
    {
        if (snapshot_.discovering || selection_pending_)
            return false;
        if (snapshot_.manual || (!live_score && !flexible_anchor))
            return ordinal == snapshot_.selected.ordinal;
        return !live_score || score >= snapshot_.selected.boundary_score;
    }

    void record_completed(runtime_occurrence_probe probe) noexcept
    {
        if (!runtime_candidate_rankable(probe.completed, probe.a_width, probe.a_height))
            return;
        probe.boundary_score = runtime_occurrence_score(
            probe.preferred_score, probe.preferred_maximum);
        auto *slot = snapshot_.count < snapshot_.probes.size()
            ? &snapshot_.probes[snapshot_.count++] : nullptr;
        if (slot == nullptr)
        {
            auto worst = std::min_element(snapshot_.probes.begin(), snapshot_.probes.end(),
                [](const auto &left, const auto &right) {
                    return runtime_completed_candidate_wins({right.boundary_score, 100},
                        right.ordinal, {left.boundary_score, 100}, left.ordinal);
                });
            if (runtime_completed_candidate_wins({probe.boundary_score, 100}, probe.ordinal,
                    {worst->boundary_score, 100}, worst->ordinal))
                slot = &*worst;
        }
        if (slot != nullptr)
            *slot = probe;
    }

    bool select(std::uint32_t index) noexcept
    {
        if (index == no_ordinal)
        {
            reset();
            selection_pending_ = true;
            return true;
        }
        if (index >= snapshot_.count)
            return false;
        snapshot_.selected = snapshot_.probes[index];
        snapshot_.discovering = false;
        snapshot_.manual = true;
        snapshot_.manual_missed_scopes = 0;
        selection_pending_ = true;
        restart_scope();
        return true;
    }

    void completed() noexcept { completed_this_scope_ = true; }

    runtime_occurrence_scope_result finish_scope(bool valid,
        bool live_score = false, bool flexible_anchor = false) noexcept
    {
        runtime_occurrence_scope_result result = runtime_occurrence_scope_result::unchanged;
        if (selection_pending_)
        {
            selection_pending_ = false;
        }
        else if (snapshot_.discovering && valid)
        {
            const runtime_occurrence_probe *best = nullptr;
            for (std::uint32_t index = 0; index < snapshot_.count; ++index)
            {
                const auto &probe = snapshot_.probes[index];
                // Preserve first retained slot on a score tie, including after
                // bounded-pool slot replacement; admission uses ordinal ties.
                if (best == nullptr || runtime_candidate_wins(
                        {probe.boundary_score, 100}, {best->boundary_score, 100}))
                    best = &probe;
            }
            if (best != nullptr)
            {
                snapshot_.selected = *best;
                snapshot_.discovering = false;
                result = runtime_occurrence_scope_result::selected;
            }
        }
        else if (snapshot_.manual && (!valid || !completed_this_scope_))
        {
            // A non-target list/frame or a temporarily disabled effect must
            // not silently revoke the user's choice. No pair is published;
            // keep observing on the next scope and expose the miss in status.
            ++snapshot_.manual_missed_scopes;
            result = runtime_occurrence_scope_result::manual_scope_miss;
        }
        else if (!snapshot_.discovering && !completed_this_scope_ &&
            !live_score && !flexible_anchor)
        {
            result = next_ordinal_ <= snapshot_.selected.ordinal
                ? runtime_occurrence_scope_result::rediscover_short_scope
                : runtime_occurrence_scope_result::rediscover_full_scope;
            reset();
        }
        restart_scope();
        return result;
    }

private:
    runtime_occurrence_snapshot snapshot_;
    std::uint32_t next_ordinal_ = 0;
    bool completed_this_scope_ = false;
    bool selection_pending_ = false;
};
} // namespace twinmeleon
