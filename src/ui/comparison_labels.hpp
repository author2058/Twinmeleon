#pragma once
#include "../compositor/compositor_types.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace twinmeleon::ui {
enum class label_alignment : unsigned { start, center, end, close_to_split, away_from_split };
enum class label_layout_group : unsigned { wipe, full_a, horizontal, vertical, full_b };
struct label_alignment_pair {
    label_alignment horizontal=label_alignment::away_from_split;
    label_alignment vertical=label_alignment::start;
};
struct comparison_labels {
    static constexpr const char* system_default_font="system-default";
    std::array<std::string,2> captions;
    std::array<std::string,2> identities;
    unsigned source=UINT32_MAX;
    bool display=true,audience=true,separate_margins=false;
    bool font_bold=false,font_italic=false;
    float font_height=0.05F,padding=0.25F,vertical_margin=0.05F,horizontal_margin=0.05F,background_opacity=0.65F;
    std::string font_family=system_default_font;
    std::array<std::array<float,4>,2> text_colors{{{115/255.0F,206/255.0F,239/255.0F,1},{203/255.0F,167/255.0F,245/255.0F,1}}};
    std::array<std::array<float,4>,2> background_colors{{{0,0,0,0.65F},{0,0,0,0.65F}}};
    std::array<label_alignment_pair,5> alignment{{{}, {label_alignment::start,label_alignment::start}, {}, {label_alignment::start,label_alignment::away_from_split}, {label_alignment::start,label_alignment::start}}};

