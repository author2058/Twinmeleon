#pragma once

#include "compositor_types.hpp"

#include <d3d11.h>
#include <wrl/client.h>

namespace twinmeleon
{
// API-only executor for the shared temporal_alignment_shader_source. A is
// materialized once at B's extent, then reused by display and audience layouts.
class d3d11_temporal_alignment
{
public:
    bool normalize(ID3D11DeviceContext *context, ID3D11ShaderResourceView *a,
        ID3D11ShaderResourceView *b, temporal_jitter_compensation_mode mode,
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> &aligned_a,
        ID3D11Buffer *supplied_result = nullptr, bool use_constant_source = false) noexcept;
    HRESULT last_error() const noexcept { return last_error_; }

private:
    bool initialize(ID3D11Device *device) noexcept;
    bool ensure_output(UINT width, UINT height) noexcept;
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> commands_;
    Microsoft::WRL::ComPtr<ID3D11ComputeShader> reset_, score_, select_, compose_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants_, scores_, result_;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> scores_uav_, result_uav_, output_uav_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> output_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> output_view_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    UINT width_ = 0, height_ = 0;
    HRESULT last_error_ = S_OK;
};
} // namespace twinmeleon
