#pragma once
#include "compositor_types.hpp"
#include "layout_animation_types.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>

namespace twinmeleon {
// One user-facing duration for display, audience and both API executors.
inline std::atomic<float> layout_animation_duration{default_layout_animation_seconds};
inline double layout_animation_time() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline layout_geometry geometry_for(pair_layout kind,float split,float crop_position,float aspect,float crop_x=1,float crop_y=1) {
    layout_geometry geometry;
    const auto put=[&](unsigned side,std::array<float,4> dest,std::array<float,4> uv={0,0,1,1}){geometry.lanes[side]={dest,uv};};
    if(kind==pair_layout::full_a || kind==pair_layout::full_b) {
        put(0,{0,0,1,1});put(1,{0,0,1,1});return geometry;
    }
    if(kind==pair_layout::split) {
        const float edge=std::clamp(split,0.0F,1.0F);
        put(0,{0,0,edge,1},{0,0,edge,1});put(1,{edge,0,1-edge,1},{edge,0,1-edge,1});return geometry;
    }
    float x=0,y=0,w=1,h=1;
    const bool horizontal=kind==pair_layout::side_by_side || kind==pair_layout::crop_side_by_side || kind==pair_layout::player_side_by_side || kind==pair_layout::player_crop_side_by_side;
    if(kind==pair_layout::player_side_by_side){y=0.25F;h=0.5F;}
    if(kind==pair_layout::player_top_bottom){x=0.25F;w=0.5F;}
    if(kind==pair_layout::player_crop_top_bottom) {
        constexpr float portrait=9.0F/16;
        w=(std::min)(1.0F,portrait/aspect);h=(std::min)(1.0F,aspect/portrait);x=(1-w)/2;y=(1-h)/2;
        constexpr float slot=9.0F/8;crop_x=(std::min)(1.0F,slot/aspect);crop_y=(std::min)(1.0F,aspect/slot);
    }
    if(kind==pair_layout::player_crop_side_by_side){crop_x=0.5F;crop_y=1;}
    if(kind==pair_layout::crop_top_bottom_fill){crop_x=1;crop_y=0.5F;}
    const bool cropped=kind==pair_layout::crop_side_by_side || kind==pair_layout::crop_top_bottom || kind==pair_layout::player_crop_top_bottom || kind==pair_layout::player_crop_side_by_side || kind==pair_layout::crop_top_bottom_fill;
    const std::array<float,4> uv=cropped?std::array<float,4>{crop_position*(1-crop_x),crop_position*(1-crop_y),crop_x,crop_y}:std::array<float,4>{0,0,1,1};
    for(unsigned side=0;side<2;++side)put(side,{x+(horizontal?side*w/2:0),y+(horizontal?0:side*h/2),horizontal?w/2:w,horizontal?h:h/2},uv);
    return geometry;
}
inline layout_geometry interpolate_geometry(const layout_geometry& from,const layout_geometry& to,float progress) {
    layout_geometry result;
    for(unsigned side=0;side<2;++side)for(unsigned axis=0;axis<4;++axis) {
        result.lanes[side].destination[axis]=std::lerp(from.lanes[side].destination[axis],to.lanes[side].destination[axis],progress);
        result.lanes[side].source[axis]=std::lerp(from.lanes[side].source[axis],to.lanes[side].source[axis],progress);
    }
    return result;
}
class layout_animator {
    layout_animation_frame frame_;
    double started_=0;
    float from_edge_=0;
public:
    const layout_animation_frame& frame()const{return frame_;}
    layout_animation_frame sample(pair_layout kind,float split,float crop,float aspect,float crop_x=1,float crop_y=1,double now=layout_animation_time()) {
        const auto target=geometry_for(kind,split,crop,aspect,crop_x,crop_y);
        const float duration=layout_animation_duration.load(std::memory_order_relaxed);
        if(!frame_.valid || duration<=0) {
            frame_={target,target,target,static_cast<unsigned>(kind),static_cast<unsigned>(kind),1,-1,false,true};
        } else {
            if(static_cast<unsigned>(kind)!=frame_.to_layout) {
                from_edge_=frame_.divider>=0?frame_.divider:(frame_.to_layout==static_cast<unsigned>(pair_layout::full_a)?1.0F:0.0F);
                frame_.from=frame_.current;frame_.from_layout=frame_.to_layout;frame_.to_layout=static_cast<unsigned>(kind);started_=now;frame_.active=true;
                const bool from_single=frame_.from_layout<=1,to_single=frame_.to_layout<=1;
                // Both lanes have the single canvas as their full-size endpoint.
                // Ownership, not a zero-size/offscreen image, hides the other lane.
                frame_.overlap=from_single && to_single?layout_overlap::wipe:
                    from_single?(frame_.from_layout==0?layout_overlap::prefer_a:layout_overlap::prefer_b):
                    to_single?(frame_.to_layout==0?layout_overlap::prefer_a:layout_overlap::prefer_b):layout_overlap::diagonal;
            }
            frame_.to=target;frame_.progress=frame_.active?std::clamp(static_cast<float>((now-started_)/duration),0.0F,1.0F):1;
            frame_.current=interpolate_geometry(frame_.from,target,frame_.progress);
            frame_.active=frame_.progress<1;
            if(!frame_.active){frame_.from=target;frame_.from_layout=frame_.to_layout;}
        }
        // A/B-only transitions are an exact constant-speed Wipe, not a fade.
        const auto plain=[](unsigned value){return value<=static_cast<unsigned>(pair_layout::split);};
        frame_.divider=-1;
        if(frame_.active && plain(frame_.from_layout) && plain(frame_.to_layout)) {
            if(frame_.overlap==layout_overlap::wipe)frame_.divider=std::lerp(from_edge_,kind==pair_layout::full_a?1.0F:0.0F,frame_.progress);
            else if(frame_.overlap==layout_overlap::prefer_b)frame_.divider=frame_.current.lanes[1].destination[0];
            else frame_.divider=frame_.current.lanes[0].destination[0]+frame_.current.lanes[0].destination[2];
        } else if(kind==pair_layout::split && !frame_.active)frame_.divider=std::clamp(split,0.0F,1.0F);
        return frame_;
    }
};
}
