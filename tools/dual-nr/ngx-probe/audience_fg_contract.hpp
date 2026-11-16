#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <string>

namespace twmn_audience_fg {
using Report=void(*)(const char*,const std::string&);
inline Report report=nullptr;
// Twinmeleon-owned Windows x64 declarations for the public Streamline input
// contract. No SDK header, implementation or import library enters the product.
struct CommonConstants {
    void* next=nullptr;
    std::array<std::uint8_t,16> type{};
    std::size_t version=0;
    std::array<std::array<float,16>,5> transforms{};
    std::array<float,2> jitter{},motion_scale{},pinhole{};
    std::array<float,3> position{},up{},right{},forward{};
    float near_plane=0,far_plane=0,fov=0,aspect=0,invalid_motion=0;
    char depth_inverted=2,camera_motion=2,motion_3d=2,reset=2,orthographic=0,dilated=0,jittered=0;
    float depth_separation=40;
};
static_assert(sizeof(CommonConstants)==456 && offsetof(CommonConstants,transforms)==32);
static_assert(offsetof(CommonConstants,motion_scale)==360 && offsetof(CommonConstants,depth_inverted)==444);
inline constexpr std::array<std::uint8_t,16> constants_type={0xd7,0x5a,0xd3,0xdc,0x4a,0x4e,0xad,0x4b,0xa9,0x0c,0xe0,0xc4,0x9e,0xb2,0x3a,0xfe};
inline bool ReadConstants(const void* pointer,CommonConstants& output) {
    if(!pointer)return false;
    struct Header {void* next;std::array<std::uint8_t,16> type;std::size_t version;};
    const auto& header=*static_cast<const Header*>(pointer);
    if(header.type!=constants_type || (header.version!=1 && header.version!=2))return false;
    output={};
    const auto bytes=header.version==1?offsetof(CommonConstants,depth_separation):sizeof(CommonConstants);
    std::memcpy(&output,pointer,bytes);output.next=nullptr;
    return true;
}
struct MotionMapping {float pixel_x=0,pixel_y=0;};
// Full SBS repeats each complete view at its original pixel dimensions.
// Raw SL vectors normalized to one view keep that view's pixel displacement.
inline MotionMapping FullSbsMotion(const CommonConstants& constants,unsigned view_width,unsigned view_height) {
    return {constants.motion_scale[0]*view_width,constants.motion_scale[1]*view_height};
}
inline bool HasCameraMotion(const CommonConstants& constants) {
    return constants.camera_motion==1 && constants.motion_3d==0 &&
        std::isfinite(constants.motion_scale[0]) && std::isfinite(constants.motion_scale[1]) &&
        constants.motion_scale[0]!=0 && constants.motion_scale[1]!=0;
}
}
