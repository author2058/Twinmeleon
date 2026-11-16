#pragma once
#include "native_ui_draw_contract.hpp"
#include "host_contract.hpp"
#include <d3d11.h>

namespace ngx_ui::d3d11 {
inline constexpr GUID layout_guid={0x692790f5,0x3db7,0x4d20,{0xa0,0x29,0xe9,0x13,0x49,0xf1,0x61,0xb0}};
struct Layout {
    unsigned vectors=0,colors=0;
    bool known=false,reported=false;
};
inline Layout Describe(const D3D11_INPUT_ELEMENT_DESC* elements,unsigned count) {
    Layout value;value.known=true;
    for(unsigned i=0;i<count;++i){value.vectors+=elements[i].Format==DXGI_FORMAT_R32G32_FLOAT;
        value.colors+=elements[i].Format==DXGI_FORMAT_R8G8B8A8_UNORM || elements[i].Format==DXGI_FORMAT_B8G8R8A8_UNORM;}
    return value;
}
inline Layout Read(ID3D11InputLayout* layout) {
    if(!layout)return {};
    Layout value;UINT bytes=sizeof(value);const auto result=layout->GetPrivateData(layout_guid,&bytes,&value);
    if(result==DXGI_ERROR_NOT_FOUND)return {};
    ngx_host::Check(result,"D3D11 UI input layout metadata read");
    if(bytes!=sizeof(value))throw std::runtime_error("D3D11 UI input layout metadata size differs from its contract");
    return value;
}
inline void Store(ID3D11InputLayout* layout,const Layout& value) {
    ngx_host::Check(layout->SetPrivateData(layout_guid,sizeof(value),&value),"D3D11 UI input layout metadata");
}
struct State {
    DrawContract draw;
    Layout attributes;
    ID3D11InputLayout* layout=nullptr;
    ID3D11BlendState* blend=nullptr;
    ID3D11DepthStencilState* depth=nullptr;
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    bool empty_layout_reported=false;
    State(){draw.depth=true;}
    void Input(ID3D11InputLayout* value) {
        if(layout==value)return;layout=value;attributes=Read(value);
        draw.vector2_attributes=attributes.vectors;draw.color_attributes=attributes.colors;
    }
    void Blend(ID3D11BlendState* value) {
        if(blend==value)return;blend=value;
        D3D11_BLEND_DESC desc{};if(value)value->GetDesc(&desc);const auto& target=desc.RenderTarget[0];
        draw.alpha_blend=target.BlendEnable && target.BlendOp==D3D11_BLEND_OP_ADD
            && (target.SrcBlend==D3D11_BLEND_SRC_ALPHA || target.SrcBlend==D3D11_BLEND_ONE) && target.DestBlend==D3D11_BLEND_INV_SRC_ALPHA;
        draw.alpha_union=target.BlendOpAlpha==D3D11_BLEND_OP_ADD && target.SrcBlendAlpha==D3D11_BLEND_ONE && target.DestBlendAlpha==D3D11_BLEND_INV_SRC_ALPHA;
    }
    void Depth(ID3D11DepthStencilState* value) {
        if(depth==value)return;depth=value;D3D11_DEPTH_STENCIL_DESC desc{};desc.DepthEnable=TRUE;if(value)value->GetDesc(&desc);
        draw.depth=desc.DepthEnable!=FALSE;draw.stencil=desc.StencilEnable!=FALSE;
    }
};
struct DrawLayer {
    ID3D11Resource* scene=nullptr;
    ID3D11RenderTargetView* target=nullptr;
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    unsigned draws=0;
    inline static DrawLayer* active=nullptr;
    void Begin(ID3D11Resource* current,ID3D11RenderTargetView* view,DXGI_FORMAT view_format) {
        scene=current;target=view;format=view_format;draws=0;active=this;
    }
    void End(){if(active==this)active=nullptr;}
    ~DrawLayer(){End();}
    bool Accepts(const State& state,ID3D11Resource* current,bool indexed,unsigned instances) const {
        return indexed && instances==1 && current==scene && state.attributes.known && state.format==format && state.draw.Overlay();
    }
};
}
