#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace twinmeleon::d3d12_replay_writes {
// These addresses belong to an existing private buffer. Texture resources
// keep an empty range, so an immediate write never needs per-call reflection.
struct BufferRange {
    D3D12_GPU_VIRTUAL_ADDRESS original=0,replacement=0;
    UINT64 bytes=0;
    D3D12_GPU_VIRTUAL_ADDRESS map(D3D12_GPU_VIRTUAL_ADDRESS address) const {
        if(!original || address<original || address-original>=bytes)return 0;
        const auto offset=address-original;
        if((offset&3) || bytes-offset<sizeof(UINT32))
            throw std::runtime_error("WriteBufferImmediate destination exceeds its private buffer or is unaligned");
        return replacement+offset;
    }
};

template<class Map> bool Immediate(ID3D12GraphicsCommandList* list,UINT count,
    const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER* parameters,
    const D3D12_WRITEBUFFERIMMEDIATE_MODE* modes,Map map) {
    std::vector<D3D12_WRITEBUFFERIMMEDIATE_PARAMETER> writes;
    std::vector<D3D12_WRITEBUFFERIMMEDIATE_MODE> selected_modes;
    for(UINT i=0;i<count;++i) {
        const auto destination=map(parameters[i].Dest);
        if(!destination)continue; // Its original write is already preserved.
        if(writes.empty()){writes.reserve(count);if(modes)selected_modes.reserve(count);}
        writes.push_back({destination,parameters[i].Value});
        if(modes)selected_modes.push_back(modes[i]);
    }
    if(writes.empty())return false;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList2> immediate;
    const auto status=list->QueryInterface(IID_PPV_ARGS(&immediate));
    if(FAILED(status))throw std::runtime_error("WriteBufferImmediate command-list interface unavailable HRESULT="+std::to_string(static_cast<unsigned>(status)));
    immediate->WriteBufferImmediate(static_cast<UINT>(writes.size()),writes.data(),modes?selected_modes.data():nullptr);
    return true;
}

inline void FloatClear(ID3D12Device* device,ID3D12GraphicsCommandList* list,
    ID3D12Resource* resource,ID3D12Resource* counter,const D3D12_UNORDERED_ACCESS_VIEW_DESC* description,
    ID3D12DescriptorHeap* shader,UINT shader_offset,ID3D12DescriptorHeap* cpu,UINT cpu_offset,
    const FLOAT* values,UINT count,const D3D12_RECT* rects) {
    const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    auto shader_cpu=shader->GetCPUDescriptorHandleForHeapStart();shader_cpu.ptr+=SIZE_T(shader_offset)*stride;
    auto shader_gpu=shader->GetGPUDescriptorHandleForHeapStart();shader_gpu.ptr+=UINT64(shader_offset)*stride;
    auto clear_cpu=cpu->GetCPUDescriptorHandleForHeapStart();clear_cpu.ptr+=SIZE_T(cpu_offset)*stride;
    device->CreateUnorderedAccessView(resource,counter,description,shader_cpu);
    device->CreateUnorderedAccessView(resource,counter,description,clear_cpu);
    list->SetDescriptorHeaps(1,&shader);
    list->ClearUnorderedAccessViewFloat(shader_gpu,clear_cpu,resource,values,count,rects);
}
}
