#pragma once
#include "native_ui_draw_layer.hpp"
#include <iostream>

inline void NativeUiDrawContractTest() {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.NumRenderTargets=1;desc.RTVFormats[0]=DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    auto& blend=desc.BlendState.RenderTarget[0];blend.BlendEnable=TRUE;
    blend.SrcBlend=D3D12_BLEND_SRC_ALPHA;blend.DestBlend=D3D12_BLEND_INV_SRC_ALPHA;blend.BlendOp=D3D12_BLEND_OP_ADD;
    blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA;blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
    D3D12_INPUT_ELEMENT_DESC inputs[3]{};
    inputs[0].Format=inputs[1].Format=DXGI_FORMAT_R32G32_FLOAT;inputs[2].Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.InputLayout={inputs,3};
    unsigned checks=0;
    const auto expect=[&](bool actual,bool expected){++checks;if(actual!=expected)throw std::runtime_error("Native UI public draw contract mismatch");};
    auto contract=ngx_ui::Describe(desc);expect(contract.draw.Overlay(),true);
    auto changed=contract.draw;changed.alpha_blend=false;expect(changed.Overlay(),false);
    changed=contract.draw;changed.alpha_union=false;expect(changed.Overlay(),false);
    changed=contract.draw;changed.depth=true;expect(changed.Overlay(),false);
    changed=contract.draw;changed.stencil=true;expect(changed.Overlay(),false);
    changed=contract.draw;changed.triangles=false;expect(changed.Overlay(),false);
    changed=contract.draw;changed.targets=2;expect(changed.Overlay(),false);
    changed=contract.draw;changed.vector2_attributes=0;expect(changed.Overlay(),false);
    changed=contract.draw;changed.color_attributes=0;expect(changed.Overlay(),false);
    auto* target=reinterpret_cast<ID3D12Resource*>(0x1000);
    ngx_ui::DrawLayer layer;layer.Begin(target,{16},contract.format,1);
    expect(layer.Accepts(contract,target,true,1),true);
    expect(layer.Accepts(contract,reinterpret_cast<ID3D12Resource*>(0x2000),true,1),false);
    expect(layer.Accepts(contract,target,false,1),false);
    expect(layer.Accepts(contract,target,true,0),false);
    auto unknown=contract;unknown.known=false;expect(layer.Accepts(unknown,target,true,1),false);
    auto other_format=contract;other_format.format=DXGI_FORMAT_R8G8B8A8_UNORM;expect(layer.Accepts(other_format,target,true,1),false);
    layer.End();expect(ngx_ui::DrawLayer::active==nullptr,true);
    // An ordinary fullscreen FX has no textured/color vertex layout, even if
    // its alpha state happens to match the overlay renderer.
    desc.InputLayout={};expect(ngx_ui::Describe(desc).draw.Overlay(),false);
    std::cout<<"{\"nativeUiDrawContract\":true,\"checks\":"<<checks<<",\"pluginIdentity\":false}"<<std::endl;
}
