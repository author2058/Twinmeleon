#pragma once

#include <cstdint>

namespace twinmeleon
{
// DX11 BindFlags are not DX12 RESOURCE_FLAGS. Decode this API fact once;
// callers then use the same capability and frame-evidence policies.
inline std::uint64_t d3d11_resource_capabilities(std::uint64_t bind_flags) noexcept
{
    return ((bind_flags & 0x20U) != 0 ? 1U : 0U) | // render target
        ((bind_flags & 0x40U) != 0 ? 2U : 0U) |   // depth/stencil
        ((bind_flags & 0x80U) != 0 ? 4U : 0U) |   // unordered access
        ((bind_flags & 0x8U) == 0 ? 8U : 0U);    // deny shader resource
}
} // namespace twinmeleon
