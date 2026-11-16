#pragma once
#include <imgui.h>
#include <algorithm>
#include "lane_output_state.hpp"
#include "panel_palette.hpp"

namespace twinmeleon::ui {
struct lane_indicator_state {
    lane_output_state value=lane_output_state::not_loaded;
    float pulse=1.0F;
};

// Both the comparison panel and startup notice consume this presentation rule.
// Host readiness alone does not mean a current processed image is available.
inline ImU32 lane_indicator_color(const lane_indicator_state& state) {
    using enum lane_output_state;
    if(state.value==not_loaded || state.value==disabled)return IM_COL32(170,181,196,90);
    if(state.value==error)return IM_COL32(239,95,104,255);
    const auto alpha=lane_output_preparing(state.value)?static_cast<unsigned>(std::clamp(state.pulse,0.0F,1.0F)*255.0F):255u;
    return state.value==ready || state.value==starting?IM_COL32(85,217,139,alpha):warning_text_color(alpha);
}
}
