#pragma once
#include <d3d12.h>
#include <cstdint>

namespace twinmeleon
{
inline bool valid_runtime_capture_source_desc(const D3D12_RESOURCE_DESC &description) noexcept
{
    return description.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
        description.Width != 0 && description.Width <= UINT32_MAX && description.Height != 0 &&
        description.DepthOrArraySize == 1 && description.MipLevels == 1 &&
        description.SampleDesc.Count == 1 && description.Format != DXGI_FORMAT_UNKNOWN;
}
}
