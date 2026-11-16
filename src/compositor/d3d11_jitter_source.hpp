#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "compositor_types.hpp"
#include "jitter_calibration.hpp"
#include <d3d11_1.h>
#include <wrl/client.h>
#include <string>

namespace twinmeleon
{
// The DX11-only part is constant binding/range access, ordered GPU copies and
// event-query retirement. Discovery addresses, encodings, signs and HLSL are
// shared contracts; DX12 will require a descriptor/root binding adapter.
class d3d11_jitter_source : public jitter_calibration
{
public:
    d3d11_jitter_source() : jitter_calibration("d3d11", {}) {}
    void set_preset(const std::wstring &path);
    void set_enabled(bool value)
    { jitter_calibration::set_enabled(value); snapshot_valid_=result_valid_=false; }
    void poll() { poll_calibration(); }
    bool request_calibration();
    void begin_automatic_calibration()
    {
        if (enabled() && !automatic_attempted_ && phase_ == phase::idle) request_calibration();
    }
    void snapshot_at_a(ID3D11DeviceContext *context, std::uint64_t frame);
    void snapshot_at_input(std::uint64_t frame);
    // Before an opaque feature clears bindings, retain the values at their
    // actual shader use. Binding identities, not pointers, survive calibration.
    void observe_constant_binding(ID3D11DeviceContext *context, std::uint64_t frame,
        UINT stage, UINT slot, ID3D11Buffer *buffer, std::uint64_t offset, std::uint64_t bytes);
    void evaluate_pair(ID3D11DeviceContext *context, ID3D11ShaderResourceView *a,
        std::uint32_t width, std::uint32_t height, temporal_jitter_compensation_mode mode);
    ID3D11Buffer *result() const noexcept { return enabled() && result_valid_ ? result_.Get() : nullptr; }
private:
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    struct readback
    {
        Ptr<ID3D11Buffer> buffer;
        Ptr<ID3D11Query> query;
        bool pending = false;
    };
    bool initialize(ID3D11DeviceContext *context);
    bool initialize_device(ID3D11Device *device);
    void snapshot_constants(ID3D11DeviceContext *context, std::uint64_t frame);
    bool make_buffer(UINT bytes, UINT stride, Ptr<ID3D11Buffer> &buffer,
        Ptr<ID3D11ShaderResourceView> *srv, Ptr<ID3D11UnorderedAccessView> *uav);
    bool make_readback(UINT bytes, readback &target);
    bool poll_readback(ID3D11DeviceContext *context, readback &target, std::vector<std::byte> &data);
    void observe_online_vector(ID3D11DeviceContext *context);
    bool update_shader_constants(ID3D11DeviceContext *context, const std::array<UINT, 8> &values);

    Ptr<ID3D11Device> device_;
    Ptr<ID3D11DeviceContext> commands_;
    Ptr<ID3D11ComputeShader> score_shader_, extract_shader_;
    Ptr<ID3D11Buffer> current_, previous_, candidate_buffer_, scores_, result_, shader_constants_;
    Ptr<ID3D11ShaderResourceView> current_view_, previous_view_, candidates_view_, previous_image_view_;
    Ptr<ID3D11UnorderedAccessView> current_uav_, scores_view_, result_view_;
    Ptr<ID3D11Texture2D> previous_image_;
    Ptr<ID3D11SamplerState> sampler_;
    std::array<readback, 3> sample_reads_;
    readback score_read_;
    readback vector_read_;
    UINT vector_samples_ = 0;
    bool history_frozen_ = false;
    std::uint64_t history_frame_ = UINT64_MAX;
    std::uint64_t history_start_frame_ = 0;
    std::future<std::unique_ptr<d3d11_jitter_source>> preparation_;
    static constexpr UINT slot_bytes = D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT * 16;
    static constexpr UINT calibration_bytes = 6 * D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT * slot_bytes;
};
}
