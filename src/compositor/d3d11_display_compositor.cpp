#include "d3d11_display_compositor.hpp"

#include "d3d11_pair_renderer.hpp"

#include <algorithm>

namespace twinmeleon
{
display_mode d3d11_display_compositor::mode() const noexcept
{
    return mode_;
}

float d3d11_display_compositor::wipe_position() const noexcept
{
    return wipe_position_;
}

bool d3d11_display_compositor::divider_enabled() const noexcept
{
    return divider_enabled_;
}

display_mode d3d11_display_compositor::set_mode(display_mode mode) noexcept
{
    if (mode == display_mode::legacy_split_50_50)
    {
        wipe_position_ = 0.5F;
        mode = display_mode::wipe;
    }
    mode_ = mode;
    return mode_;
}

display_mode d3d11_display_compositor::cycle_mode() noexcept
{
    switch (mode_)
    {
    case display_mode::full_b:
        mode_ = display_mode::full_a;
        break;
    case display_mode::full_a:
        mode_ = display_mode::wipe;
        break;
    case display_mode::legacy_split_50_50:
        wipe_position_ = 0.5F;
        mode_ = display_mode::wipe;
        break;
    default:
        mode_ = display_mode::full_b;
        break;
    }
    return mode_;
}

float d3d11_display_compositor::adjust_wipe(float delta) noexcept
{
    return set_wipe_position(wipe_position_ + delta);
}

float d3d11_display_compositor::set_wipe_position(float position) noexcept
{
    wipe_position_ = std::clamp(position, 0.0F, 1.0F);
    return wipe_position_;
}

void d3d11_display_compositor::set_crop_position(float position) noexcept
{
    crop_position_ = std::clamp(position, 0.0F, 1.0F);
}

void d3d11_display_compositor::set_divider_enabled(bool enabled) noexcept
{
    divider_enabled_ = enabled;
}

bool d3d11_display_compositor::present(
    const d3d11_pair_renderer &renderer,
    ID3D11DeviceContext *context,
    ID3D11RenderTargetView *game_target,
    ID3D11ShaderResourceView *a,
    ID3D11ShaderResourceView *b,
    std::uint32_t width,
    std::uint32_t height,
    bool b_matches_game_target) const
{
    const auto& completed=renderer.completed_layout(1);
    if (mode_ == display_mode::full_b && b_matches_game_target && layout_animation_duration.load(std::memory_order_relaxed)<=0 &&
        completed.valid && !completed.active && completed.to_layout==static_cast<unsigned>(pair_layout::full_b))
        return true;

    pair_render_settings settings = {};
    settings.animation_channel=1;
    settings.layout = player_pair_layout(mode_);
    settings.crop_position = crop_position_;
    settings.split_position = mode_ == display_mode::legacy_split_50_50 ? 0.5F : wipe_position_;
    settings.show_divider = settings.layout == pair_layout::split && divider_enabled_ &&
        settings.split_position > 0.0F && settings.split_position < 1.0F;

    return renderer.render(context, game_target, a, b, width, height, settings);
}
} // namespace twinmeleon
