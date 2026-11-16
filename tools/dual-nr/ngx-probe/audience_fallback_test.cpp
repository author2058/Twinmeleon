#include "../../../src/compositor/audience_fallback.hpp"
#include "../../../src/compositor/d3d11_capture_compositor.hpp"
#include "../../../src/compositor/d3d11_pair_renderer.hpp"
#include "audience_selection_test.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace twinmeleon;
void require(bool value,const char* detail){if(!value)throw std::runtime_error(detail);}
int main() {
    try {
        AudienceSelectionTest();
        ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
        require(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
            D3D11_SDK_VERSION,&device,nullptr,&context)),"Fallback test device failed");
        d3d11_pair_renderer renderer;d3d11_capture_compositor output;
        require(renderer.initialize(device.Get()) && output.initialize(device.Get()),"Fallback compositor initialization failed");
        output.set_layout(capture_layout::side_by_side);
        std::array<ComPtr<ID3D11Texture2D>,3> textures;
        std::array<ComPtr<ID3D11ShaderResourceView>,3> views;
        const std::array<unsigned,3> colors{0xff0000ff,0xff00ff00,0xffff0000}; // RGBA red, green, blue.
        D3D11_TEXTURE2D_DESC shape{};shape.Width=8;shape.Height=4;shape.MipLevels=shape.ArraySize=shape.SampleDesc.Count=1;
        shape.Format=DXGI_FORMAT_R8G8B8A8_UNORM;shape.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        for(unsigned i=0;i<3;++i) {
            std::vector<unsigned> pixels(32,colors[i]);D3D11_SUBRESOURCE_DATA data{pixels.data(),32,0};
            require(SUCCEEDED(device->CreateTexture2D(&shape,&data,&textures[i])),"Fallback input texture failed");
            require(SUCCEEDED(device->CreateShaderResourceView(textures[i].Get(),nullptr,&views[i])),"Fallback input view failed");
        }
        ComPtr<ID3D11Texture2D> staging;ID3D11Texture2D* first=nullptr;
        lane_frame_availability available;
        const unsigned masks[]{3,0,1,2,3,0};
        for(unsigned step=0;step<std::size(masks);++step) {
            available.received(masks[step]);const auto mask=available.complete();
            if(step==5) {
                std::vector<unsigned> updated(32,0xff00ffff); // Current game frame is now yellow.
                context->UpdateSubresource(textures[2].Get(),0,nullptr,updated.data(),32,0);
            }
            const auto input=select_audience_inputs(views[0].Get(),views[1].Get(),views[2].Get(),mask);
            require(output.compose(renderer,context.Get(),input.a,input.b,8,4,shape.Format,
                display_mode::full_b,0.5f,step+1),"Fallback composition failed");
            const auto frame=output.frame();
            require(frame.width==16 && frame.height==4,"Fallback changed the output dimensions");
            if(!first) {
                first=frame.texture;D3D11_TEXTURE2D_DESC read{};frame.texture->GetDesc(&read);
                read.Usage=D3D11_USAGE_STAGING;read.BindFlags=read.MiscFlags=0;read.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                require(SUCCEEDED(device->CreateTexture2D(&read,nullptr,&staging)),"Fallback readback failed");
            }
            require(frame.texture==first,"Availability changes recreated the output texture");
            context->CopyResource(staging.Get(),frame.texture);D3D11_MAPPED_SUBRESOURCE data{};
            require(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&data)),"Fallback readback map failed");
            bool equal=true;
            const unsigned native=step==5?0xff00ffff:colors[2];
            for(unsigned y=0;y<4;++y)for(unsigned x=0;x<16;++x) {
                const auto actual=reinterpret_cast<const unsigned*>(static_cast<const unsigned char*>(data.pData)+y*data.RowPitch)[x];
                const auto expected=x<8?((mask&1)?colors[0]:native):((mask&2)?colors[1]:native);
                equal&=actual==expected;
            }
            context->Unmap(staging.Get(),0);
            require(equal,"Current native or available lane pixels differ from expected output");
        }
        std::cout<<"{\"audienceFallback\":true,\"bothMissing\":true,\"aOnly\":true,\"bOnly\":true,\"recovery\":true,\"currentNativeFrame\":true,\"stableOutputTexture\":true,\"gpuPixelsVerified\":true}\n";
        return 0;
    }catch(const std::runtime_error& error){std::cerr<<error.what()<<'\n';return 1;}
}
