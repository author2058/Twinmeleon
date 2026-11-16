#pragma once
#include "dual_nr_ui_bridge.hpp"
#include "initializing_capsule_motion.hpp"
#include "panel_palette.hpp"

namespace twinmeleon::ui {
class initializing_capsule {
    initializing_capsule_motion motion_;
public:
    void show(double now) {motion_.show(now);}
    void draw(reshade::api::effect_runtime* runtime,HMODULE module,panel_state& preferences,panel_assets& assets,
        bool plugin_source,bool source_preparing,bool source_failed) {
        const double now=ImGui::GetTime();
        auto state=read_dual_nr_startup(runtime,now);
        if(!plugin_source) {
            state.preparing=source_preparing;state.failed=source_failed;
            for(auto& lane:state.lanes)lane={source_failed?lane_output_state::error:source_preparing?lane_output_state::starting:lane_output_state::ready};
        }
        const float shown=motion_.update(state.preparing,now);
        if(!motion_.visible(now)) return;
        assets.initialize(runtime->get_device(),module);
        const std::string title=preferences.chinese?text::initializing.zh:text::initializing.en;
        std::string hint=preferences.chinese?text::panelHint.zh:text::panelHint.en;
        hint.replace(hint.find("{key}"),5,key_name(preferences,preferences.panel_key));
        const std::array<std::string,2> labels={preferences.chinese?text::aTitle.zh:text::aTitle.en,preferences.chinese?text::bTitle.zh:text::bTitle.en};
        const auto title_size=assets.measure(title,14);
        const auto hint_size=assets.measure(hint,12);
        const float width=std::max({261.0F,title_size.x+36.0F,hint_size.x+60.0F});
        constexpr float height=73.0F,radius=height/2.0F;
        const auto display=ImGui::GetIO().DisplaySize;
        const ImVec2 origin((display.x-width)/2.0F,height/8.0F-height*2.0F*(1.0F-shown));
        auto* draw=ImGui::GetForegroundDrawList();
        draw->AddRectFilled(origin,ImVec2(origin.x+width,origin.y+height),ImGui::ColorConvertFloat4ToU32(panel_background()),radius);
        draw->AddRect(ImVec2(origin.x+0.5F,origin.y+0.5F),ImVec2(origin.x+width-0.5F,origin.y+height-0.5F),ImGui::ColorConvertFloat4ToU32(panel_border()),radius-0.5F);
        assets.draw_to(draw,title,ImVec2(origin.x+(width-title_size.x)/2.0F,origin.y+4.5F+(20.0F-title_size.y)/2.0F),IM_COL32(242,244,248,255),14);
        for(unsigned slot=0;slot<2;++slot) {
            const auto size=assets.measure(labels[slot],16);
            const float group_width=size.x+8.0F+10.0F;
            const float x=origin.x+width*(static_cast<float>(slot)+0.5F)/2.0F-group_width/2.0F;
            const float* color=slot?preferences.badge_b:preferences.badge_a;
            assets.draw_to(draw,labels[slot],ImVec2(x,origin.y+24.5F+(24.0F-size.y)/2.0F),ImGui::ColorConvertFloat4ToU32(ImVec4(color[0],color[1],color[2],1)),16);
            const ImVec2 center(x+size.x+8.0F+5.0F,origin.y+36.5F);
            draw->AddCircleFilled(center,5.0F,lane_indicator_color(state.lanes[slot]));
            if(ImGui::IsMouseHoveringRect(ImVec2(center.x-7,center.y-7),ImVec2(center.x+7,center.y+7))) {
                if(ImGui::BeginTooltip()) {
                    const std::string text=lane_output_text(state.lanes[slot].value,preferences.chinese);
                    const auto tooltip_size=assets.measure(text,14),pos=ImGui::GetCursorScreenPos();
                    assets.draw_to(ImGui::GetWindowDrawList(),text,pos,IM_COL32(242,244,248,255),14);
                    ImGui::Dummy(tooltip_size);ImGui::EndTooltip();
                }
            }
        }
        assets.draw_to(draw,hint,ImVec2(origin.x+(width-hint_size.x)/2.0F,origin.y+48.5F+(20.0F-hint_size.y)/2.0F),IM_COL32(170,181,196,255),12);
    }
};
}
