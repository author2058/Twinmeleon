#pragma once

#include <cstddef>
#include <cstdint>

namespace twinmeleon
{
[[nodiscard]] inline std::uint64_t fnv1a(const void *data, std::size_t size) noexcept
{
    constexpr std::uint64_t prime = 1099511628211ULL;
    std::uint64_t hash = 14695981039346656037ULL;
    const auto *bytes = static_cast<const unsigned char *>(data);
    for (std::size_t index = 0; index < size; ++index)
        hash = (hash ^ bytes[index]) * prime;
    return hash;
}
} // namespace twinmeleon
