#pragma once

#include "compositor_types.hpp"
#include "pair_layout_shader.hpp"
#include <string>

#include <cstdint>

namespace twinmeleon
{
// One shader/constant contract for DX11 and DX12. The adapters only create
// API objects and schedule it; neither owns a second estimation algorithm.
struct temporal_alignment_constants
{
    std::uint32_t mode;
    float split_position;
    std::uint32_t show_divider;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t a_width;
    std::uint32_t a_height;
    std::uint32_t automatic_alignment;
    std::uint32_t alignment_enabled;
    std::uint32_t flip_alignment_x;
    std::uint32_t flip_alignment_y;
    float minimum_improvement;
    float crop_position = 0.5F;
    std::uint32_t inputs_in_display_space = 0;
    std::uint32_t custom_layout=0,layout_overlap=0;
    layout_geometry geometry{};
};
static_assert(sizeof(temporal_alignment_constants) == 128);
inline constexpr std::uint32_t alignment_candidate_axis = 17;
inline constexpr std::uint32_t alignment_candidate_count = alignment_candidate_axis * alignment_candidate_axis;
inline constexpr std::uint32_t alignment_result_count = 4;
inline constexpr std::uint32_t alignment_sample_width = 32;
inline constexpr std::uint32_t alignment_sample_height = 18;
inline constexpr float alignment_minimum_improvement = 0.0025F;

inline const std::string temporal_alignment_shader_storage = std::string(R"hlsl(
Texture2D<float4> frame_a : register(t0);
Texture2D<float4> frame_b : register(t1);
RWTexture2D<float4> frame_b_and_output : register(u0);
RWStructuredBuffer<uint> alignment_scores : register(u1);
RWStructuredBuffer<uint> alignment_result : register(u2);
SamplerState linear_clamp : register(s0);

static const uint candidate_axis = 17;
static const uint candidate_count = candidate_axis * candidate_axis;
static const uint zero_candidate = candidate_count / 2;
static const uint sample_width = 32;
static const uint sample_height = 18;

cbuffer Settings : register(b0)
{
    uint mode;
    float split_position;
    uint show_divider;
    uint width;
    uint height;
    uint a_width;
    uint a_height;
    uint automatic_alignment;
    uint alignment_enabled;
    uint flip_alignment_x;
    uint flip_alignment_y;
    float minimum_improvement;
    float crop_position;
    uint inputs_in_display_space;
    uint custom_layout,layout_overlap;
    float4 a_dest,a_source,b_dest,b_source;
};

)hlsl") + pair_layout_shader_source + R"hlsl(
float2 source_uv(float2 output_pixel, float2 shift)
{
    const float2 output_size = float2(width, height);
    const float2 input_size = float2(a_width, a_height);
    const float2 source_pixel =
        (output_pixel + 0.5) * input_size / output_size - 0.5 + shift;
    return (source_pixel + 0.5) / input_size;
}

float luminance(float3 value)
{
    return dot(value, float3(0.2126, 0.7152, 0.0722));
}

float sample_a_luminance(float2 output_pixel, float2 shift)
{
    return luminance(frame_a.SampleLevel(linear_clamp, source_uv(output_pixel, shift), 0.0).rgb);
}

float sample_b_luminance(float2 output_pixel)
{
    const int2 coordinate = clamp(int2(output_pixel), int2(0, 0), int2(width - 1, height - 1));
    return luminance(frame_b.Load(int3(coordinate, 0)).rgb);
}

float2 image_gradient_a(float2 output_pixel, float2 shift)
{
    return float2(
        sample_a_luminance(output_pixel + float2(1.0, 0.0), shift) -
            sample_a_luminance(output_pixel - float2(1.0, 0.0), shift),
        sample_a_luminance(output_pixel + float2(0.0, 1.0), shift) -
            sample_a_luminance(output_pixel - float2(0.0, 1.0), shift));
}

float2 image_gradient_b(float2 output_pixel)
{
    return float2(
        sample_b_luminance(output_pixel + float2(1.0, 0.0)) -
            sample_b_luminance(output_pixel - float2(1.0, 0.0)),
        sample_b_luminance(output_pixel + float2(0.0, 1.0)) -
            sample_b_luminance(output_pixel - float2(0.0, 1.0)));
}

[numthreads(64, 1, 1)]
void reset_alignment(uint3 id : SV_DispatchThreadID)
{
    if (id.x < candidate_count)
        alignment_scores[id.x] = 0;
    if (id.x < 4)
        alignment_result[id.x] = 0;
}

[numthreads(8, 8, 1)]
void score_alignment(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= sample_width || id.y >= sample_height || id.z >= candidate_count)
        return;
    const uint candidate_x = id.z % candidate_axis;
    const uint candidate_y = id.z / candidate_axis;
    const float2 shift = (float2(candidate_x, candidate_y) - 8.0) / 16.0;
    const float2 output_pixel =
        (float2(id.xy) + 0.5) * float2(width, height) / float2(sample_width, sample_height);
    const float2 gradient_a = image_gradient_a(output_pixel, shift);
    const float2 gradient_b = image_gradient_b(output_pixel);
    const float error = abs(gradient_a.x - gradient_b.x) + abs(gradient_a.y - gradient_b.y);
    const uint quantized_error = (uint)min(error * 1048576.0, 4194303.0);
    InterlockedAdd(alignment_scores[id.z], quantized_error);
}

[numthreads(1, 1, 1)]
void select_alignment(uint3 id : SV_DispatchThreadID)
{
    uint best_index = zero_candidate;
    uint best_score = alignment_scores[zero_candidate];
    [loop]
    for (uint index = 0; index < candidate_count; ++index)
    {
        const uint score = alignment_scores[index];
        if (score < best_score)
        {
            best_score = score;
            best_index = index;
        }
    }
    const uint zero_score = alignment_scores[zero_candidate];
    const float improvement = zero_score > 0
        ? float(zero_score - best_score) / float(zero_score) : 0.0;
    const bool valid_candidate = best_index != zero_candidate && zero_score > 4096 && best_score < zero_score;
    const bool automatic_enabled = valid_candidate && improvement >= minimum_improvement;
    const uint candidate_x = best_index % candidate_axis;
    const uint candidate_y = best_index / candidate_axis;
    const float2 shift = (float2(candidate_x, candidate_y) - 8.0) / 16.0;
    alignment_result[0] = asuint(valid_candidate ? shift.x : 0.0);
    alignment_result[1] = asuint(valid_candidate ? shift.y : 0.0);
    alignment_result[2] = automatic_enabled ? 1 : 0;
    alignment_result[3] = asuint(improvement);
}

float2 selected_shift()
{
    if (alignment_enabled == 0 || (automatic_alignment != 0 && alignment_result[2] == 0))
        return float2(0.0, 0.0);
    float2 detected_shift = float2(asfloat(alignment_result[0]), asfloat(alignment_result[1]));
    if (flip_alignment_x != 0) detected_shift.x = -detected_shift.x;
    if (flip_alignment_y != 0) detected_shift.y = -detected_shift.y;
    return detected_shift;
}

float4 sample_a(uint2 output_coord)
{
    return frame_a.SampleLevel(linear_clamp, source_uv(float2(output_coord), selected_shift()), 0.0);
}

[numthreads(8, 8, 1)]
void compose_main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= width || id.y >= height) return;
    if(custom_layout!=0) {
        const float2 display_uv=(float2(id.xy)+0.5)/float2(width,height);
        bool use_a,visible;const float2 uv=animated_pair_uv(display_uv,a_dest,a_source,b_dest,b_source,layout_overlap,split_position,use_a,visible);
        if(inputs_in_display_space!=0) {
            if(visible)frame_b_and_output[id.xy]=use_a?frame_a.SampleLevel(linear_clamp,display_uv,0):frame_b.SampleLevel(linear_clamp,display_uv,0);
        } else frame_b_and_output[id.xy]=!visible?float4(0,0,0,1):use_a
            ?frame_a.SampleLevel(linear_clamp,uv+selected_shift()/float2(a_width,a_height),0)
            :frame_b.SampleLevel(linear_clamp,uv,0);
        return;
    }
    if (mode == 1)
    {
        frame_b_and_output[id.xy] = sample_a(id.xy);
        return;
    }
    if (mode > 2) {
        const uint kind = mode == 3 ? 8 : mode == 4 ? 11 : mode == 5 ? 9 : mode == 6 ? 10 : 12;
        bool use_a, visible;
        float2 uv = (float2(id.xy) + 0.5) / float2(width, height);
        const float2 display_uv = uv;
        uv = pair_layout_uv(kind, uv, float(width) / float(height), float2(1.0, 1.0),
            split_position, crop_position, use_a, visible);
        if (inputs_in_display_space != 0) {
            // Preserve post-processing and HUD drawn in the layout margins.
            if (visible) frame_b_and_output[id.xy] = use_a
                ? frame_a.SampleLevel(linear_clamp, display_uv, 0.0)
                : frame_b.SampleLevel(linear_clamp, display_uv, 0.0);
            return;
        }
        if (!visible) frame_b_and_output[id.xy] = float4(0.0, 0.0, 0.0, 1.0);
        else frame_b_and_output[id.xy] = use_a
            ? frame_a.SampleLevel(linear_clamp, uv + selected_shift() / float2(a_width, a_height), 0.0)
            : frame_b.SampleLevel(linear_clamp, uv, 0.0);
        return;
    }
    if (mode != 2) return;
    const float split_x = saturate(split_position) * float(width);
    const bool divider = show_divider != 0 && split_x > 0.0 && split_x < float(width) &&
        abs((float(id.x) + 0.5) - split_x) <= 1.0;
    if (divider) frame_b_and_output[id.xy] = float4(0.05, 0.80, 0.15, 1.0);
    else if (float(id.x) + 0.5 < split_x) frame_b_and_output[id.xy] = sample_a(id.xy);
}
)hlsl";
inline const char *const temporal_alignment_shader_source = temporal_alignment_shader_storage.c_str();
} // namespace twinmeleon
