#include "../src/compositor/d3d11_pair_renderer.hpp"
#include <array>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

using Microsoft::WRL::ComPtr;
using namespace twinmeleon;
namespace {
void require(bool value,const char* message) {if(!value)throw std::runtime_error(message);}

// Only ExecuteCommandList is invoked on this test double. Real GPU work is
// delegated to the WARP context; its own dispatch table is never modified.
struct changing_dispatch {
    void** table;
    ID3D11DeviceContext* real;
    std::array<void*,72> first{},second{};
    unsigned submissions=0;
    static void STDMETHODCALLTYPE execute(ID3D11DeviceContext* context,ID3D11CommandList* list,BOOL restore) {
        auto& self=*reinterpret_cast<changing_dispatch*>(context);
        self.real->ExecuteCommandList(list,restore);
        self.table=++self.submissions%2?self.second.data():self.first.data();
    }
    explicit changing_dispatch(ID3D11DeviceContext* context):real(context) {
        first[58]=second[58]=reinterpret_cast<void*>(&execute);
        table=first.data();
    }
    ID3D11DeviceContext* get(){return reinterpret_cast<ID3D11DeviceContext*>(this);}
};
}

void run_pair_dispatch_gpu_tests() {
    try {
        ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
        require(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
            D3D11_SDK_VERSION,&device,nullptr,&context)),"WARP device creation failed");
        d3d11_pair_renderer renderer;require(renderer.initialize(device.Get()),"Pair renderer initialization failed");
        changing_dispatch dispatch(context.Get());
        D3D11_TEXTURE2D_DESC desc{};desc.Width=8;desc.Height=4;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        std::array<ComPtr<ID3D11Texture2D>,2> inputs;std::array<ComPtr<ID3D11ShaderResourceView>,2> views;
        for(unsigned side=0;side<2;++side) {
            std::array<unsigned,32> pixels;pixels.fill(side?0xffff0000u:0xff0000ffu);
            D3D11_SUBRESOURCE_DATA data{pixels.data(),32,0};
            require(SUCCEEDED(device->CreateTexture2D(&desc,&data,&inputs[side])),"Input texture failed");
            require(SUCCEEDED(device->CreateShaderResourceView(inputs[side].Get(),nullptr,&views[side])),"Input view failed");
        }
        desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> output,staging;ComPtr<ID3D11RenderTargetView> target;
        require(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&output)),"Output texture failed");
        require(SUCCEEDED(device->CreateRenderTargetView(output.Get(),nullptr,&target)),"Output view failed");
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        require(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&staging)),"Readback texture failed");
        const auto read=[&] {
            context->CopyResource(staging.Get(),output.Get());D3D11_MAPPED_SUBRESOURCE mapped{};
            require(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Readback map failed");
            std::array<unsigned,8> row{};std::memcpy(row.data(),mapped.pData,row.size()*sizeof(unsigned));
            context->Unmap(staging.Get(),0);return row;
        };
        pair_render_settings settings;settings.layout=pair_layout::full_b;settings.show_divider=false;
        require(renderer.render(dispatch.get(),target.Get(),views[0].Get(),views[1].Get(),8,4,settings),
            "Dispatch change incorrectly rejected a completed Full B draw");
        for(const auto pixel:read())require(pixel==0xffff0000u,"Full B pixels differ");
        settings.layout=pair_layout::full_a;
        require(renderer.render(dispatch.get(),target.Get(),views[0].Get(),views[1].Get(),8,4,settings),
            "Dispatch observation latched subsequent draws off");
        for(const auto pixel:read())require(pixel==0xff0000ffu,"Full A pixels differ");
        settings.layout=pair_layout::divider_overlay;settings.show_divider=true;
        require(renderer.render(dispatch.get(),target.Get(),nullptr,nullptr,8,4,settings),"Divider draw was rejected");
        const auto divided=read();require(divided[0]==0xff0000ffu && divided[7]==0xff0000ffu,"Divider changed the scene outside its width");
        require(((divided[3]>>8)&255)>180 && (divided[3]&255)<30,"Divider pixels are missing");
        require(dispatch.submissions==3 && renderer.context_vtable_check_count()==3,"Submission diagnostics differ");
        require(!renderer.context_vtable_preserved(),"Dispatch changes were not observed");
        std::cout<<"{\"dispatchChangeObserved\":true,\"subsequentDrawsWork\":true,\"fullABPixels\":true,\"dividerPixels\":true}\n";
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';std::exit(EXIT_FAILURE);}
}
