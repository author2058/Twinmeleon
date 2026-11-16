#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <vector>
#include <stdexcept>

namespace continuation {
// The same ReShade COM unwrapping interface used by the existing D3D12
// recorder. Native receivers need native heaps even when NGX created them
// through the game's wrapped device. No wrapper layout or binary offset.
inline constexpr GUID unwrapped_object={0x7f2c9a11,0x3b4e,0x4d6a,
    {0x81,0x2f,0x5e,0x9c,0xd3,0x7a,0x1b,0x42}};
inline std::vector<Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>>
NativeDescriptorHeaps(UINT count,ID3D12DescriptorHeap* const* heaps) {
    if(count && !heaps)throw std::runtime_error("D3D12 descriptor heap array is null");
    std::vector<Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>> result;
    result.reserve(count);
    for(UINT i=0;i<count;++i) {
        auto& native=result.emplace_back();
        if(!heaps[i])continue;
        const auto status=heaps[i]->QueryInterface(unwrapped_object,
            reinterpret_cast<void**>(native.GetAddressOf()));
        if(status==E_NOINTERFACE)native=heaps[i];
        else if(FAILED(status))throw std::runtime_error("D3D12 descriptor heap unwrapping failed");
    }
    return result;
}
}
