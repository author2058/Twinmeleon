#pragma once
#include <array>
#include <charconv>
#include <string_view>
#include <stdexcept>

// Test input only. Production environments contain no assumed menu shortcut.
namespace ngx_diagnostic {
inline unsigned MenuKey(std::string_view text) {
    unsigned value=0;
    const auto result=std::from_chars(text.data(),text.data()+text.size(),value);
    if(result.ec!=std::errc{} || result.ptr!=text.data()+text.size() || !value || value>255)
        throw std::runtime_error("Diagnostic menu key must be a decimal virtual-key value from 1 to 255");
    return value;
}
inline std::array<unsigned,2> MenuKeys(std::string_view text) {
    const auto comma=text.find(',');
    if(comma==std::string_view::npos) throw std::runtime_error("Diagnostic menu fixture requires two comma-separated virtual keys");
    return {MenuKey(text.substr(0,comma)),MenuKey(text.substr(comma+1))};
}
}
