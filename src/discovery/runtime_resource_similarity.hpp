#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <dxgiformat.h>

namespace twinmeleon::runtime_resource_similarity
{
// Both APIs describe DXGI formats. Usage flags must be translated by each API
// into the resource-capability bits below before comparing them.
enum class format_category : std::uint8_t
{
    unknown,
    color,
    depth,
    compressed,
    video,
};

struct format_traits
{
    std::uint16_t family = 0;
    std::uint16_t bits_per_pixel = 0;
    std::uint8_t channels = 0;
    format_category category = format_category::unknown;
};

inline format_traits describe_format(std::uint64_t raw) noexcept
{
    const DXGI_FORMAT format = static_cast<DXGI_FORMAT>(raw);
    switch (format)
    {
    case DXGI_FORMAT_R32G32B32A32_TYPELESS:
    case DXGI_FORMAT_R32G32B32A32_FLOAT:
    case DXGI_FORMAT_R32G32B32A32_UINT:
    case DXGI_FORMAT_R32G32B32A32_SINT: return { 1, 128, 4, format_category::color };
    case DXGI_FORMAT_R32G32B32_TYPELESS:
    case DXGI_FORMAT_R32G32B32_FLOAT:
    case DXGI_FORMAT_R32G32B32_UINT:
    case DXGI_FORMAT_R32G32B32_SINT: return { 2, 96, 3, format_category::color };
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_UNORM:
    case DXGI_FORMAT_R16G16B16A16_UINT:
    case DXGI_FORMAT_R16G16B16A16_SNORM:
    case DXGI_FORMAT_R16G16B16A16_SINT: return { 3, 64, 4, format_category::color };
    case DXGI_FORMAT_R32G32_TYPELESS:
    case DXGI_FORMAT_R32G32_FLOAT:
    case DXGI_FORMAT_R32G32_UINT:
    case DXGI_FORMAT_R32G32_SINT: return { 4, 64, 2, format_category::color };
    case DXGI_FORMAT_R32G8X24_TYPELESS:
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
    case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS:
    case DXGI_FORMAT_X32_TYPELESS_G8X24_UINT: return { 5, 64, 2, format_category::depth };
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R10G10B10A2_UINT:
    case DXGI_FORMAT_R10G10B10_XR_BIAS_A2_UNORM: return { 6, 32, 4, format_category::color };
    case DXGI_FORMAT_R11G11B10_FLOAT: return { 7, 32, 3, format_category::color };
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_R8G8B8A8_UINT:
    case DXGI_FORMAT_R8G8B8A8_SNORM:
    case DXGI_FORMAT_R8G8B8A8_SINT: return { 8, 32, 4, format_category::color };
    case DXGI_FORMAT_R16G16_TYPELESS:
    case DXGI_FORMAT_R16G16_FLOAT:
    case DXGI_FORMAT_R16G16_UNORM:
    case DXGI_FORMAT_R16G16_UINT:
    case DXGI_FORMAT_R16G16_SNORM:
    case DXGI_FORMAT_R16G16_SINT: return { 9, 32, 2, format_category::color };
    case DXGI_FORMAT_R32_TYPELESS:
    case DXGI_FORMAT_D32_FLOAT:
    case DXGI_FORMAT_R32_FLOAT:
    case DXGI_FORMAT_R32_UINT:
    case DXGI_FORMAT_R32_SINT: return { 10, 32, 1,
        format == DXGI_FORMAT_D32_FLOAT ? format_category::depth : format_category::color };
    case DXGI_FORMAT_R24G8_TYPELESS:
    case DXGI_FORMAT_D24_UNORM_S8_UINT:
    case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:
    case DXGI_FORMAT_X24_TYPELESS_G8_UINT: return { 11, 32, 2, format_category::depth };
    case DXGI_FORMAT_R8G8_TYPELESS:
    case DXGI_FORMAT_R8G8_UNORM:
    case DXGI_FORMAT_R8G8_UINT:
    case DXGI_FORMAT_R8G8_SNORM:
    case DXGI_FORMAT_R8G8_SINT: return { 12, 16, 2, format_category::color };
    case DXGI_FORMAT_R16_TYPELESS:
    case DXGI_FORMAT_R16_FLOAT:
    case DXGI_FORMAT_D16_UNORM:
    case DXGI_FORMAT_R16_UNORM:
    case DXGI_FORMAT_R16_UINT:
    case DXGI_FORMAT_R16_SNORM:
    case DXGI_FORMAT_R16_SINT: return { 13, 16, 1,
        format == DXGI_FORMAT_D16_UNORM ? format_category::depth : format_category::color };
    case DXGI_FORMAT_R8_TYPELESS:
    case DXGI_FORMAT_R8_UNORM:
    case DXGI_FORMAT_R8_UINT:
    case DXGI_FORMAT_R8_SNORM:
    case DXGI_FORMAT_R8_SINT:
    case DXGI_FORMAT_A8_UNORM: return { 14, 8, 1, format_category::color };
    case DXGI_FORMAT_R9G9B9E5_SHAREDEXP: return { 15, 32, 3, format_category::color };
    case DXGI_FORMAT_R8G8_B8G8_UNORM:
    case DXGI_FORMAT_G8R8_G8B8_UNORM: return { 16, 32, 3, format_category::color };
    case DXGI_FORMAT_B5G6R5_UNORM: return { 17, 16, 3, format_category::color };
    case DXGI_FORMAT_B5G5R5A1_UNORM:
    case DXGI_FORMAT_B4G4R4A4_UNORM: return { 18, 16, 4, format_category::color };
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return { 19, 32, 4, format_category::color };
    case DXGI_FORMAT_B8G8R8X8_UNORM:
    case DXGI_FORMAT_B8G8R8X8_TYPELESS:
    case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: return { 20, 32, 4, format_category::color };
    case DXGI_FORMAT_BC1_TYPELESS:
    case DXGI_FORMAT_BC1_UNORM:
    case DXGI_FORMAT_BC1_UNORM_SRGB: return { 21, 4, 4, format_category::compressed };
    case DXGI_FORMAT_BC2_TYPELESS:
    case DXGI_FORMAT_BC2_UNORM:
    case DXGI_FORMAT_BC2_UNORM_SRGB: return { 22, 8, 4, format_category::compressed };
    case DXGI_FORMAT_BC3_TYPELESS:
    case DXGI_FORMAT_BC3_UNORM:
    case DXGI_FORMAT_BC3_UNORM_SRGB: return { 23, 8, 4, format_category::compressed };
    case DXGI_FORMAT_BC4_TYPELESS:
    case DXGI_FORMAT_BC4_UNORM:
    case DXGI_FORMAT_BC4_SNORM: return { 24, 4, 1, format_category::compressed };
    case DXGI_FORMAT_BC5_TYPELESS:
    case DXGI_FORMAT_BC5_UNORM:
    case DXGI_FORMAT_BC5_SNORM: return { 25, 8, 2, format_category::compressed };
    case DXGI_FORMAT_BC6H_TYPELESS:
    case DXGI_FORMAT_BC6H_UF16:
    case DXGI_FORMAT_BC6H_SF16: return { 26, 8, 3, format_category::compressed };
    case DXGI_FORMAT_BC7_TYPELESS:
    case DXGI_FORMAT_BC7_UNORM:
    case DXGI_FORMAT_BC7_UNORM_SRGB: return { 27, 8, 4, format_category::compressed };
    default:
        return raw >= 100 ? format_traits{ 0, 0, 0, format_category::video }
                          : format_traits{};
    }
}

inline std::uint32_t format_similarity(std::uint64_t expected, std::uint64_t actual) noexcept
{
    if (expected == actual)
        return 100;
    const format_traits left = describe_format(expected);
    const format_traits right = describe_format(actual);
    if (left.family != 0 && left.family == right.family)
        return 95;
    if (left.category == format_category::unknown || right.category == format_category::unknown ||
        left.category != right.category)
        return 0;
    if (left.bits_per_pixel != 0 && left.bits_per_pixel == right.bits_per_pixel &&
        left.channels == right.channels)
        return 70;
    if (left.bits_per_pixel != 0 && left.bits_per_pixel == right.bits_per_pixel)
        return 60;
    if (left.channels != 0 && left.channels == right.channels)
        return 45;
    return left.category == format_category::color ? 40U : 10U;
}

// Discovery ranking only, never a capture/matching gate. A multi-channel
// renderable color surface is stronger frame-input evidence than an otherwise
// similar compute auxiliary. No extent or recorded-resolution equality is used.
// Compute-only effects and depth/single-channel candidates remain in the pool.
inline std::uint32_t frame_input_evidence(std::uint64_t format,
    std::uint64_t capabilities) noexcept
{
    const auto traits = describe_format(format);
    const bool color = traits.category == format_category::color;
    return (color ? (traits.channels >= 3 ? 40U : 10U) : 0U) +
        (color && (capabilities & 1U) != 0 ? 20U : 0U) +
        ((capabilities & 4U) != 0 ? 10U : 0U);
}

inline std::uint32_t flag_weight(std::uint32_t bit) noexcept
{
    switch (bit)
    {
    case 0x1: return 8;  // render target
    case 0x2: return 12; // depth/stencil
    case 0x4: return 10; // unordered access
    case 0x8: return 8;  // deny shader resource
    case 0x10: return 2; // cross-adapter
    case 0x20: return 1; // simultaneous access
    case 0x40:
    case 0x80:
    case 0x100: return 12; // video/raytracing-specialized resources
    default: return 4;
    }
}

inline std::uint32_t flags_similarity(std::uint64_t expected, std::uint64_t actual) noexcept
{
    if (expected == actual)
        return 100;
    const std::uint32_t left = static_cast<std::uint32_t>(expected);
    const std::uint32_t right = static_cast<std::uint32_t>(actual);
    const std::uint32_t union_bits = left | right;
    if (union_bits == 0)
        return 100;
    std::uint32_t common_weight = 0;
    std::uint32_t union_weight = 0;
    for (std::uint32_t bit = 1; bit != 0; bit <<= 1)
    {
        if ((union_bits & bit) == 0)
            continue;
        const std::uint32_t weight = flag_weight(bit);
        union_weight += weight;
        if ((left & right & bit) != 0)
            common_weight += weight;
    }
    return union_weight == 0 ? 0 : (common_weight * 100U + union_weight / 2U) / union_weight;
}

inline std::uint32_t resolution_relation_similarity(
    std::uint64_t expected_width,
    std::uint64_t expected_height,
    std::uint64_t actual_width,
    std::uint64_t actual_height) noexcept
{
    if (expected_width == 0 || expected_height == 0 || actual_width == 0 || actual_height == 0)
        return 0;
    if (expected_width == actual_width && expected_height == actual_height)
        return 100;
    const long double left = static_cast<long double>(expected_width) * actual_height;
    const long double right = static_cast<long double>(expected_height) * actual_width;
    const long double scale = std::max(left, right);
    if (scale == 0.0L)
        return 0;
    const long double error_percent = std::abs(left - right) * 100.0L / scale;
    if (error_percent <= 1.0L)
        return 100;
    if (error_percent <= 5.0L)
        return 90;
    if (error_percent <= 20.0L)
        return 60;
    return 25;
}
} // namespace twinmeleon::runtime_resource_similarity
