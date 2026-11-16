#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace twinmeleon
{
constexpr std::size_t resource_chain_sweep_frames = 3;
constexpr std::size_t resource_chain_preview_capacity = 20;

struct resource_chain_recurrence
{
    std::array<std::uint32_t, resource_chain_sweep_frames> occurrences = {};

    void observe(std::size_t frame) noexcept
    {
        if (frame < occurrences.size())
            ++occurrences[frame];
    }

    [[nodiscard]] bool stable() const noexcept
    {
        for (const auto count : occurrences)
            if (count == 0)
                return false;
        return true;
    }
};

// Shared discovery policy: all recurrent eligible signatures are scored before
// the preview limit. API adapters only supply their difference evidence and
// score; stable ties keep map order, preserving the existing default preview.
template <typename Candidate, typename Eligible, typename Score>
std::vector<const typename std::map<std::string, Candidate>::value_type *>
rank_recurrent_candidates(const std::map<std::string, Candidate> &candidates,
    Eligible &&eligible, Score &&score, std::size_t maximum,
    std::size_t &qualified_count)
{
    using entry = typename std::map<std::string, Candidate>::value_type;
    std::vector<const entry *> ranked;
    for (const auto &item : candidates)
        if (item.second.recurrence.stable() && eligible(item))
            ranked.push_back(&item);
    std::stable_sort(ranked.begin(), ranked.end(), [&](const auto *left, const auto *right) {
        return score(left->second) > score(right->second);
    });
    qualified_count = ranked.size();
    ranked.resize(std::min(maximum, ranked.size()));
    return ranked;
}

} // namespace twinmeleon
