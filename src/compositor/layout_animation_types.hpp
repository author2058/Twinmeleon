#pragma once
#include <array>
#include <cstdint>

namespace twinmeleon {
inline constexpr float default_layout_animation_seconds=0.5F;
// Normalized destination and source rectangles, both x/y/width/height.
// This POD is shared by the two GPU executors and the final label overlay.
struct lane_transform {std::array<float,4> destination{},source{};};
struct layout_geometry {std::array<lane_transform,2> lanes{};};
static_assert(sizeof(layout_geometry)==64);
enum class layout_overlap : std::uint32_t { prefer_a,prefer_b,diagonal,wipe };
struct layout_animation_frame {
    layout_geometry from{},to{},current{};
    std::uint32_t from_layout{},to_layout{};
    float progress=1,divider=-1;
    bool active=false,valid=false;
    layout_overlap overlap=layout_overlap::prefer_a;
};
}
