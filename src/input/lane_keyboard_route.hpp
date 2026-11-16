#pragma once
#include <array>
#include <bitset>

namespace twinmeleon {
enum class lane_keyboard_target : unsigned { both, a, b };

class lane_keyboard_route {
    lane_keyboard_target requested_=lane_keyboard_target::both;
    lane_keyboard_target chord_=lane_keyboard_target::both;
    std::array<unsigned,256> held_{};
    unsigned held_count_=0;
    unsigned chord_mask_=0;
    unsigned reserved_key_=0,reserved_modifiers_=0;
    std::bitset<512> reserved_text_;
public:
    static constexpr unsigned mask(lane_keyboard_target target) {
        return target==lane_keyboard_target::a?1U:target==lane_keyboard_target::b?2U:3U;
    }
    lane_keyboard_target requested() const {return requested_;}
    lane_keyboard_target effective() const {return held_count_?chord_:requested_;}
    void select(lane_keyboard_target target) {requested_=target;}
    void reserve_shortcut(unsigned key,unsigned modifiers) {reserved_key_=key;reserved_modifiers_=modifiers;}
    bool needs_shortcut_modifiers(unsigned key) const {return key && key==reserved_key_ && key<held_.size() && !held_[key];}
    bool suppress_text(unsigned scan) const {return scan && scan<reserved_text_.size() && reserved_text_[scan];}
    void clear() {held_.fill(0);held_count_=0;reserved_text_.reset();}
    unsigned down(unsigned key,unsigned available,unsigned modifiers=0,unsigned scan=0) {
        if(key>=held_.size())return 0;
        if(!held_[key]) {
            // A held combination keeps one target until every key is released.
            if(!held_count_){chord_=requested_;chord_mask_=mask(chord_)&available;}
            const bool reserved=key && key==reserved_key_ && modifiers==reserved_modifiers_;
            held_[key]=4U|(reserved?8U:(chord_mask_&available));++held_count_;
            // A character may be queued after key-up. Replace its ownership
            // on the next fresh down, without rewriting ordinary/repeated keys.
            if(scan && scan<reserved_text_.size() && (reserved || reserved_text_[scan]))reserved_text_.set(scan,reserved);
        }
        return held_[key]&3U;
    }
    unsigned up(unsigned key) {
        if(key>=held_.size() || !held_[key])return 0;
        const auto result=held_[key]&3U;held_[key]=0;--held_count_;return result;
    }
    unsigned focus_mask(int mouse_owner) const {
        const auto active=held_count_?chord_mask_:mask(requested_);
        return effective()==lane_keyboard_target::both?
            (mouse_owner>=0?active&(1U<<static_cast<unsigned>(mouse_owner)):0U):active;
    }
    unsigned text(int mouse_owner,unsigned available) const {return focus_mask(mouse_owner)&available;}
    void retire(unsigned lane) {
        const auto bit=1U<<lane;chord_mask_&=~bit;
        for(auto& route:held_)route&=~bit;
    }
};
}
