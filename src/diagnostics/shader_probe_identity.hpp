#pragma once

#include <guiddef.h>
#include <cstdint>

namespace twinmeleon
{
// Diagnostic-only identity attached to the actual PSO, independent of driver cache blobs.
inline constexpr GUID shader_probe_identity_guid =
    {0x66510492, 0x958e, 0x4ee3, {0xb2, 0x41, 0x96, 0x72, 0xed, 0x17, 0x3a, 0xe0}};
struct shader_probe_identity
{
    std::uint64_t pixel_shader_hash = 0;
    std::uint64_t vertex_shader_hash = 0;
};
}
