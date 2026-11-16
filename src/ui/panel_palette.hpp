#pragma once

namespace twinmeleon::ui {
inline constexpr ImU32 warning_text_color(unsigned alpha=255) {return IM_COL32(239,193,85,alpha);}
inline ImVec4 panel_background() {return ImVec4(0.082F,0.106F,0.141F,0.84F);}
inline ImVec4 panel_border() {return ImVec4(0.61F,0.69F,0.78F,0.45F);}
inline constexpr ImU32 control_border() {return IM_COL32(141,158,182,110);}
inline constexpr ImU32 control_background(bool highlighted) {return highlighted?IM_COL32(65,78,97,220):IM_COL32(52,64,80,150);}
inline constexpr ImU32 control_thumb_color(bool highlighted) {return highlighted?IM_COL32(255,255,255,255):IM_COL32(242,244,248,255);}
inline constexpr ImU32 lane_accent_color(bool b,unsigned alpha=255) {return b?IM_COL32(194,150,244,alpha):IM_COL32(91,206,243,alpha);}
inline constexpr ImU32 lane_control_color(bool b,bool highlighted=false) {
    // Figma highlight tokens: 40% from the unquantized fill toward the accent.
    if(highlighted)return b?IM_COL32(170,124,224,255):IM_COL32(58,170,209,255);
    return b?IM_COL32(155,107,210,255):IM_COL32(36,146,186,255);
}
inline constexpr ImU32 lane_control_background(bool b,bool highlighted=false) {
    return lane_control_color(b,highlighted);
}
inline constexpr ImU32 lane_control_border(bool b) {return lane_accent_color(b);}
inline constexpr ImU32 scrollbar_grab(bool highlighted) {return highlighted?control_background(true):IM_COL32(58,70,87,220);}
inline ImVec4 modal_backdrop(ImVec4 inherited) {return ImVec4(0,0,0,inherited.w);}
}
