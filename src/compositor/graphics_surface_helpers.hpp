#pragma once

#include <d3d11.h>

namespace twinmeleon
{
// Typeless storage needs a typed view for both SRV and RTV creation.
[[nodiscard]] inline DXGI_FORMAT compatible_view_format(DXGI_FORMAT format) noexcept
{
    switch (format)
    {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8X8_TYPELESS: return DXGI_FORMAT_B8G8R8X8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return format;
    }
}

[[nodiscard]] inline bool same_copy_surface_shape(const D3D11_TEXTURE2D_DESC &left,
    const D3D11_TEXTURE2D_DESC &right) noexcept
{
    return left.Width == right.Width && left.Height == right.Height &&
        left.MipLevels == right.MipLevels && left.ArraySize == right.ArraySize &&
        left.Format == right.Format && left.SampleDesc.Count == right.SampleDesc.Count &&
        left.SampleDesc.Quality == right.SampleDesc.Quality;
}
} // namespace twinmeleon
