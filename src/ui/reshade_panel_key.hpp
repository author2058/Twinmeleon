#pragma once
#include "layout_preferences.hpp"
#include <reshade.hpp>
#include <charconv>
#include <optional>
#include <string>
#include <string_view>

namespace twinmeleon::ui {
inline std::string reshade_panel_key_value(key_binding binding) {
    // ReShade's array is VK/Ctrl/Shift/Alt, while our modifier bits are Ctrl/Alt/Shift.
    std::string value;
    for(unsigned field:{binding.key,binding.modifiers&1U,(binding.modifiers>>2)&1U,(binding.modifiers>>1)&1U}) {
        value+=std::to_string(field);value+='\0';
    }
    return value;
}
inline std::optional<key_binding> reshade_panel_key_binding(std::string_view value) {
    std::array<unsigned,4> fields{};
    for(auto& field:fields) {
        const auto end=value.find('\0');
        if(end==std::string_view::npos)return std::nullopt;
        const auto parsed=std::from_chars(value.data(),value.data()+end,field);
        if(parsed.ec!=std::errc{} || parsed.ptr!=value.data()+end)return std::nullopt;
        value.remove_prefix(end+1);
    }
    return key_binding{fields[0],(fields[1]?1U:0U)|(fields[2]?4U:0U)|(fields[3]?2U:0U)};
}
inline bool load_reshade_panel_key(reshade::api::effect_runtime* runtime,key_binding& binding) {
    std::array<char,64> value{};size_t size=value.size();
    if(!reshade::get_config_value(runtime,"INPUT","KeyOverlay",value.data(),&size)) {
        size=value.size();
        if(!reshade::get_config_value(nullptr,"INPUT","KeyOverlay",value.data(),&size))return false;
    }
    if(const auto parsed=reshade_panel_key_binding(std::string_view(value.data(),size)))binding=*parsed;
    else reshade::log::message(reshade::log::level::error,"Could not read ReShade INPUT/KeyOverlay: expected VK/Ctrl/Shift/Alt.");
    return true;
}
inline void save_reshade_panel_key(reshade::api::effect_runtime* runtime,key_binding binding) {
    const auto value=reshade_panel_key_value(binding);
    // A non-null runtime makes ReShade reload its active shortcut as well as save the INI.
    reshade::set_config_value(runtime,"INPUT","KeyOverlay",value.data(),value.size());
}
}
