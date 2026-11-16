#pragma once
#include <algorithm>
#include <cmath>

namespace twinmeleon::ui {
// Time is measured from entering a clipped single-line text region. One cycle
// waits at the start, reveals the end at 2 font pixels/second, then holds it.
inline float marquee_offset(double elapsed,float overflow,float font_pixels) {
    if(elapsed<0 || overflow<=0 || font_pixels<=0)return 0;
    const double travel=overflow/(2.0*font_pixels);
    const double phase=std::fmod(elapsed,travel+2.0);
    return static_cast<float>(std::clamp((phase-1.0)*2.0*font_pixels,0.0,static_cast<double>(overflow)));
}
inline constexpr float control_thumb_diameter=18.5F;
inline constexpr float slider_track_height=10;
struct switch_geometry {
    float height,inset,diameter,width;
    // Keep the capsule and its two thumb centers while sharing the slider diameter.
    explicit constexpr switch_geometry(float h):height(h),inset((h-control_thumb_diameter)/2),diameter(control_thumb_diameter),width(2*h-8){}
    constexpr float center_x(bool on)const{return on?width-inset-diameter/2:inset+diameter/2;}
};
struct foldout_geometry {
    float height,padding;
    constexpr float cue_top()const{return height/2;}
    constexpr float cue_height()const{return height/2+padding;}
    constexpr float closed_height()const{return height+padding;}
    // A closed cue sits behind the header: remove only its top stroke and AA
    // fringe. An expanded outline is drawn later, so hide its header overlap.
    constexpr float outline_clip_top(bool expanded)const{return expanded?height+1:cue_top()+2;}
};
struct slider_thumb_geometry {
    float width,left,top,bottom;
    constexpr slider_thumb_geometry(float center,float track_left,float track_width,float height)
        :width(height),
        left(std::clamp(center,track_left+height/2,track_left+track_width-height/2)-height/2),top(0),bottom(height){}
    constexpr float center_x()const{return left+width/2;}
};
struct scrollbar_geometry {
    float inset,span,size,travel,start;
    scrollbar_geometry(float visible,float range,float value,float width,float padding=0)
        :inset(std::min(padding,visible/2)),span(visible-2*inset),
        size(std::clamp(span*visible/(visible+range),std::min(2*width,span),span)),travel(span-size),
        start(inset+(range>0?travel*std::clamp(value/range,0.0F,1.0F):0)){}
    float position(float offset,float range)const{return travel>0?std::clamp((offset-inset)/travel,0.0F,1.0F)*range:0;}
};
inline constexpr float scrollbar_track_width=10,scrollbar_track_gap=6;
inline float scrollbar_content_reserve(float right_margin) {
    return std::max(0.0F,scrollbar_track_gap+scrollbar_track_width+1-right_margin);
}
inline float scrollbar_wheel_position(float position,float wheel,float font_size,float visible,float range) {
    // Match the vendored ImGui child-window vertical wheel step.
    return std::clamp(position-wheel*std::floor(std::min(5*font_size,visible*0.67F)),0.0F,range);
}
inline float button_text_bottom_padding(float height,float bitmap_height,float ink_bottom) {
    return std::max(0.0F,height-std::round((height-bitmap_height)/2)-ink_bottom);
}
inline float grid_column_width(float width,float gap){return (width-2*gap)/3;}
}
