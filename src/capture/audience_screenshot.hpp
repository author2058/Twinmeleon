#pragma once
#include "user_screenshot.hpp"
#include "../compositor/d3d11_pair_renderer.hpp"
#include "../compositor/graphics_surface_helpers.hpp"

namespace twinmeleon {
// Called only for a requested screenshot, while the pair's borrowed inputs are
// still protected by their consumer fence. Utility draws do not animate layouts.
inline void capture_audience_screenshot_lanes(user_screenshot& capture,const d3d11_pair_renderer& renderer,
    ID3D11DeviceContext* context,ID3D11ShaderResourceView* a,ID3D11ShaderResourceView* b,
    unsigned width,unsigned height,DXGI_FORMAT format,unsigned unavailable=0) {
    if(!capture.pending_audience_lanes())return;
    try {
        if(!context || !a || !b || !width || !height)throw std::runtime_error("Screenshot audience pair is unavailable");
        Microsoft::WRL::ComPtr<ID3D11Device> device;context->GetDevice(&device);
        D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;
        desc.Format=compatible_view_format(format);desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
        screenshot_check(device->CreateTexture2D(&desc,nullptr,&texture),"Screenshot lane texture");
        screenshot_check(device->CreateRenderTargetView(texture.Get(),nullptr,&target),"Screenshot lane target");
        pair_render_settings settings;settings.show_divider=false;
        for(unsigned side=0;side<2;++side) {
            if(unavailable&(1u<<side)) {
                const float black[]{0,0,0,1};context->ClearRenderTargetView(target.Get(),black);
            } else {
                settings.layout=side?pair_layout::full_b:pair_layout::full_a;
                if(!renderer.render(context,target.Get(),a,b,width,height,settings))
                    throw std::runtime_error(std::string("Screenshot lane composition failed: ")+renderer.last_failure_operation());
            }
            capture.capture(context,texture.Get(),side+1);
        }
    }catch(const std::exception& error){capture.fail(error.what());}
}
}
