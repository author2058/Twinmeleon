#pragma once
#include <d3d12.h>
#include <cstdint>
#include <stdexcept>
#include "native_descriptor_heaps.hpp"

namespace ngx_source_context {
inline constexpr GUID device_key={0xd74fe8be,0xa2d0,0x4d53,{0xb5,0xde,0x35,0x1e,0xb0,0xcc,0x76,0x51}};
inline constexpr GUID factory_key={0xe56f7521,0x8c4f,0x4b83,{0xb9,0x5a,0x17,0x04,0x7e,0x98,0xd1,0x0f}};
inline void Register(ID3D12Device* device) {
    const auto identity=reinterpret_cast<std::uint64_t>(device);
    const auto result=device->SetPrivateData(device_key,sizeof(identity),&identity);
    if(FAILED(result))throw std::runtime_error("Native NGX device identity registration failed");
}
inline ID3D12Device* Native(ID3D12Device* device) {
    std::uint64_t identity=0;UINT bytes=sizeof(identity);
    if(!device || FAILED(device->GetPrivateData(device_key,&bytes,&identity)) || bytes!=sizeof(identity) || !identity)return device;
    return reinterpret_cast<ID3D12Device*>(identity);
}
inline void RegisterFactory(ID3D12Device* incoming,ID3D12Device* native) {
    if(incoming==native)return;
    const auto identity=reinterpret_cast<std::uint64_t>(incoming);
    if(FAILED(native->SetPrivateData(factory_key,sizeof(identity),&identity)))throw std::runtime_error("NGX recording factory identity registration failed");
}
inline ID3D12Device* Factory(ID3D12Device* device) {
    std::uint64_t identity=0;UINT bytes=sizeof(identity);
    if(FAILED(device->GetPrivateData(factory_key,&bytes,&identity)) || bytes!=sizeof(identity) || !identity)return device;
    return reinterpret_cast<ID3D12Device*>(identity);
}
// A model initialized through the game's device must record through that same
// public interface. Submission receives the separately retained native list.
// Keep this pair together for both source continuation and owned NGX work.
inline HRESULT CreateRecording(ID3D12Device* device,D3D12_COMMAND_LIST_TYPE type,
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator>& allocator,
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList>& application,
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList>& native) {
    auto* factory=Factory(device);
    auto status=factory->CreateCommandAllocator(type,IID_PPV_ARGS(&allocator));if(FAILED(status))return status;
    status=factory->CreateCommandList(0,type,allocator.Get(),nullptr,IID_PPV_ARGS(&application));if(FAILED(status))return status;
    status=application->QueryInterface(continuation::unwrapped_object,reinterpret_cast<void**>(native.GetAddressOf()));
    if(status==E_NOINTERFACE){native=application;return S_OK;}
    return status;
}
}