    bool reset_source(unsigned next,const std::array<std::string,2>& ids,const std::array<std::string,2>& defaults) {
        bool changed=false;
        for(unsigned side=0;side<2;++side)if(source!=next || identities[side]!=ids[side]) {
            captions[side]=defaults[side];identities[side]=ids[side];changed=true;
        }
        source=next;return changed;
    }
    template<class Scalar,class String> void config(Scalar field,String string_field) {
        field("Display",display);field("Audience",audience);field("SeparateMargins",separate_margins);
        field("Source",source);field("FontHeight",font_height);field("Padding",padding);
        field("VerticalMargin",vertical_margin);field("HorizontalMargin",horizontal_margin);string_field("FontFamily",font_family);
        field("FontBold",font_bold);field("FontItalic",font_italic);
        field("BackgroundOpacity",background_opacity);
        for(unsigned side=0;side<2;++side) {
            const auto suffix=std::to_string(side);
            string_field("Caption"+suffix,captions[side]);string_field("Identity"+suffix,identities[side]);
            for(unsigned channel=0;channel<4;++channel) {
                field("Text"+suffix+std::to_string(channel),text_colors[side][channel]);
                if(channel<3)field("Background"+suffix+std::to_string(channel),background_colors[side][channel]);
            }
        }
        for(unsigned group=0;group<alignment.size();++group) {
            auto h=static_cast<unsigned>(alignment[group].horizontal),v=static_cast<unsigned>(alignment[group].vertical);
            field("Horizontal"+std::to_string(group),h);field("Vertical"+std::to_string(group),v);
            alignment[group]={static_cast<label_alignment>(std::min(h,4U)),static_cast<label_alignment>(std::min(v,4U))};
        }
        font_height=std::clamp(font_height,0.01F,0.2F);padding=std::clamp(padding,0.0F,1.0F);
        vertical_margin=std::clamp(vertical_margin,0.0F,0.4F);horizontal_margin=std::clamp(horizontal_margin,0.0F,0.4F);
    }
};
constexpr label_layout_group label_group(display_mode mode) {
    switch(mode) {
    case display_mode::full_a:return label_layout_group::full_a;
    case display_mode::full_b:return label_layout_group::full_b;
    case display_mode::side_by_side:case display_mode::crop_side_by_side:return label_layout_group::horizontal;
    case display_mode::top_bottom:case display_mode::crop_top_bottom:case display_mode::crop_top_bottom_fill:return label_layout_group::vertical;
    default:return label_layout_group::wipe;
    }
}
struct label_rect {float x{},y{},width{},height{};};
struct positioned_label {label_rect bounds,clip;unsigned side{};bool visible{};float horizontal_anchor{};};
inline label_rect position_label_line(const positioned_label& label,float padding,float y_offset,float width,float height) {
    return {label.bounds.x+padding+(label.bounds.width-padding*2-width)*label.horizontal_anchor,
        label.bounds.y+padding+y_offset,width,height};
}
inline std::array<positioned_label,2> position_labels(const comparison_labels& settings,display_mode mode,float wipe,
    float width,float height,const std::array<std::array<float,2>,2>& text_sizes) {
    const auto group=label_group(mode);const auto align=settings.alignment[static_cast<unsigned>(group)];
    const float vertical=height*settings.vertical_margin;
    const float horizontal=settings.separate_margins?width*settings.horizontal_margin:vertical;
    const float padding=height*settings.font_height*settings.padding;
    std::array<positioned_label,2> result{};
    for(unsigned side=0;side<2;++side) {
        auto& label=result[side];label.side=side;label.clip={0,0,width,height};
        if((group==label_layout_group::full_a || group==label_layout_group::full_b) && ((mode==display_mode::full_a)!=(side==0)))
            label.clip={mode==display_mode::full_a?width:0,0,0,height};
        if(group==label_layout_group::wipe) {
            const float split=width*std::clamp(wipe,0.0F,1.0F);
            label.clip={side?split:0,0,side?width-split:split,height};
        } else if(group==label_layout_group::horizontal)label.clip={side?width/2:0,0,width/2,height};
        else if(group==label_layout_group::vertical)label.clip={0,side?height/2:0,width,height/2};
        auto h=align.horizontal,v=align.vertical;
        const auto split_alignment=[side](label_alignment value) {
            const bool close=value==label_alignment::close_to_split;
            return (close==(side==0))?label_alignment::end:label_alignment::start;
        };
        if(h==label_alignment::close_to_split || h==label_alignment::away_from_split)h=split_alignment(h);
        if(v==label_alignment::close_to_split || v==label_alignment::away_from_split)v=split_alignment(v);
        label.horizontal_anchor=h==label_alignment::center?0.5F:h==label_alignment::end?1.0F:0.0F;
        const float box_width=text_sizes[side][0]+padding*2,box_height=text_sizes[side][1]+padding*2;
        const auto axis=[](float start,float extent,float length,float margin,label_alignment value) {
            if(value==label_alignment::center)return start+(extent-length)/2;
            return value==label_alignment::end?start+extent-margin-length:start+margin;
        };
        label.bounds={axis(label.clip.x,label.clip.width,box_width,horizontal,h),axis(label.clip.y,label.clip.height,box_height,vertical,v),box_width,box_height};
        label.visible=label.clip.width>0 && label.clip.height>0;
    }
    return result;
}
inline display_mode label_mode_from_layout(unsigned kind) {
    switch(static_cast<pair_layout>(kind)) {
    case pair_layout::full_a:return display_mode::full_a;
    case pair_layout::full_b:return display_mode::full_b;
    case pair_layout::side_by_side:case pair_layout::player_side_by_side:return display_mode::side_by_side;
    case pair_layout::crop_side_by_side:case pair_layout::player_crop_side_by_side:return display_mode::crop_side_by_side;
    case pair_layout::top_bottom:case pair_layout::player_top_bottom:return display_mode::top_bottom;
    case pair_layout::crop_top_bottom:case pair_layout::player_crop_top_bottom:return display_mode::crop_top_bottom;
    case pair_layout::crop_top_bottom_fill:return display_mode::crop_top_bottom_fill;
    default:return display_mode::wipe;
    }
}
inline std::array<positioned_label,2> position_animated_labels(const comparison_labels& settings,
    const layout_animation_frame& frame,float width,float height,const std::array<std::array<float,2>,2>& sizes) {
    auto from=position_labels(settings,label_mode_from_layout(frame.from_layout),frame.from.lanes[0].destination[2],width,height,sizes);
    const auto to=position_labels(settings,label_mode_from_layout(frame.to_layout),frame.to.lanes[0].destination[2],width,height,sizes);
    const auto blend=[&](label_rect a,label_rect b){return label_rect{std::lerp(a.x,b.x,frame.progress),std::lerp(a.y,b.y,frame.progress),std::lerp(a.width,b.width,frame.progress),std::lerp(a.height,b.height,frame.progress)};};
    for(unsigned side=0;side<2;++side){from[side].bounds=blend(from[side].bounds,to[side].bounds);from[side].clip=blend(from[side].clip,to[side].clip);from[side].horizontal_anchor=std::lerp(from[side].horizontal_anchor,to[side].horizontal_anchor,frame.progress);from[side].visible=from[side].clip.width>0 && from[side].clip.height>0;}
    return from;
}
} // namespace twinmeleon::ui
