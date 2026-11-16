#pragma once
#include <d3d11_4.h>
#include <d3d12.h>
#include <wrl/client.h>

namespace ngx_source {
struct AudienceProducerFence {
    Microsoft::WRL::ComPtr<ID3D12Fence> native;
    Microsoft::WRL::ComPtr<ID3D11Fence> shared;

    bool Bind(ID3D12Device* source,ID3D12Fence* ready,ID3D11Device* consumer) {
        if(native.Get()==ready)return false;
        Microsoft::WRL::ComPtr<ID3D11Device5> device;
        ngx_host::Check(consumer->QueryInterface(IID_PPV_ARGS(&device)),"Audience producer fence device");
        HANDLE handle=nullptr;
        ngx_host::Check(source->CreateSharedHandle(ready,nullptr,GENERIC_ALL,nullptr,&handle),"Audience producer fence handle");
        Microsoft::WRL::ComPtr<ID3D11Fence> replacement;
        const auto result=device->OpenSharedFence(handle,IID_PPV_ARGS(&replacement));
        CloseHandle(handle);
        ngx_host::Check(result,"Audience producer D3D11 fence");
        shared=std::move(replacement);native=ready;
        return true;
    }
};
}
