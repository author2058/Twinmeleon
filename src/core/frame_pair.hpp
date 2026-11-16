#pragma once

#include <cstdint>

namespace twinmeleon
{
enum class graphics_api : std::uint32_t
{
    unknown = 0,
    d3d11,
    d3d12,
    vulkan,
};

enum class comparison_type : std::uint32_t
{
    unknown = 0,
    effect_before_after,
    game_setting_off_on,
};

struct texture_ref
{
    std::uint64_t native_resource = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t format = 0;
    graphics_api api = graphics_api::unknown;

    [[nodiscard]] constexpr bool valid() const noexcept
    {
        return native_resource != 0 && width != 0 && height != 0;
    }
};

struct comparison_metadata
{
    comparison_type type = comparison_type::unknown;
    const char *backend = nullptr;
    const char *a_label = nullptr;
    const char *b_label = nullptr;
};

struct frame_pair
{
    texture_ref a;
    texture_ref b;
    std::uint64_t frame_id = 0;
    std::int64_t capture_timestamp_qpc = 0;
    comparison_metadata metadata;

    [[nodiscard]] constexpr bool valid() const noexcept
    {
        return frame_id != 0 && a.valid() && b.valid();
    }
};
} // namespace twinmeleon
