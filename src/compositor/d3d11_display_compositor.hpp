#pragma once

#include "compositor_types.hpp"

#include <d3d11.h>

#include <cstdint>

namespace twinmeleon
{
class d3d11_pair_renderer;

class d3d11_display_compositor
{
public:
    display_mode mode() const noexcept;
    float wipe_position() const noexcept;
    bool divider_enabled() const noexcept;

    display_mode set_mode(display_mode mode) noexcept;
    display_mode cycle_mode() noexcept;
    float set_wipe_position(float position) noexcept;
    void set_crop_position(float position) noexcept;
    float adjust_wipe(float delta) noexcept;
    void set_divider_enabled(bool enabled) noexcept;

    bool present(
        const d3d11_pair_renderer &renderer,
        ID3D11DeviceContext *context,
        ID3D11RenderTargetView *game_target,
        ID3D11ShaderResourceView *a,
        ID3D11ShaderResourceView *b,
        std::uint32_t width,
        std::uint32_t height,
        bool b_matches_game_target = true) const;

private:
    display_mode mode_ = display_mode::full_b;
    float wipe_position_ = 0.5F;
    bool divider_enabled_ = true;
    float crop_position_ = 0.5F;
};
} // namespace twinmeleon
