#pragma once

#include "numeric_text.hpp"
#include "runtime_candidate_competition.hpp"

#include <span>
#include <string_view>

namespace twinmeleon
{
enum class runtime_value_match_mode : std::uint8_t { exact, relation };

inline bool parse_runtime_value_mask(std::string_view indices, std::size_t value_count,
    bool preferred, std::uint16_t &required_mask, std::uint16_t &preferred_mask) noexcept
{
    if (indices.empty() || indices.back() == ',')
        return false;
    while (!indices.empty())
    {
        const auto comma = indices.find(',');
        std::size_t index = 0;
        if (!parse_bounded_size(indices.substr(0, comma), 16, index) ||
            index >= value_count || index >= 16)
            return false;
        const auto bit = static_cast<std::uint16_t>(1U << index);
        if (((required_mask | preferred_mask) & bit) != 0)
            return false;
        (preferred ? preferred_mask : required_mask) |= bit;
        if (comma == std::string_view::npos)
            break;
        indices.remove_prefix(comma + 1);
    }
    return true;
}

inline bool parse_runtime_minimum_score(std::string_view text,
    std::uint8_t &minimum, bool &seen) noexcept
{
    std::uint64_t score = 0;
    if (seen || !parse_unsigned_decimal(text, score) || score > 100)
        return false;
    minimum = static_cast<std::uint8_t>(score);
    seen = true;
    return true;
}

inline bool parse_runtime_score_field(std::string_view field, std::size_t value_count,
    std::uint16_t &required_mask, std::uint16_t &preferred_mask,
    std::uint8_t &minimum, bool &saw_minimum, bool &handled) noexcept
{
    handled = true;
    if (field.starts_with("required=") || field.starts_with("preferred="))
    {
        const bool preferred = field.starts_with("preferred=");
        return parse_runtime_value_mask(field.substr(preferred ? 10 : 9), value_count,
            preferred, required_mask, preferred_mask);
    }
    if (field.starts_with("minimum_score="))
        return parse_runtime_minimum_score(field.substr(14), minimum, saw_minimum);
    handled = false; // Resource-role/descriptor properties belong to the adapter.
    return true;
}

// Adapters supply field meaning and API facts. Required fields alone reject;
// preferred fields contribute graded evidence, never an implicit hard gate.
template <typename Expected, typename Similarity>
bool match_runtime_values(std::span<const std::uint64_t> values,
    std::uint16_t required_mask, std::uint16_t preferred_mask,
    Expected &&expected, Similarity &&similarity,
    runtime_candidate_score *observed_score = nullptr) noexcept
{
    if (values.size() > 16)
        return false;
    runtime_candidate_score score;
    for (std::size_t index = 0; index < values.size(); ++index)
    {
        const auto reference = expected(index);
        const bool equal = reference == values[index];
        if ((required_mask & (1U << index)) != 0 && !equal)
            return false;
        if ((preferred_mask & (1U << index)) == 0)
            continue;
        score.maximum += 100;
        score.score += equal ? 100U : similarity(index, reference, values[index]);
    }
    if (observed_score != nullptr)
        *observed_score = score;
    return true;
}

inline bool runtime_score_passes(runtime_candidate_score score,
    std::uint8_t minimum) noexcept
{
    return score.maximum == 0 ? minimum == 0 : runtime_normalized_score(score) >= minimum;
}
} // namespace twinmeleon
