#pragma once
#include "native_ui_draw_contract.hpp"
#include "host_contract.hpp"

namespace ngx_ui {
// Our metadata follows the real PSO lifetime. No growing map of retired plugin
// PSOs, private shader addresses or bytecode fingerprints is retained.
inline constexpr GUID contract_guid={0x8cf71a39,0x08b7,0x45bc,{0xb8,0xd3,0x0c,0xa1,0xfb,0xb2,0x4a,0x69}};
struct PipelineContract {
    DrawContract draw;
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    bool known=false,reported=false;
};
inline PipelineContract Describe(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc) {
    PipelineContract result;auto& state=result.draw;const auto& blend=desc.BlendState.RenderTarget[0];
    state.alpha_blend=blend.BlendEnable && !blend.LogicOpEnable && blend.BlendOp==D3D12_BLEND_OP_ADD
        && (blend.SrcBlend==D3D12_BLEND_SRC_ALPHA || blend.SrcBlend==D3D12_BLEND_ONE) && blend.DestBlend==D3D12_BLEND_INV_SRC_ALPHA;
    state.alpha_union=blend.BlendOpAlpha==D3D12_BLEND_OP_ADD && blend.SrcBlendAlpha==D3D12_BLEND_ONE && blend.DestBlendAlpha==D3D12_BLEND_INV_SRC_ALPHA;
    state.depth=desc.DepthStencilState.DepthEnable!=FALSE;state.stencil=desc.DepthStencilState.StencilEnable!=FALSE;
    state.triangles=desc.PrimitiveTopologyType==D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;state.targets=desc.NumRenderTargets;
    for(unsigned i=0;i<desc.InputLayout.NumElements;++i) {
        const auto format=desc.InputLayout.pInputElementDescs[i].Format;
        state.vector2_attributes+=format==DXGI_FORMAT_R32G32_FLOAT;
        state.color_attributes+=format==DXGI_FORMAT_R8G8B8A8_UNORM || format==DXGI_FORMAT_B8G8R8A8_UNORM;
    }
    result.format=desc.RTVFormats[0];result.known=true;return result;
}
inline PipelineContract Read(ID3D12PipelineState* pipeline) {
    PipelineContract result;UINT bytes=sizeof(result);
    if(!pipeline)return {};
    const auto status=pipeline->GetPrivateData(contract_guid,&bytes,&result);
    if(status==DXGI_ERROR_NOT_FOUND)return {};
    ngx_host::Check(status,"Host UI public pipeline metadata read");
    if(bytes!=sizeof(result))throw std::runtime_error("Host UI pipeline metadata size differs from its owned contract");
    return result;
}
inline void Store(ID3D12PipelineState* pipeline,const PipelineContract& value) {
    ngx_host::Check(pipeline->SetPrivateData(contract_guid,sizeof(value),&value),"Host UI public pipeline metadata");
}
struct DrawLayer {
    // Only the host's current scene target is eligible. Other render targets,
    // full-screen FX and all later ReShade GUI drawing remain untouched.
    ID3D12Resource* scene=nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE target{};
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    unsigned sequence=0,draws=0;
    inline static DrawLayer* active=nullptr;
    void Begin(ID3D12Resource* current,D3D12_CPU_DESCRIPTOR_HANDLE view,DXGI_FORMAT view_format,unsigned frame) {
        scene=current;target=view;format=view_format;sequence=frame;draws=0;active=this;
    }
    void End() {if(active==this)active=nullptr;}
    ~DrawLayer(){End();}
    bool Accepts(const PipelineContract& pipeline,ID3D12Resource* current,bool indexed,unsigned instances) const {
        return indexed && instances==1 && current==scene && pipeline.known && pipeline.format==format && pipeline.draw.Overlay();
    }
};
}
