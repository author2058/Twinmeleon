#pragma once
#include "host_d3d11.hpp"
#include "../input-probe/native_ui_transport.hpp"

namespace ngx_host {
// Legacy NGX-only routes still need a transparent menu Present. Scene routes
// use PresentScene, including its HDR normalization and split public callbacks.
class HostD3D11Menu {
    inline static HostD3D11Menu* active_=nullptr;
    using Event=void(*)(reshade::addon_event,void*);
    Event unregister_=nullptr;
    HostD3D11* graphics_=nullptr;
    reshade::api::effect_runtime* runtime_=nullptr;
    ComPtr<IDXGISwapChain3> chain_;
    ComPtr<ID3D11RenderTargetView> target_;
    ComPtr<ID3D12Resource> image_;
    unsigned captures_=0;
    static void Capture(reshade::api::effect_runtime* runtime) {
        if(!active_ || runtime!=active_->runtime_)return;
        auto& self=*active_;
        runtime->get_command_queue()->get_immediate_command_list()->copy_resource(runtime->get_current_back_buffer(),{reinterpret_cast<uint64_t>(self.graphics_->View(self.image_.Get()))});
        ++self.captures_;
    }
public:
    ~HostD3D11Menu(){if(unregister_)unregister_(reshade::addon_event::reshade_present,reinterpret_cast<void*>(&Capture));if(active_==this)active_=nullptr;}
    void Init(HostD3D11* graphics,ID3D12Device* device,IDXGISwapChain1* chain,reshade::api::effect_runtime* runtime,HMODULE provider) {
        graphics_=graphics;runtime_=runtime;Check(chain->QueryInterface(IID_PPV_ARGS(&chain_)),"D3D11 menu swapchain");
        ComPtr<ID3D11Texture2D> buffer;Check(chain_->GetBuffer(0,IID_PPV_ARGS(&buffer)),"D3D11 menu buffer");
        D3D11_TEXTURE2D_DESC native{};buffer->GetDesc(&native);
        if(native.Format!=DXGI_FORMAT_R8G8B8A8_UNORM)throw std::runtime_error("NGX-only menu requires RGBA8 swapchain");
        Check(graphics_->device->CreateRenderTargetView(buffer.Get(),nullptr,&target_),"D3D11 menu target");
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=native.Width;desc.Height=native.Height;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=native.Format;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        image_=Texture(device,desc,true,D3D12_RESOURCE_STATE_COMMON);graphics_->View(image_.Get());
        unregister_=Function<Event>(provider,"ReShadeUnregisterEvent");active_=this;
        Function<Event>(provider,"ReShadeRegisterEvent")(reshade::addon_event::reshade_present,reinterpret_cast<void*>(&Capture));
    }
    void Draw(input_probe::NativeUiTransport& ui,unsigned sequence,DWORD(*remaining)(),POINT cursor) {
        captures_=0;graphics_->To11();const FLOAT clear[4]{};graphics_->context->ClearRenderTargetView(target_.Get(),clear);
        Check(chain_->Present(0,0),"D3D11 menu Present");
        if(captures_!=1)throw std::runtime_error("D3D11 menu lacks its public post-overlay capture");
        graphics_->To12();ui.Capture(image_.Get(),D3D12_RESOURCE_STATE_COMMON,sequence,remaining,cursor);
    }
};
}
