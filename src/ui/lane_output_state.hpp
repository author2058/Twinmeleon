#pragma once

namespace twinmeleon::ui {
enum class lane_output_state : unsigned {
    not_loaded,disabled,ready,starting,waiting_input,preparing_image,no_image,error
};
struct lane_output_facts {
    bool selected{},enabled=true,failed{},starting{},rebuilding{};
    bool image_input_observed{},image{};
};
// Describe only owned boundary observations. A missing image alone cannot
// identify a plugin's internal setting, failure or input requirement.
inline lane_output_state classify_lane_output(const lane_output_facts& facts) {
    using enum lane_output_state;
    if(!facts.selected)return not_loaded;
    if(!facts.enabled)return disabled;
    if(facts.failed)return error;
    if(facts.rebuilding)return preparing_image;
    if(facts.starting)return starting;
    if(facts.image)return ready;
    if(!facts.image_input_observed)return waiting_input;
    return no_image;
}
inline const char* lane_output_key(lane_output_state value) {
    switch(value) {
    case lane_output_state::not_loaded:return "not_loaded";
    case lane_output_state::disabled:return "disabled";
    case lane_output_state::ready:return "ready";
    case lane_output_state::starting:return "starting";
    case lane_output_state::waiting_input:return "waiting_input";
    case lane_output_state::preparing_image:return "preparing_image";
    case lane_output_state::no_image:return "no_image";
    case lane_output_state::error:return "error";
    }
    return "no_image";
}
inline const char* lane_output_text(lane_output_state value,bool chinese) {
    switch(value) {
    case lane_output_state::not_loaded:return chinese?"未加载":"Not loaded";
    case lane_output_state::disabled:return chinese?"已关闭":"Disabled";
    case lane_output_state::ready:return chinese?"正常":"Ready";
    case lane_output_state::starting:return chinese?"启动中":"Starting";
    case lane_output_state::waiting_input:return chinese?"等待输入":"Waiting for input";
    case lane_output_state::preparing_image:return chinese?"正在准备画面":"Preparing image";
    case lane_output_state::no_image:return chinese?"未取得画面":"No image received";
    case lane_output_state::error:return chinese?"错误":"Error";
    }
    return chinese?"未取得画面":"No image received";
}
inline bool lane_output_notice(lane_output_state value) {
    return value!=lane_output_state::not_loaded && value!=lane_output_state::disabled && value!=lane_output_state::ready;
}
inline bool lane_output_preparing(lane_output_state value) {
    return value==lane_output_state::starting || value==lane_output_state::preparing_image;
}
inline bool lane_output_fallback(lane_output_state value) {
    return lane_output_notice(value);
}
}
