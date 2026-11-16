#pragma once
#include <d3d12.h>
#include <wrl/client.h>

namespace twinmeleon::d3d12_replay_retirement {
// Explicit restart only. The queue marker covers every earlier private use,
// including a partially completed frame; it adds no per-frame CPU/GPU wait.
inline HRESULT wait(ID3D12CommandQueue* queue,Microsoft::WRL::ComPtr<ID3D12Fence>& fence,UINT64 value) noexcept {
    if(!queue)return S_OK;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    auto result=queue->GetDevice(IID_PPV_ARGS(&device));if(FAILED(result))return result;
    if(!fence) {
        result=device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence));
        if(FAILED(result))return result;
    }
    result=queue->Signal(fence.Get(),value);if(FAILED(result))return result;
    result=fence->SetEventOnCompletion(value,nullptr);if(FAILED(result))return result;
    return device->GetDeviceRemovedReason();
}
}
