#include "d3d11_capture_compositor.hpp"

#include "d3d11_pair_renderer.hpp"
#include "graphics_surface_helpers.hpp"

#include <algorithm>
#include <limits>

namespace twinmeleon
{
bool d3d11_capture_compositor::initialize(ID3D11Device *device)
{
    reset();
    if (device == nullptr)
        return false;

    device_ = device;
    return true;
}

void d3d11_capture_compositor::reset() noexcept
{
    frame_ = {};
    previous_output_width_ = previous_output_height_ = 0;
    animation_reset_pending_ = false;
    format_ = DXGI_FORMAT_UNKNOWN;
    view_.Reset();
    target_.Reset();
    texture_.Reset();
    device_.Reset();
}

capture_layout d3d11_capture_compositor::layout() const noexcept
{
    return layout_;
}

float d3d11_capture_compositor::wipe_position() const noexcept
{
    return wipe_position_;
}

bool d3d11_capture_compositor::divider_enabled() const noexcept
{
    return divider_enabled_;
}

capture_layout d3d11_capture_compositor::set_layout(capture_layout layout) noexcept
{
    if (layout == capture_layout::legacy_split_50_50)
    {
        wipe_position_ = 0.5F;
        layout = capture_layout::wipe;
    }
    if (layout_ == layout)
        return layout_;

    // Follow Player may bypass compose entirely. Invalidate history here so
    // the next independent output cannot animate from the pre-follow layout.
    if (layout_ == capture_layout::follow_player || layout == capture_layout::follow_player)
        animation_reset_pending_ = true;
    layout_ = layout;
    texture_.Reset();
    target_.Reset();
    view_.Reset();
    frame_ = {};
    format_ = DXGI_FORMAT_UNKNOWN;
    return layout_;
}

capture_layout d3d11_capture_compositor::cycle_layout() noexcept
{
    capture_layout next = layout_;
    switch (layout_)
    {
    case capture_layout::full_a:
    case capture_layout::full_b:
    case capture_layout::follow_player:
        next = capture_layout::side_by_side;
        break;
    case capture_layout::side_by_side:
        next = capture_layout::crop_side_by_side;
        break;
    case capture_layout::crop_side_by_side:
        next = capture_layout::top_bottom;
        break;
    case capture_layout::top_bottom:
        next = capture_layout::crop_top_bottom_fill;
        break;
    case capture_layout::crop_top_bottom_fill:
        next = capture_layout::crop_top_bottom;
        break;
    case capture_layout::crop_top_bottom:
        next = capture_layout::wipe;
        break;
    case capture_layout::legacy_split_50_50:
        wipe_position_ = 0.5F;
        next = capture_layout::wipe;
        break;
    case capture_layout::wipe:
        next = capture_layout::follow_player;
        break;
    }
    return set_layout(next);
}

float d3d11_capture_compositor::adjust_wipe(float delta) noexcept
{
    return set_wipe_position(wipe_position_ + delta);
}

float d3d11_capture_compositor::set_wipe_position(float position) noexcept
{
    wipe_position_ = std::clamp(position, 0.0F, 1.0F);
    return wipe_position_;
}

void d3d11_capture_compositor::set_divider_enabled(bool enabled) noexcept
{
    divider_enabled_ = enabled;
}

bool d3d11_capture_compositor::ensure_target(
    std::uint32_t source_width,
    std::uint32_t source_height,
    DXGI_FORMAT source_format)
{
    if (device_ == nullptr || source_width == 0 || source_height == 0)
        return false;

    std::uint32_t output_width = source_width;
    std::uint32_t output_height = source_height;
    if (layout_ == capture_layout::side_by_side)
    {
        if (source_width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION / 2U)
            return false;
        output_width = source_width * 2U;
    }
    else if (layout_ == capture_layout::top_bottom)
    {
        if (source_height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION / 2U)
            return false;
        output_height = source_height * 2U;
    }
    else if (layout_ == capture_layout::crop_top_bottom)
    {
        output_width = source_height;
        output_height = (source_height * 16U + 4U) / 9U;
        if (output_height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)
            return false;
    }

    const DXGI_FORMAT output_format = compatible_view_format(source_format);
    if (texture_ != nullptr && frame_.width == output_width && frame_.height == output_height && format_ == output_format)
        return true;

    frame_ = {};
    view_.Reset();
    target_.Reset();
    texture_.Reset();
    format_ = DXGI_FORMAT_UNKNOWN;

    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = output_width;
    desc.Height = output_height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = output_format;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    if (FAILED(device_->CreateTexture2D(&desc, nullptr, &texture_)) ||
        FAILED(device_->CreateRenderTargetView(texture_.Get(), nullptr, &target_)) ||
        FAILED(device_->CreateShaderResourceView(texture_.Get(), nullptr, &view_)))
    {
        view_.Reset();
        target_.Reset();
        texture_.Reset();
        return false;
    }

    format_ = output_format;
    frame_.texture = texture_.Get();
    frame_.target = target_.Get();
    frame_.view = view_.Get();
    frame_.width = output_width;
    frame_.height = output_height;
    frame_.layout = layout_;
    return true;
}

bool d3d11_capture_compositor::compose(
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
    float crop_position)
{
    if (!ensure_target(source_width, source_height, source_format))
        return false;

    pair_render_settings settings = {};
    settings.animation_channel=2;
    settings.show_divider = false;
    settings.crop_position = crop_position;
    switch (layout_)
    {
    case capture_layout::follow_player:
        settings.layout = player_pair_layout(player_mode);
        settings.split_position = std::clamp(player_wipe_position, 0.0F, 1.0F);
        settings.show_divider = settings.layout == pair_layout::split && divider_enabled_ &&
            settings.split_position > 0.0F && settings.split_position < 1.0F;
        break;
    case capture_layout::full_a:
        settings.layout = pair_layout::full_a;
        break;
    case capture_layout::full_b:
        settings.layout = pair_layout::full_b;
        break;
    case capture_layout::side_by_side:
        settings.layout = pair_layout::side_by_side;
        break;
    case capture_layout::crop_side_by_side:
        settings.layout = pair_layout::crop_side_by_side;
        settings.crop_scale_x = 0.5F;
        break;
    case capture_layout::top_bottom:
        settings.layout = pair_layout::top_bottom;
        break;
    case capture_layout::crop_top_bottom_fill:
        settings.layout = pair_layout::crop_top_bottom_fill;
        break;
    case capture_layout::crop_top_bottom:
    {
        settings.layout = pair_layout::crop_top_bottom;
        const float source_aspect = static_cast<float>(source_width) / static_cast<float>(source_height);
        const float slot_aspect = (2.0F * static_cast<float>(frame_.width)) / static_cast<float>(frame_.height);
        if (source_aspect > slot_aspect)
            settings.crop_scale_x = slot_aspect / source_aspect;
        else
            settings.crop_scale_y = source_aspect / slot_aspect;
        break;
    }
    case capture_layout::legacy_split_50_50:
        settings.layout = pair_layout::split;
        settings.split_position = 0.5F;
        settings.show_divider = divider_enabled_;
        break;
    case capture_layout::wipe:
        settings.layout = pair_layout::split;
        settings.split_position = wipe_position_;
        settings.show_divider = divider_enabled_ && wipe_position_ > 0.0F && wipe_position_ < 1.0F;
        break;
    }

    // Only the audience channel owns this output canvas. A new aspect cuts to
    // its endpoint; same-aspect layout changes keep their existing animation.
    const bool resized = previous_output_width_ != frame_.width || previous_output_height_ != frame_.height;
    if (animation_reset_pending_ || (resized && (previous_output_width_ == 0 || previous_output_height_ == 0 ||
        std::uint64_t(previous_output_width_) * frame_.height != std::uint64_t(frame_.width) * previous_output_height_)))
        renderer.reset_audience_layout_animation();

    if (!renderer.render(context, target_.Get(), a, b, frame_.width, frame_.height,
            settings))
        return false;

    frame_.frame_id = frame_id;
    frame_.layout = layout_;
    animation_reset_pending_ = false;
    previous_output_width_ = frame_.width;
    previous_output_height_ = frame_.height;
    return true;
}

const d3d11_capture_frame &d3d11_capture_compositor::frame() const noexcept
{
    return frame_;
}
} // namespace twinmeleon
