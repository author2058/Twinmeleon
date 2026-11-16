#pragma once

namespace twinmeleon {
// Pair 0: A/B; pair 1: A/Native; pair 2: Native/B. -1 is the native side.
inline constexpr int comparison_plugin_slot(unsigned pair,unsigned side) noexcept {
    return pair==0?static_cast<int>(side):pair==1?(side==0?0:-1):(side==1?1:-1);
}
inline constexpr unsigned comparison_plugin_mask(unsigned pair,unsigned sides) noexcept {
    unsigned result=0;
    for(unsigned side=0;side<2;++side)if(sides&(1u<<side)) {
        const auto slot=comparison_plugin_slot(pair,side);
        if(slot>=0)result|=1u<<slot;
    }
    return result;
}
// Single-plugin replay retains its Native/plugin branch order. Presentation
// changes the consumer mapping, never the plugin's input or processing branch.
inline constexpr unsigned comparison_replay_side(unsigned pair,unsigned side) noexcept {
    return pair==1?1u-side:side;
}
inline constexpr unsigned comparison_replay_mask(unsigned pair,unsigned branches) noexcept {
    unsigned result=0;
    for(unsigned side=0;side<2;++side)if(branches&(1u<<comparison_replay_side(pair,side)))result|=1u<<side;
    return result;
}
}
