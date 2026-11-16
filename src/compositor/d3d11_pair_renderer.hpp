#pragma once

#include "compositor_types.hpp"
#include "layout_animation.hpp"

#include <d3d11.h>
#include <wrl/client.h>

#include <atomic>
#include <cstdint>

namespace twinmeleon
{
// Both DX11 capture and DX12 interop normalize to this renderer's view type.
using d3d11_composition_pair =
    composition_pair<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>>;

class d3d11_pair_renderer
{
public:
    bool initialize(ID3D11Device *device);
    void reset() noexcept;

    bool render(
        ID3D11DeviceContext *context,
        ID3D11RenderTargetView *target,
        ID3D11ShaderResourceView *a,
        ID3D11ShaderResourceView *b,
        std::uint32_t target_width,
        std::uint32_t target_height,
        const pair_render_settings &settings) const;
    const layout_animation_frame& completed_layout(unsigned channel)const{return layout_animations_[channel-1].frame();}
    void reset_audience_layout_animation()const{layout_animations_[1]={};}

    std::uint64_t context_vtable_check_count() const noexcept;
    bool context_vtable_preserved() const noexcept;
    const char *last_failure_operation() const noexcept { return failure_operation_; }
    HRESULT last_failure_result() const noexcept { return failure_result_; }

private:
    bool fail(const char *operation, HRESULT result) const noexcept {
        failure_operation_ = operation;
        failure_result_ = result;
        return false;
    }
    mutable const char *failure_operation_ = "none";
    mutable HRESULT failure_result_ = S_OK;
    mutable std::array<layout_animator,2> layout_animations_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertex_shader_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixel_shader_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth_stencil_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> opaque_alpha_blend_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> deferred_context_;
    mutable std::atomic<std::uint64_t> context_vtable_check_count_ = 0;
    mutable std::atomic<bool> context_vtable_preserved_ = true;
};
} // namespace twinmeleon
