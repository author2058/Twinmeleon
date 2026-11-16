#pragma once
#include "host_contract.hpp"
#include <reshade_api.hpp>
#include <charconv>
#include <cmath>

namespace ngx_host {
// ReShade's public STYLE settings describe GUI encoding, not plugin parameters.
// Keep the wire image display-referred and premultiplied; never convert scene data.
struct NativeUiColor {
    using GetConfig=bool(*)(void*,reshade::api::effect_runtime*,const char*,const char*,char*,size_t*);
    unsigned space=1;
    float brightness=203.0F; // ReShade's default HDR reference white (BT.2408).
    template<class T> static T Read(GetConfig get,reshade::api::effect_runtime* runtime,const char* key,T fallback) {
        char text[64]{}; size_t size=sizeof(text);
        if(!get(nullptr,runtime,"STYLE",key,text,&size)) return fallback;
        T value{}; const auto end=text+strlen(text); const auto parsed=std::from_chars(text,end,value);
        if(parsed.ec!=std::errc{} || parsed.ptr!=end) throw std::runtime_error(std::string("Invalid ReShade GUI setting: ")+key);
        return value;
    }
    static NativeUiColor Read(GetConfig get,reshade::api::effect_runtime* runtime,DXGI_FORMAT format) {
        NativeUiColor value;
        // Matches ReShade's automatic DXGI interpretation for our scene swapchain.
        value.space=format==DXGI_FORMAT_R16G16B16A16_FLOAT?2:1;
        const auto override_space=Read<int>(get,runtime,"HdrOverlayOverwriteColorSpaceTo",0);
        if(override_space) value.space=static_cast<unsigned>(override_space);
        value.brightness=Read<float>(get,runtime,"HdrOverlayBrightness",value.brightness);
        if(value.space<1 || value.space>4 || !std::isfinite(value.brightness) || value.brightness<=0)
            throw std::runtime_error("Invalid ReShade GUI color space or HDR brightness");
        return value;
    }
    std::array<unsigned,4> Constants(unsigned width,unsigned height) const {
        unsigned bits=0; memcpy(&bits,&brightness,sizeof(bits)); return {space,bits,width,height};
    }
};
inline constexpr const char* native_ui_color_shader=R"(
Texture2D<float4> input:register(t0);
RWTexture2D<float4> output:register(u0);
cbuffer Conversion:register(b0){uint color_space;float brightness;uint width;uint height;}
float3 from_pq(float3 c) {
    float3 p=pow(max(c,0),1.0/78.84375);
    return pow(max(p-0.8359375,0)/max(18.8515625-18.6875*p,0.000001),1.0/0.1593017578125);
}
float from_hlg(float c) {
    return c<=0.5?c*c/3.0:(exp((c-0.5599107146263123)/0.17883277)+0.28466892)/12.0;
}
float3 from_bt2020(float3 c) {
    return mul(float3x3(1.660491,-0.587641,-0.072850,
                      -0.124550,1.132900,-0.008349,
                      -0.018151,-0.100579,1.118730),c);
}
[numthreads(8,8,1)] void main(uint3 p:SV_DispatchThreadID) {
    if(p.x>=width||p.y>=height)return;
    float4 c=input.Load(int3(p.xy,0));
    if(c.a<=0){output[p.xy]=0;return;}
    if(color_space==1){output[p.xy]=c;return;}
    float3 rgb=c.rgb/c.a;
    if(color_space==2)rgb*=80.0/brightness;
    if(color_space==3)rgb=from_bt2020(from_pq(rgb)*10000.0/brightness);
    if(color_space==4)rgb=from_bt2020(float3(from_hlg(rgb.r),from_hlg(rgb.g),from_hlg(rgb.b))*1000.0/brightness);
    // ReShade encodes its GUI vertex colors with gamma 2.2, not scene tone mapping.
    output[p.xy]=float4(saturate(pow(max(rgb,0),1.0/2.2))*c.a,c.a);
}
)";
}
