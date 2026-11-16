#pragma once

#include <cstdint>
#include "layout_animation_types.hpp"

namespace twinmeleon
{
enum class pair_layout : std::uint32_t
{
    full_a = 0,
    full_b = 1,
    split = 2,
    side_by_side = 3,
    top_bottom = 4,
    crop_side_by_side = 5,
    crop_top_bottom = 6,
    divider_overlay = 7,
    player_side_by_side = 8,
    player_top_bottom = 9,
    player_crop_top_bottom = 10,
    player_crop_side_by_side = 11,
    crop_top_bottom_fill = 12,
    // Internal publish pass, never a user-selectable layout.
    opaque_alpha = 13,
};

enum class display_mode : std::uint32_t
{
    full_b = 0,
    full_a = 1,
    legacy_split_50_50 = 2,
    wipe = 3,
    side_by_side = 4,
    crop_side_by_side = 5,
    top_bottom = 6,
    crop_top_bottom = 7,
    crop_top_bottom_fill = 8,
};

constexpr pair_layout player_pair_layout(display_mode mode) noexcept
{
    switch (mode)
    {
    case display_mode::full_a: return pair_layout::full_a;
    case display_mode::full_b: return pair_layout::full_b;
    case display_mode::side_by_side: return pair_layout::player_side_by_side;
    case display_mode::crop_side_by_side: return pair_layout::player_crop_side_by_side;
    case display_mode::top_bottom: return pair_layout::player_top_bottom;
    case display_mode::crop_top_bottom: return pair_layout::player_crop_top_bottom;
    case display_mode::crop_top_bottom_fill: return pair_layout::crop_top_bottom_fill;
    default: return pair_layout::split;
    }
}

// Display-only projection: the stored/editable value remains normalized travel.
// The shader applies that travel on whichever axis actually has a crop.
constexpr float crop_center_percentage(display_mode mode, float position, float source_aspect) noexcept
{
    // Uncropped layouts retain a useful 25%–75% preview of the saved travel.
    float visible = 0.5F;
    if (mode == display_mode::crop_top_bottom && source_aspect > 0.0F)
    {
        constexpr float slot_aspect = 9.0F / 8.0F;
        visible = source_aspect >= slot_aspect ? slot_aspect / source_aspect : source_aspect / slot_aspect;
    }
    return 100.0F * (0.5F + (position - 0.5F) * (1.0F - visible));
}

// Renderer-facing pair after the backend has normalized its resources. View
// supplies ownership (e.g. ComPtr for ReShade); GPU handles/fences stay upstream.
// Mode and position describe this captured pair, not the latest UI selection.
template <typename View>
struct composition_pair
{
    View a;
    View b;
    std::uint64_t serial = 0;
    display_mode mode = display_mode::full_b;
    float wipe_position = 0.5F;
    float crop_position = 0.5F;
    layout_animation_frame animation{};
};

enum class capture_layout : std::uint32_t
{
    side_by_side = 0,
    top_bottom = 1,
    legacy_split_50_50 = 2,
    wipe = 3,
    crop_side_by_side = 4,
    crop_top_bottom = 5,
    follow_player = 6,
    full_a = 7,
    full_b = 8,
    crop_top_bottom_fill = 9,
};

enum class temporal_jitter_compensation_mode : std::uint32_t
{
    automatic = 0,
    zero = 1,
    no_flip = 2,
    flip_x = 3,
    flip_y = 4,
    flip_xy = 5,
};

inline constexpr temporal_jitter_compensation_mode temporal_jitter_modes[] = {
    temporal_jitter_compensation_mode::automatic, temporal_jitter_compensation_mode::zero,
    temporal_jitter_compensation_mode::no_flip, temporal_jitter_compensation_mode::flip_x,
    temporal_jitter_compensation_mode::flip_y, temporal_jitter_compensation_mode::flip_xy,
};

constexpr const char *temporal_jitter_compensation_name(temporal_jitter_compensation_mode mode) noexcept
{
    switch (mode)
    {
    case temporal_jitter_compensation_mode::zero: return "Zero (0x)";
    case temporal_jitter_compensation_mode::no_flip: return "Detected (no flip)";
    case temporal_jitter_compensation_mode::flip_x: return "Detected (flip X)";
    case temporal_jitter_compensation_mode::flip_y: return "Detected (flip Y)";
    case temporal_jitter_compensation_mode::flip_xy: return "Detected (flip X + Y)";
    default: return "Automatic";
    }
}

struct temporal_jitter_axis_flip
{
    bool automatic = true;
    bool enabled = true;
    bool x = false;
    bool y = false;
};

constexpr temporal_jitter_axis_flip temporal_jitter_axis_flip_for(
    temporal_jitter_compensation_mode mode) noexcept
{
    switch (mode)
    {
    case temporal_jitter_compensation_mode::zero:
        return { false, false, false, false };
    case temporal_jitter_compensation_mode::no_flip:
        return { false, true, false, false };
    case temporal_jitter_compensation_mode::flip_x:
        return { false, true, true, false };
    case temporal_jitter_compensation_mode::flip_y:
        return { false, true, false, true };
    case temporal_jitter_compensation_mode::flip_xy:
        return { false, true, true, true };
    case temporal_jitter_compensation_mode::automatic:
    default:
        return { true, true, false, false };
    }
}

struct pair_render_settings
{
    pair_layout layout = pair_layout::split;
    float split_position = 0.5F;
    bool show_divider = true;
    float crop_scale_x = 1.0F;
    float crop_scale_y = 1.0F;
    float crop_position = 0.5F;
    // 0: non-animated utility draw; 1: player; 2: audience.
    unsigned animation_channel=0;
    const layout_animation_frame* animation_override=nullptr;
    float divider_width_pixels=2;
    std::array<float,4> divider_color{0.05F,0.8F,0.15F,1};
};
} // namespace twinmeleon
