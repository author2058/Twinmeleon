#pragma once

// Shared UV geometry for the DX11 pixel and DX12 boundary compute shaders.
// Player layouts fit the known surface; audience layouts keep their native extent.
namespace twinmeleon {
inline constexpr char pair_layout_shader_source[] = R"hlsl(
float2 pair_layout_uv(uint kind, float2 uv, float aspect, float2 crop,
    float split, float crop_position, out bool use_a, out bool visible)
{
    visible = true;
    use_a = kind == 0 || (kind == 2 && uv.x < split);
    if (kind <= 2) return uv;
    if (kind == 8) {
        uv.y = (uv.y - 0.25) * 2.0;
        visible = uv.y >= 0.0 && uv.y <= 1.0;
    }
    if (kind == 9) {
        uv.x = (uv.x - 0.25) * 2.0;
        visible = uv.x >= 0.0 && uv.x <= 1.0;
    }
    if (kind == 10) {
        const float portrait = 9.0 / 16.0;
        const float2 extent = aspect >= portrait
            ? float2(portrait / aspect, 1.0) : float2(1.0, aspect / portrait);
        // Test the surface rectangle before division so edge pixel centers do
        // not fall outside because of reciprocal rounding in the UV transform.
        visible = all(uv >= 0.5 - extent * 0.5) && all(uv < 0.5 + extent * 0.5);
        uv = 0.5 + (uv - 0.5) / extent;
        const float slot_aspect = portrait * 2.0;
        crop = aspect >= slot_aspect
            ? float2(slot_aspect / aspect, 1.0) : float2(1.0, aspect / slot_aspect);
    }
    if (kind == 3 || kind == 5 || kind == 8 || kind == 11) {
        use_a = uv.x < 0.5;
        uv.x = use_a ? uv.x * 2.0 : (uv.x - 0.5) * 2.0;
    } else {
        use_a = uv.y < 0.5;
        uv.y = use_a ? uv.y * 2.0 : (uv.y - 0.5) * 2.0;
    }
    if (kind == 11) crop = float2(0.5, 1.0);
    if (kind == 12) crop = float2(1.0, 0.5);
    if (kind == 5 || kind == 6 || kind == 10 || kind == 11 || kind == 12)
        uv = uv * crop + saturate(crop_position) * (1.0 - crop);
    return uv;
}
float2 animated_pair_uv(float2 uv,float4 a_dest,float4 a_source,float4 b_dest,float4 b_source,
    uint overlap,float split,out bool use_a,out bool visible)
{
    use_a=all(uv>=a_dest.xy) && all(uv<a_dest.xy+a_dest.zw);
    const bool in_b=all(uv>=b_dest.xy) && all(uv<b_dest.xy+b_dest.zw);
    visible=use_a || in_b;
    if(use_a && in_b) {
        if(overlap==1)use_a=false;
        else if(overlap==2) {
            const float2 origin=max(a_dest.xy,b_dest.xy);
            const float2 extent=min(a_dest.xy+a_dest.zw,b_dest.xy+b_dest.zw)-origin;
            const float2 local=(uv-origin)/max(extent,float2(1e-8,1e-8));
            // The top-right/bottom-left diagonal divides the overlap equally.
            use_a=local.x+local.y<1.0;
        } else if(overlap==3)use_a=uv.x<split;
    }
    const float4 dest=use_a?a_dest:b_dest,source=use_a?a_source:b_source;
    return source.xy+(uv-dest.xy)/max(dest.zw,float2(1e-8,1e-8))*source.zw;
}
)hlsl";
}
