#pragma once
#include <array>
#include <string>
#include "../core/comparison_selection.hpp"
#include "lane_output_state.hpp"

namespace twinmeleon::ui {
// Physical plugin slots stay independent from the two displayed comparison
// sides. Player and audience consumers supply their own completed-output mask.
struct comparison_output_status {
    unsigned selected{},display{},audience{},preparing{},failed{};
    std::array<lane_output_state,2> player{},spectator{};
    lane_output_state state(unsigned slot,bool audience_output=false) const {
        return (audience_output?spectator:player).at(slot);
    }
    unsigned unavailable(bool audience_output) const {
        unsigned result=0;
        for(unsigned slot=0;slot<2;++slot)if(selected&(1u<<slot)) {
            const auto value=state(slot,audience_output);
            if(lane_output_fallback(value) && !lane_output_preparing(value))result|=1u<<slot;
        }
        return result;
    }
    // A native comparison side needs no plugin receipt. Fallback textures do
    // not prove that a selected plugin produced an image for this frame.
    unsigned missing_output_sides(unsigned pair,bool audience_output) const {
        const unsigned missing=selected&~(audience_output?audience:display);
        unsigned sides=0;
        for(unsigned side=0;side<2;++side)
            if(comparison_plugin_mask(pair,1u<<side)&missing)sides|=1u<<side;
        return sides;
    }
    void clear(unsigned slots) {display&=~slots;audience&=~slots;}
};
struct comparison_label_content {
    std::array<std::string,2> captions;
    unsigned unavailable{},preparing{};
    std::array<lane_output_state,2> states{};
};
inline comparison_label_content comparison_output_labels(const std::array<std::string,2>& captions,
    const std::string& native,unsigned pair,const comparison_output_status& status,bool audience) {
    comparison_label_content result;
    const auto unavailable=status.unavailable(audience);
    for(unsigned side=0;side<2;++side) {
        const int slot=comparison_plugin_slot(pair,side);
        const unsigned bit=slot<0?0u:1u<<slot;
        const bool warning=(unavailable&bit)!=0;
        // A selected lane keeps its identity while preparing or unavailable.
        // Only an intentionally native side is named Native.
        result.captions[side]=(status.selected&bit)?captions[slot]:native;
        if(status.selected&bit)result.states[side]=status.state(static_cast<unsigned>(slot),audience);
        if(warning)result.unavailable|=1u<<side;
        if(lane_output_preparing(result.states[side]))result.preparing|=1u<<side;
    }
    return result;
}
struct comparison_label_notice {
    bool show_regular=true;
    bool chinese{};
    std::array<lane_output_state,2> states{};
    std::string hint;
    unsigned status_mask() const {
        return (lane_output_notice(states[0])?1u:0u)|(lane_output_notice(states[1])?2u:0u);
    }
    const char* title_for(unsigned side) const {return lane_output_text(states[side],chinese);}
    bool has_hint(unsigned side) const {return states[side]==lane_output_state::error && !hint.empty();}
};
}
