#pragma once

#include "compositor_types.hpp"

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>

namespace twinmeleon
{
class d3d11_pair_renderer;

struct d3d11_capture_frame
{
    ID3D11Texture2D *texture = nullptr;
    ID3D11RenderTargetView *target = nullptr;
    ID3D11ShaderResourceView *view = nullptr;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint64_t frame_id = 0;
    capture_layout layout = capture_layout::side_by_side;
};

class d3d11_capture_compositor
{
public:
    bool initialize(ID3D11Device *device);
    void reset() noexcept;

    capture_layout layout() const noexcept;
    float wipe_position() const noexcept;
    bool divider_enabled() const noexcept;
    capture_layout set_layout(capture_layout layout) noexcept;
    capture_layout cycle_layout() noexcept;
    float set_wipe_position(float position) noexcept;
    float adjust_wipe(float delta) noexcept;
    void set_divider_enabled(bool enabled) noexcept;

    bool compose(
        const d3d11_pair_renderer &renderer,
        ID3D11DeviceContext *context,
        ID3D11ShaderResourceView *a,
        ID3D11ShaderResourceView *b,
        std::uint32_t source_width,
        std::uint32_t source_height,
        DXGI_FORMAT source_format,
        display_mode player_mode,
        float player_wipe_position,
        std::uint64_t frame_id,
        float crop_position = 0.5F);

    const d3d11_capture_frame &frame() const noexcept;

private:
    bool ensure_target(
        std::uint32_t source_width,
        std::uint32_t source_height,
        DXGI_FORMAT source_format);
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view_;
    d3d11_capture_frame frame_;
    std::uint32_t previous_output_width_ = 0, previous_output_height_ = 0;
    bool animation_reset_pending_ = false;
    capture_layout layout_ = capture_layout::follow_player;
    float wipe_position_ = 0.5F;
    bool divider_enabled_ = true;
    DXGI_FORMAT format_ = DXGI_FORMAT_UNKNOWN;
};
} // namespace twinmeleon
