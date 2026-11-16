#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include "../compositor/compositor_types.hpp"

namespace twinmeleon::ui {
enum class layout : unsigned { wipe, full_b, full_a, side_by_side, crop_side_by_side, top_bottom, crop_top_bottom, follow, crop_top_bottom_fill };
constexpr bool cropped(layout value) noexcept {return value==layout::crop_side_by_side || value==layout::crop_top_bottom || value==layout::crop_top_bottom_fill;}
inline constexpr std::array<layout,8> comparison_layout_order{layout::wipe,layout::full_b,layout::full_a,layout::side_by_side,layout::crop_side_by_side,layout::top_bottom,layout::crop_top_bottom_fill,layout::crop_top_bottom};
constexpr display_mode display_for(layout value) noexcept {
    switch(value) {
    case layout::full_a:return display_mode::full_a;
    case layout::full_b:return display_mode::full_b;
    case layout::side_by_side:return display_mode::side_by_side;
    case layout::crop_side_by_side:return display_mode::crop_side_by_side;
    case layout::top_bottom:return display_mode::top_bottom;
    case layout::crop_top_bottom:return display_mode::crop_top_bottom;
    case layout::crop_top_bottom_fill:return display_mode::crop_top_bottom_fill;
    default:return display_mode::wipe;
    }
}
constexpr layout layout_for(display_mode value) noexcept {
    switch(value) {
    case display_mode::full_a:return layout::full_a;
    case display_mode::full_b:return layout::full_b;
    case display_mode::side_by_side:return layout::side_by_side;
    case display_mode::crop_side_by_side:return layout::crop_side_by_side;
    case display_mode::top_bottom:return layout::top_bottom;
    case display_mode::crop_top_bottom:return layout::crop_top_bottom;
    case display_mode::crop_top_bottom_fill:return layout::crop_top_bottom_fill;
    default:return layout::wipe;
    }
}
constexpr capture_layout capture_for(layout value) noexcept {
    switch(value) {
    case layout::full_a:return capture_layout::full_a;
    case layout::full_b:return capture_layout::full_b;
    case layout::side_by_side:return capture_layout::side_by_side;
    case layout::crop_side_by_side:return capture_layout::crop_side_by_side;
    case layout::top_bottom:return capture_layout::top_bottom;
    case layout::crop_top_bottom:return capture_layout::crop_top_bottom;
    case layout::crop_top_bottom_fill:return capture_layout::crop_top_bottom_fill;
    case layout::wipe:return capture_layout::wipe;
    default:return capture_layout::follow_player;
    }
}
constexpr layout layout_for(capture_layout value) noexcept {
    switch(value) {
    case capture_layout::full_a:return layout::full_a;
    case capture_layout::full_b:return layout::full_b;
    case capture_layout::side_by_side:return layout::side_by_side;
    case capture_layout::crop_side_by_side:return layout::crop_side_by_side;
    case capture_layout::top_bottom:return layout::top_bottom;
    case capture_layout::crop_top_bottom:return layout::crop_top_bottom;
    case capture_layout::crop_top_bottom_fill:return layout::crop_top_bottom_fill;
    case capture_layout::wipe:case capture_layout::legacy_split_50_50:return layout::wipe;
    default:return layout::follow;
    }
}
struct key_binding {
    unsigned key=0, modifiers=0;
    template<class Input> bool down(const Input& input) const {
        return key && input.is_key_down(key)
            && ((input.is_key_down(0x11)?1U:0U)|(input.is_key_down(0x12)?2U:0U)|(input.is_key_down(0x10)?4U:0U))==modifiers;
    }
    template<class Input> bool pressed(const Input& input) const {
        return key && input.is_key_pressed(key)
            && ((input.is_key_down(0x11)?1U:0U)|(input.is_key_down(0x12)?2U:0U)|(input.is_key_down(0x10)?4U:0U))==modifiers;
    }
};
struct layout_preferences {
    std::array<layout,9> order{};
    std::array<bool,9> cycle{true,true,true,false,false,false,false,false,false};
    std::array<key_binding,9> direct{};
    key_binding cycle_key{'7',0};
    unsigned count=8;
    bool expanded=false;
    layout_preferences() {
        std::copy(comparison_layout_order.begin(),comparison_layout_order.end(),order.begin());
        order.back()=layout::follow;
    }
    static layout_preferences output() {
        layout_preferences p;
        std::rotate(p.order.begin(),p.order.end()-1,p.order.end());
        p.cycle={true,false,false,true,true,true,true,true,false}; p.cycle_key={'8',0}; p.count=9;
        return p;
    }
    // Old IDs remain stable. Insert the new row before the old portrait row
    // without discarding a user's existing order or per-layout preferences.
    bool restore_order(const std::array<unsigned,9>& values,unsigned stored_count) {
        if(!stored_count || stored_count>count)return false;
        auto restored=order;
        std::array<bool,9> seen{};
        for(unsigned i=0;i<stored_count;++i) {
            const auto value=values[i];
            if(value>=seen.size() || seen[value] || (count==8 && value==static_cast<unsigned>(layout::follow)))return false;
            seen[value]=true;restored[i]=static_cast<layout>(value);
        }
        if(!seen[static_cast<unsigned>(layout::crop_top_bottom_fill)]) {
            const auto position=std::find(restored.begin(),restored.begin()+stored_count,layout::crop_top_bottom);
            std::move_backward(position,restored.begin()+stored_count,restored.begin()+stored_count+1);
            *position=layout::crop_top_bottom_fill;++stored_count;
        }
        if(stored_count!=count)return false;
        order=restored;return true;
    }
    void move(unsigned row,int direction) {
        const int next=static_cast<int>(row)+direction;
        if(row<count && next>=0 && next<static_cast<int>(count)) std::swap(order[row],order[static_cast<unsigned>(next)]);
    }
    template<class Available> layout next(layout active,Available available) const {
        auto found=std::find(order.begin(),order.begin()+count,active);
        unsigned begin=found==order.begin()+count?count-1:static_cast<unsigned>(found-order.begin());
        for(unsigned step=1;step<=count;++step) {
            const auto value=order[(begin+step)%count];
            if(cycle[static_cast<unsigned>(value)] && available(value)) return value;
        }
        return active;
    }
};
}
