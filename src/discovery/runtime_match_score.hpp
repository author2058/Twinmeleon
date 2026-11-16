#pragma once

#include <cstdint>

namespace twinmeleon
{
struct runtime_candidate_score
{
    std::uint32_t score = 0;
    std::uint32_t maximum = 0;
};

inline std::uint32_t runtime_normalized_score(runtime_candidate_score value) noexcept
{
    return value.maximum == 0 ? 100U : static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(value.score) * 100U + value.maximum / 2U) / value.maximum);
}

// Compare evidence before percentage rounding. Unscored exact tokens cannot
// be displaced by this strict, scored-only comparison.
inline bool runtime_score_strictly_better(runtime_candidate_score challenger,
    runtime_candidate_score incumbent) noexcept
{
    return challenger.maximum != 0 && incumbent.maximum != 0 &&
        static_cast<std::uint64_t>(challenger.score) * incumbent.maximum >
        static_cast<std::uint64_t>(incumbent.score) * challenger.maximum;
}
} // namespace twinmeleon
