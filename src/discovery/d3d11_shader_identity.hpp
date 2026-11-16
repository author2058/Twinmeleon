#pragma once

#include "fnv1a.hpp"

#include <Windows.h>

#include <cstddef>
#include <cstdint>

namespace twinmeleon
{
// Private data is attached to the native D3D11 shader at ReShade's pipeline
// creation event, then read only while recording an effect-discovery frame.
inline constexpr GUID d3d11_shader_identity_guid = {
    0x48398db1, 0x7ba2, 0x43c9,
    {0x8d, 0x0e, 0x3c, 0xd3, 0x57, 0x0a, 0xc6, 0x91}
};

[[nodiscard]] inline std::uint64_t d3d11_shader_fingerprint(
    const void *data, std::size_t size) noexcept
{
    return fnv1a(data, size);
}
} // namespace twinmeleon
