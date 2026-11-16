#pragma once
#include <d3d12.h>
#include <span>

namespace twinmeleon::d3d12_bound_descriptor_table {
// GPU addresses can be reused after heap retirement. Resolve a table against
// this recording's currently bound heaps, never a process-wide address history.
inline bool resolve(ID3D12Device* device,std::span<ID3D12DescriptorHeap* const> heaps,
    D3D12_GPU_DESCRIPTOR_HANDLE table,D3D12_CPU_DESCRIPTOR_HANDLE& cpu,
    UINT& remaining,UINT& increment,D3D12_DESCRIPTOR_HEAP_TYPE& type) noexcept {
    for(auto* heap:heaps) {
        const auto description=heap->GetDesc();
        if(!(description.Flags&D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE))continue;
        const auto base=heap->GetGPUDescriptorHandleForHeapStart().ptr;
        const auto stride=device->GetDescriptorHandleIncrementSize(description.Type);
        if(table.ptr<base || !stride)continue;
        const auto delta=table.ptr-base;
        if(delta%stride || delta/stride>=description.NumDescriptors)continue;
        const auto index=static_cast<UINT>(delta/stride);
        cpu={heap->GetCPUDescriptorHandleForHeapStart().ptr+SIZE_T(index)*stride};
        remaining=description.NumDescriptors-index;increment=stride;type=description.Type;
        return true;
    }
    return false;
}
}
