#pragma once

namespace twinmeleon
{
// Shared shader contract for API executors. Scoring compares A(n) with A(n-1),
// not A with a post-effect B. CPU receives scalar scores, never image pixels.
inline constexpr char jitter_constant_shader[] = R"hlsl(
Texture2D<float4> current_a : register(t0);
Texture2D<float4> previous_a : register(t1);
ByteAddressBuffer current_constants : register(t2);
ByteAddressBuffer previous_constants : register(t3);
struct Candidate { uint offset; float scale_x; float scale_y; uint reserved; };
StructuredBuffer<Candidate> candidates : register(t4);
RWStructuredBuffer<float4> scores : register(u0);
RWStructuredBuffer<uint> selected_result : register(u1);
SamplerState linear_clamp : register(s0);
cbuffer Settings : register(b0)
{
    uint width; uint height; uint candidate_count; uint selected_offset;
    float scale_x; float scale_y; uint flip_x; uint flip_y;
};
float2 read_shift(ByteAddressBuffer data, uint offset, float2 scale)
{
    return asfloat(data.Load2(offset)) * scale;
}
float light(float3 v) { return dot(v, float3(0.2126,0.7152,0.0722)); }
float2 gradient(Texture2D<float4> image, float2 pixel, float2 shift)
{
    float2 uv = (pixel + 0.5 + shift) / float2(width,height);
    float2 step = 1.0 / float2(width,height);
    return float2(light(image.SampleLevel(linear_clamp,uv+float2(step.x,0),0).rgb) -
        light(image.SampleLevel(linear_clamp,uv-float2(step.x,0),0).rgb),
        light(image.SampleLevel(linear_clamp,uv+float2(0,step.y),0).rgb) -
        light(image.SampleLevel(linear_clamp,uv-float2(0,step.y),0).rgb));
}
groupshared float errors[64];
[numthreads(64,1,1)]
void score_constants(uint3 group : SV_GroupID, uint tid : SV_GroupIndex)
{
    uint variant = group.z + selected_offset;
    float2 now = 0, before = 0;
    bool valid = true;
    if (variant != 0)
    {
        Candidate c = candidates[(variant-1)/4];
        uint signs = (variant-1)%4;
        float2 sign = float2((signs&1)!=0 ? -1 : 1, (signs&2)!=0 ? -1 : 1);
        now = read_shift(current_constants,c.offset,float2(c.scale_x,c.scale_y))*sign;
        before = read_shift(previous_constants,c.offset,float2(c.scale_x,c.scale_y))*sign;
        valid = all(isfinite(now)) && all(isfinite(before)) &&
            all(abs(now)<=0.75) && all(abs(before)<=0.75);
    }
    float error = 0;
    for (uint i=tid; i<576; i+=64)
    {
        float2 pixel = (float2(i%32,i/32)+0.5)*float2(width,height)/float2(32,18)-0.5;
        float2 delta = gradient(current_a,pixel,now)-gradient(previous_a,pixel,before);
        error += abs(delta.x)+abs(delta.y);
    }
    errors[tid] = error;
    GroupMemoryBarrierWithGroupSync();
    for (uint stride=32;stride>0;stride/=2)
    {
        if(tid<stride) errors[tid]+=errors[tid+stride];
        GroupMemoryBarrierWithGroupSync();
    }
    if(tid==0 && valid) scores[variant] += float4(errors[0],1,0,0);
}
[numthreads(1,1,1)]
void extract_constant(uint3 id : SV_DispatchThreadID)
{
    float2 value = read_shift(current_constants,selected_offset,float2(scale_x,scale_y));
    bool valid = all(isfinite(value)) && all(abs(value)<=0.75);
    if(flip_x!=0) value.x=-value.x;
    if(flip_y!=0) value.y=-value.y;
    selected_result[0]=asuint(valid ? value.x : 0);
    selected_result[1]=asuint(valid ? value.y : 0);
    selected_result[2]=valid ? 1 : 0;
    selected_result[3]=0;
}
)hlsl";
}
