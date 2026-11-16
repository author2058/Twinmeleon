#pragma once

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace twinmeleon
{
inline bool parse_unsigned_decimal(std::string_view text,
    std::uint64_t &value) noexcept
{
    if (text.empty())
        return false;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value, 10);
    return parsed.ec == std::errc() && parsed.ptr == text.data() + text.size();
}

inline bool parse_bounded_size(std::string_view text, std::size_t maximum,
    std::size_t &value) noexcept
{
    std::uint64_t parsed = 0;
    if (!parse_unsigned_decimal(text, parsed) || parsed > maximum)
        return false;
    value = static_cast<std::size_t>(parsed);
    return true;
}

inline bool parse_prefixed_bounded_size(std::string_view text,
    std::string_view prefix, std::size_t maximum, std::size_t &value) noexcept
{
    return text.starts_with(prefix) &&
        parse_bounded_size(text.substr(prefix.size()), maximum, value);
}

// TWAB field splitting and capacity handling are shared. The caller interprets
// a field (DX11 may use '*'; DX12 requires a decimal) and validates action arity.
// Preserve the existing TWAB trailing-comma contract; trace JSON arrays have a
// different grammar and continue to use trace_unsigned_array below.
template <typename Count, typename ReadField>
bool parse_csv_fields(std::string_view text, std::size_t maximum,
    Count &count, ReadField &&read_field) noexcept
{
    while (!text.empty())
    {
        if (count >= maximum)
            return false;
        const auto comma = text.find(',');
        if (!read_field(text.substr(0, comma), count))
            return false;
        ++count;
        if (comma == std::string_view::npos)
            break;
        text.remove_prefix(comma + 1);
    }
    return true;
}

// Shared primitive parser for numeric fields emitted by both discovery
// recorders. Frame/list identity and completeness remain API-specific.
inline bool trace_unsigned_field(std::string_view text, std::string_view key,
    std::uint64_t &value) noexcept
{
    const auto offset = text.find(key);
    if (offset == std::string_view::npos)
        return false;
    const char *first = text.data() + offset + key.size();
    const auto parsed = std::from_chars(first, text.data() + text.size(), value);
    return parsed.ec == std::errc() && parsed.ptr != first;
}

inline bool trace_unsigned_array(std::string_view text,
    std::span<std::uint64_t> output, std::size_t &count) noexcept
{
    count = 0;
    while (!text.empty())
    {
        if (count == output.size())
            return false;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(),
            output[count]);
        if (parsed.ec != std::errc() || parsed.ptr == text.data())
            return false;
        ++count;
        text.remove_prefix(static_cast<std::size_t>(parsed.ptr - text.data()));
        if (text.empty())
            break;
        if (text.front() != ',')
            return false;
        text.remove_prefix(1);
        if (text.empty())
            return false;
    }
    return true;
}
} // namespace twinmeleon
