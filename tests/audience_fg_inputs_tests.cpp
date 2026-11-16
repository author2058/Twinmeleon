#include "../tools/dual-nr/ngx-probe/audience_fg_contract.hpp"
#include <cassert>
#include <cstdio>

int main() {
    using namespace twmn_audience_fg;
    CommonConstants input;input.type=constants_type;input.version=2;
    input.motion_scale={1.f/1280.f,1.f/720.f};input.camera_motion=1;input.motion_3d=0;
    input.transforms[3][12]=0.125f;input.depth_separation=8;
    CommonConstants output;
    assert(ReadConstants(&input,output));
    assert(output.transforms[3][12]==0.125f && output.depth_separation==8);
    assert(HasCameraMotion(output));
    const auto mapping=FullSbsMotion(output,1920,1080);
    assert(mapping.pixel_x==1.5f && mapping.pixel_y==1.5f);
    // A half-frame displacement is measured in one view, not the double-wide atlas.
    input.motion_scale={1,1};
    const auto atlas=FullSbsMotion(input,1920,1080);
    assert(atlas.pixel_x==1920 && atlas.pixel_y==1080);
    input.version=1;assert(ReadConstants(&input,output));assert(output.depth_separation==40);
    input.version=3;assert(!ReadConstants(&input,output));
    input.version=2;input.type[0]^=1;assert(!ReadConstants(&input,output));
    assert(!ReadConstants(nullptr,output));
    input.camera_motion=0;assert(!HasCameraMotion(input));
    std::puts("Audience FG input ABI and Full SBS motion mapping passed");
}
