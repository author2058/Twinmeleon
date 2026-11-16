#pragma once
#include <d3d12.h>
#include <dxgi1_4.h>

namespace ngx_host {
inline const D3D12_RESOURCE_DESC& RuntimePresentationSurface(const D3D12_RESOURCE_DESC& input,
                                                          const D3D12_RESOURCE_DESC& presentation) {
    return presentation.Width?presentation:input;
}
inline DXGI_SWAP_CHAIN_DESC1 RuntimeSwapchainDescription(const D3D12_RESOURCE_DESC& input,
                                                       const D3D12_RESOURCE_DESC& presentation,
                                                       bool preserve_format) {
    // NGX output is an intermediate image; only the game's presentation surface
    // describes the hidden native runtime's swapchain.
    const auto& surface=RuntimePresentationSurface(input,presentation);
    DXGI_SWAP_CHAIN_DESC1 result{};
    result.Width=static_cast<UINT>(surface.Width);result.Height=surface.Height;
    result.Format=preserve_format?surface.Format:DXGI_FORMAT_R8G8B8A8_UNORM;
    result.SampleDesc.Count=1;result.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    result.BufferCount=2;result.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    return result;
}
}
