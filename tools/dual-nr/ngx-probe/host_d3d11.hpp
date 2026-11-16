#pragma once
#include "host_contract.hpp"
#include <d3d11_4.h>
#include <map>

namespace ngx_host {
// The transport stays D3D12. Only the plugin-facing device, context and views
// use D3D11; shared textures/fences connect the two on the same adapter.
class HostD3D11 {
    ComPtr<ID3D12Device> transport_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12Fence> fence12_;
    ComPtr<ID3D11Fence> fence11_;
    UINT64 value_=0;
    struct Imported {ComPtr<ID3D12Resource> owner;ComPtr<ID3D11Resource> view;};
    std::map<ID3D12Resource*,Imported> imported_;
public:
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11DeviceContext4> sync;
    void Init(IDXGIAdapter* adapter,HMODULE provider,ID3D12Device* transport,ID3D12CommandQueue* queue) {
        transport_=transport;queue_=queue;
        auto module=provider?provider:LoadLibraryExW(L"d3d11.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!module)throw std::runtime_error("D3D11 runtime load failed");
        using Create=decltype(&D3D11CreateDevice);
        const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};D3D_FEATURE_LEVEL selected{};
        Check(Function<Create>(module,"D3D11CreateDevice")(adapter,D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,levels,2,D3D11_SDK_VERSION,&device,&selected,&context),"Host D3D11 device");
        Check(context.As(&sync),"Host D3D11 fence context");
        ComPtr<ID3D11Device5> device5;Check(device.As(&device5),"Host D3D11 fence device");
        Check(transport->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&fence12_)),"Host interop fence");
        HANDLE handle=nullptr;Check(transport->CreateSharedHandle(fence12_.Get(),nullptr,GENERIC_ALL,nullptr,&handle),"Host interop fence handle");
        const auto result=device5->OpenSharedFence(handle,IID_PPV_ARGS(&fence11_));CloseHandle(handle);Check(result,"Host D3D11 fence import");
    }
    ID3D11Resource* View(ID3D12Resource* texture) {
        if(!texture)return nullptr;
        if(auto found=imported_.find(texture);found!=imported_.end())return found->second.view.Get();
        ComPtr<ID3D11Device1> device1;Check(device.As(&device1),"Host D3D11 resource device");
        HANDLE handle=nullptr;Check(transport_->CreateSharedHandle(texture,nullptr,GENERIC_ALL,nullptr,&handle),"Host D3D11 texture handle");
        ComPtr<ID3D11Texture2D> view;const auto result=device1->OpenSharedResource1(handle,IID_PPV_ARGS(&view));CloseHandle(handle);Check(result,"Host D3D11 texture import");
        Imported imported;imported.owner=texture;Check(view.As(&imported.view),"Host D3D11 resource view");
        return imported_.emplace(texture,std::move(imported)).first->second.view.Get();
    }
    // Game-facing textures originate at the game-facing API. Besides exposing
    // their creation to observers, this establishes the runtime's resource /
    // device identity before any consumer caches it. Import-only startup can
    // otherwise change GetDevice identity when the first native texture appears.
    ComPtr<ID3D12Resource> CreateTexture(const D3D12_RESOURCE_DESC& desc) {
        D3D11_TEXTURE2D_DESC native{};native.Width=static_cast<UINT>(desc.Width);native.Height=desc.Height;
        native.MipLevels=desc.MipLevels;native.ArraySize=desc.DepthOrArraySize;native.Format=desc.Format;native.SampleDesc=desc.SampleDesc;
        native.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        if(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)native.BindFlags|=D3D11_BIND_RENDER_TARGET;
        if(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)native.BindFlags|=D3D11_BIND_UNORDERED_ACCESS;
        native.MiscFlags=D3D11_RESOURCE_MISC_SHARED|D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
        ComPtr<ID3D11Texture2D> view;Check(device->CreateTexture2D(&native,nullptr,&view),"Host D3D11 texture");
        ComPtr<IDXGIResource1> resource;Check(view.As(&resource),"Host D3D11 shared texture");
        HANDLE handle=nullptr;Check(resource->CreateSharedHandle(nullptr,DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,nullptr,&handle),"Host D3D11 texture export");
        ComPtr<ID3D12Resource> texture;const auto result=transport_->OpenSharedHandle(handle,IID_PPV_ARGS(&texture));CloseHandle(handle);Check(result,"Host D3D12 texture import");
        Imported imported;imported.owner=texture;Check(view.As(&imported.view),"Host D3D11 texture view");
        imported_.emplace(texture.Get(),std::move(imported));return texture;
    }
    void Retire(ID3D12Resource* texture) {imported_.erase(texture);}
    // GPU queue handoff only. The common caller owns CPU completion and pairing.
    void To11() {Check(queue_->Signal(fence12_.Get(),++value_),"Host D3D12 handoff signal");Check(sync->Wait(fence11_.Get(),value_),"Host D3D11 handoff wait");}
    void To12() {Check(sync->Signal(fence11_.Get(),++value_),"Host D3D11 handoff signal");context->Flush();Check(queue_->Wait(fence12_.Get(),value_),"Host D3D12 handoff wait");}
    std::vector<ID3D11Resource*> Views(std::span<ID3D12Resource* const> resources) {std::vector<ID3D11Resource*> result;for(auto* resource:resources)result.push_back(View(resource));return result;}

};
}
