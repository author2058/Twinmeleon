#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>

namespace twinmeleon
{
// Returns zero if the complete UTF-8/ASCII JSONL record did not fit.
inline std::size_t format_d3d11_action_line(char *buffer, std::size_t capacity,
    std::size_t index, const char *kind,
    std::span<const std::uint64_t> values) noexcept
{
    if (buffer == nullptr || capacity == 0 || kind == nullptr)
        return 0;
    int length = std::snprintf(buffer, capacity,
        "{\"type\":\"action\",\"i\":%zu,\"kind\":\"%s\",\"v\":[",
        index, kind);
    if (length < 0 || static_cast<std::size_t>(length) >= capacity)
        return 0;
    std::size_t used = static_cast<std::size_t>(length);
    for (std::size_t value = 0; value < values.size(); ++value)
    {
        length = std::snprintf(buffer + used, capacity - used,
            "%s%llu", value == 0 ? "" : ",",
            static_cast<unsigned long long>(values[value]));
        if (length < 0 || static_cast<std::size_t>(length) >= capacity - used)
            return 0;
        used += static_cast<std::size_t>(length);
    }
    length = std::snprintf(buffer + used, capacity - used,
        "],\"n\":%zu}\r\n", values.size());
    if (length < 0 || static_cast<std::size_t>(length) >= capacity - used)
        return 0;
    return used + static_cast<std::size_t>(length);
}
} // namespace twinmeleon
