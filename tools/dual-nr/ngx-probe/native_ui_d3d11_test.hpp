#pragma once
#include "output_observation.hpp"
#include <d3dcompiler.h>

inline void NativeUiD3D11StateTest(ID3D11Device* device,ID3D11DeviceContext* context,ID3D11RenderTargetView* target) {
    using namespace ngx_host;
    const char shader[]="struct I{float2 p:POSITION;float2 t:TEXCOORD;float4 c:COLOR;};float4 main(I v):SV_Position{return float4(v.p+v.t*v.c.xy,0,1);}";
    ComPtr<ID3DBlob> code,errors;Check(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&code,&errors),"UI test vertex shader");
    const D3D11_INPUT_ELEMENT_DESC elements[]={
        {"POSITION",0,DXGI_FORMAT_R32G32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,8,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,16,D3D11_INPUT_PER_VERTEX_DATA,0}};
    ComPtr<ID3D11InputLayout> layout;Check(device->CreateInputLayout(elements,3,code->GetBufferPointer(),code->GetBufferSize(),&layout),"UI test input layout");
    const auto metadata=ngx_ui::d3d11::Read(layout.Get());
    if(!metadata.known || metadata.vectors!=2 || metadata.colors!=1)throw std::runtime_error("D3D11 input layout creation was not observed");
    D3D11_BLEND_DESC blend{};auto& color=blend.RenderTarget[0];color.BlendEnable=TRUE; color.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    color.SrcBlend=D3D11_BLEND_SRC_ALPHA;color.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;color.BlendOp=D3D11_BLEND_OP_ADD;
    color.SrcBlendAlpha=D3D11_BLEND_ONE;color.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;color.BlendOpAlpha=D3D11_BLEND_OP_ADD;
    ComPtr<ID3D11BlendState> alpha;Check(device->CreateBlendState(&blend,&alpha),"UI test blend state");
    D3D11_DEPTH_STENCIL_DESC depth{};depth.DepthFunc=D3D11_COMPARISON_ALWAYS;
    ComPtr<ID3D11DepthStencilState> no_depth;Check(device->CreateDepthStencilState(&depth,&no_depth),"UI test depth state");
    context->IASetInputLayout(layout.Get());context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->OMSetBlendState(alpha.Get(),nullptr,~0u);context->OMSetDepthStencilState(no_depth.Get(),0);context->OMSetRenderTargets(1,&target,nullptr);
    auto& tracked=ngx_output::d3d11::targets.at(context);
    if(!tracked.ui.draw.Overlay() || tracked.views[0]!=target || tracked.ui.format!=DXGI_FORMAT_R8G8B8A8_UNORM)throw std::runtime_error("D3D11 UI binding state differs from the public contract");
    {
        ComPtr<ID3D11Resource> scene;target->GetResource(&scene);ComPtr<ID3D11Texture2D> scene_texture;Check(scene.As(&scene_texture),"UI test scene texture");
        D3D11_TEXTURE2D_DESC desc{};scene_texture->GetDesc(&desc);
        ComPtr<ID3D11Texture2D> image;Check(device->CreateTexture2D(&desc,nullptr,&image),"UI test private layer");
        ComPtr<ID3D11RenderTargetView> image_view;Check(device->CreateRenderTargetView(image.Get(),nullptr,&image_view),"UI test layer target");
        ComPtr<ID3D11VertexShader> vs;Check(device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&vs),"UI test vertex program");
        const char pixel_shader[]="float4 main():SV_Target{return float4(0.5,0.25,0.75,0.5);}";
        ComPtr<ID3DBlob> pixel_code;Check(D3DCompile(pixel_shader,sizeof(pixel_shader)-1,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&pixel_code,&errors),"UI test pixel shader");
        ComPtr<ID3D11PixelShader> ps;Check(device->CreatePixelShader(pixel_code->GetBufferPointer(),pixel_code->GetBufferSize(),nullptr,&ps),"UI test pixel program");
        struct Vertex{float position[2],uv[2];unsigned color;};
        const Vertex vertices[]={{{-1,-1},{0,0},~0u},{{-1,3},{0,0},~0u},{{3,-1},{0,0},~0u}};
        const unsigned short indices[]={0,1,2};
        D3D11_BUFFER_DESC buffer{};buffer.ByteWidth=sizeof(vertices);buffer.Usage=D3D11_USAGE_IMMUTABLE;buffer.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA data{vertices,0,0};ComPtr<ID3D11Buffer> vertex_buffer;Check(device->CreateBuffer(&buffer,&data,&vertex_buffer),"UI test vertices");
        buffer.ByteWidth=sizeof(indices);buffer.BindFlags=D3D11_BIND_INDEX_BUFFER;data.pSysMem=indices;
        ComPtr<ID3D11Buffer> index_buffer;Check(device->CreateBuffer(&buffer,&data,&index_buffer),"UI test indices");
        const UINT stride=sizeof(Vertex),offset=0;auto* vertex=vertex_buffer.Get();context->IASetVertexBuffers(0,1,&vertex,&stride,&offset);
        context->IASetIndexBuffer(index_buffer.Get(),DXGI_FORMAT_R16_UINT,0);context->VSSetShader(vs.Get(),nullptr,0);context->PSSetShader(ps.Get(),nullptr,0);
        D3D11_RASTERIZER_DESC raster{};raster.FillMode=D3D11_FILL_SOLID;raster.CullMode=D3D11_CULL_NONE;raster.DepthClipEnable=TRUE;
        ComPtr<ID3D11RasterizerState> rs;Check(device->CreateRasterizerState(&raster,&rs),"UI test rasterizer");context->RSSetState(rs.Get());
        const D3D11_VIEWPORT viewport{0,0,static_cast<float>(desc.Width),static_cast<float>(desc.Height),0,1};context->RSSetViewports(1,&viewport);
        const float green[]={0,1,0,1},old_layer[]={1,1,1,1};context->ClearRenderTargetView(target,green);context->ClearRenderTargetView(image_view.Get(),old_layer);
        ngx_ui::d3d11::DrawLayer layer;layer.Begin(scene.Get(),image_view.Get(),desc.Format);
        ngx_output::d3d11::Begin(scene.Get(),context);context->DrawIndexed(3,0,0);ngx_output::CloseRecording();layer.End();
        if(layer.draws!=1 || ngx_output::Completed())throw std::runtime_error("D3D11 UI draw was duplicated or counted as a scene write");
        ComPtr<ID3D11RenderTargetView> restored;context->OMGetRenderTargets(1,&restored,nullptr);
        if(restored.Get()!=target || tracked.views[0]!=target)throw std::runtime_error("D3D11 UI draw did not restore the caller target");
        desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.MiscFlags=0;
        ComPtr<ID3D11Texture2D> staging;Check(device->CreateTexture2D(&desc,nullptr,&staging),"UI test readback");
        const auto pixel=[&](ID3D11Resource* source){
            context->CopyResource(staging.Get(),source);D3D11_MAPPED_SUBRESOURCE mapped{};Check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"UI test pixel map");
            const auto* values=static_cast<const unsigned char*>(mapped.pData)+(desc.Height/2)*mapped.RowPitch+(desc.Width/2)*4;
            const std::array<unsigned,4> result={values[0],values[1],values[2],values[3]};context->Unmap(staging.Get(),0);return result;
        };
        if(pixel(scene.Get())!=std::array<unsigned,4>{0,255,0,255})throw std::runtime_error("D3D11 UI polluted the scene pixels");
        const auto actual=pixel(image.Get());const unsigned expected[]={64,32,96,128};
        for(unsigned i=0;i<4;++i)if(actual[i]+1<expected[i] || actual[i]>expected[i]+1)throw std::runtime_error("D3D11 redirected UI pixels differ from the alpha contract");
        ComPtr<ID3D11Multithread> threading;Check(context->QueryInterface(IID_PPV_ARGS(&threading)),"UI test protected context");
        const auto previous=threading->SetMultithreadProtected(TRUE);threading->Enter();
        layer.Begin(scene.Get(),image_view.Get(),desc.Format);ngx_output::d3d11::Begin(scene.Get(),context);
        context->DrawIndexedInstanced(3,1,0,0,0);ngx_output::CloseRecording();layer.End();threading->Leave();threading->SetMultithreadProtected(previous);
        if(layer.draws!=1 || ngx_output::Completed() || pixel(scene.Get())!=std::array<unsigned,4>{0,255,0,255})throw std::runtime_error("D3D11 protected context changed UI draw ownership");
        context->OMGetRenderTargets(1,&restored,nullptr);if(restored.Get()!=target){std::cerr<<"protected target="<<restored.Get()<<" scene="<<target<<" layer="<<image_view.Get()<<" cached="<<tracked.views[0]<<std::endl;throw std::runtime_error("D3D11 protected UI binding was not restored");}
        const auto protected_pixel=pixel(image.Get());for(unsigned i=0;i<4;++i)if(protected_pixel[i]+1<expected[i] || protected_pixel[i]>expected[i]+1)throw std::runtime_error("D3D11 protected UI did not start from a transparent layer");
        ngx_output::d3d11::Begin(scene.Get(),context);context->DrawIndexed(3,0,0);ngx_output::CloseRecording();
        if(ngx_output::Completed()!=1)throw std::runtime_error("D3D11 scene draw outside the UI window was lost");
        std::cout<<"{\"native_ui_d3d11_pixels\":true,\"draws\":1,\"scene_unchanged\":true,\"binding_restored\":true,\"protected_context\":true,\"lazy_clear\":true,\"outside_window_is_scene\":true}"<<std::endl;
    }
    context->OMSetBlendState(nullptr,nullptr,~0u);
    if(tracked.ui.draw.Overlay())throw std::runtime_error("D3D11 opaque draw was accepted as UI");
    context->OMSetBlendState(alpha.Get(),nullptr,~0u);context->OMSetDepthStencilState(nullptr,0);
    if(tracked.ui.draw.Overlay())throw std::runtime_error("D3D11 depth-tested draw was accepted as UI");
    context->ClearState();
    if(tracked.ui.draw.Overlay() || !tracked.resources.empty() || tracked.views[0] || tracked.ui.layout)throw std::runtime_error("D3D11 ClearState retained UI bindings");
    std::cout<<"{\"native_ui_d3d11_state\":true,\"creation_metadata\":true,\"binding_updates\":true,\"opaque_and_depth_rejected\":true,\"clear_state\":true}"<<std::endl;
}
