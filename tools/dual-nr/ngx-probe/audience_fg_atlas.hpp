#pragma once
namespace twmn_audience_fg {
inline constexpr const char* depth_atlas=R"(
Texture2D<float> source:register(t0);RWTexture2D<float> target:register(u0);
cbuffer Size:register(b0){uint4 size;}
[numthreads(8,8,1)] void main(uint3 p:SV_DispatchThreadID){
 if(p.x>=size.z||p.y>=size.w)return;
 uint2 q=uint2((p.x%(size.z/2))*size.x/(size.z/2),p.y*size.y/size.w);
 target[p.xy]=source.Load(int3(q,0));})";
inline constexpr const char* motion_atlas=R"(
Texture2D<float2> source:register(t0);RWTexture2D<float2> target:register(u0);
cbuffer Size:register(b0){uint4 size;}
[numthreads(8,8,1)] void main(uint3 p:SV_DispatchThreadID){
 if(p.x>=size.z||p.y>=size.w)return;
 uint2 q=uint2((p.x%(size.z/2))*size.x/(size.z/2),p.y*size.y/size.w);
 target[p.xy]=source.Load(int3(q,0));})";
}
