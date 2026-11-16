#pragma once
#include "callback_bindings.hpp"
#include <d3d11.h>
#include <d3d12.h>
#include <atomic>
#include <sstream>
#include <stdexcept>
namespace ngx_callbacks {
// One host owns one NGX device contract. Only local callable addresses are
// installed; the source application's code/data pointers never cross IPC.
inline ID3D12Device* device12=nullptr;
inline ID3D11Device* device11=nullptr;
inline std::atomic<HRESULT> allocation_error{S_OK};
inline std::atomic<unsigned long long> allocations{},releases{};
inline void Initialize(ID3D12Device* d12,ID3D11Device* d11) {device12=d12;device11=d11;}
inline void Failed(HRESULT result) {if(FAILED(result)){HRESULT empty=S_OK;allocation_error.compare_exchange_strong(empty,result);}}
inline void __cdecl Allocate12(D3D12_RESOURCE_DESC* description,int state,D3D12_HEAP_PROPERTIES* heap,ID3D12Resource** output) {
    if(!output){Failed(E_POINTER);return;}*output=nullptr;
    if(!device12 || !description || !heap){Failed(E_POINTER);return;}
    const auto result=device12->CreateCommittedResource(heap,D3D12_HEAP_FLAG_NONE,description,static_cast<D3D12_RESOURCE_STATES>(state),nullptr,IID_PPV_ARGS(output));
    Failed(result);if(SUCCEEDED(result))++allocations;
}
inline void __cdecl AllocateBuffer11(D3D11_BUFFER_DESC* description,ID3D11Buffer** output) {
    if(!output){Failed(E_POINTER);return;}*output=nullptr;
    if(!device11 || !description){Failed(E_POINTER);return;}
    const auto result=device11->CreateBuffer(description,nullptr,output);Failed(result);if(SUCCEEDED(result))++allocations;
}
inline void __cdecl AllocateTexture11(D3D11_TEXTURE2D_DESC* description,ID3D11Texture2D** output) {
    if(!output){Failed(E_POINTER);return;}*output=nullptr;
    if(!device11 || !description){Failed(E_POINTER);return;}
    const auto result=device11->CreateTexture2D(description,nullptr,output);Failed(result);if(SUCCEEDED(result))++allocations;
}
inline void __cdecl Release(IUnknown* resource) {if(resource){resource->Release();++releases;}}
inline void* Resolve(ngx_parameters::LocalCallback callback) {
    using enum ngx_parameters::LocalCallback;
    switch(callback){
    case resource12:if(device12)return reinterpret_cast<void*>(&Allocate12);break;
    case buffer11:if(device11)return reinterpret_cast<void*>(&AllocateBuffer11);break;
    case texture11:if(device11)return reinterpret_cast<void*>(&AllocateTexture11);break;
    case release:return reinterpret_cast<void*>(&Release);
    default:break;
    }
    throw std::runtime_error("NGX allocator callback requires its local graphics API device");
}
inline void Check() {
    const auto error=allocation_error.load();
    if(FAILED(error)){std::ostringstream text;text<<"NGX local resource callback failed HRESULT=0x"<<std::hex<<static_cast<unsigned>(error);throw std::runtime_error(text.str());}
}
}
