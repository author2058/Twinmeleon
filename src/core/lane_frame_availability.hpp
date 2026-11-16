#pragma once
#include <cstdint>
#include <array>
#include <utility>

namespace twinmeleon {
// Accumulate actual completed consumers across the game's public boundaries,
// then consume them once at the final presentation. Readiness is not output.
struct lane_frame_availability {
    unsigned pending=0;
    unsigned early_pending=0,sealed_early=0;
    std::uint64_t display_epoch=0;
    std::uint64_t display_source=0;
    std::uint64_t audience_epoch=0;
    std::array<std::uint64_t,2> early_sources{},sealed_sources{};
    void received(unsigned slots,bool returned=true,bool early=false,std::uint64_t source=0) noexcept {
        if(early)for(unsigned i=0;i<2;++i)if(slots&(1u<<i))early_sources[i]=source;
        if(returned){pending|=slots&3u;if(early)early_pending|=slots&3u;}
    }
    unsigned complete() noexcept {return std::exchange(pending,0u);}
    bool begin_audience_frame(bool source_present_owned) noexcept {
        if(!source_present_owned){audience_epoch=0;return true;}
        if(!display_epoch || audience_epoch==display_epoch)return false;
        audience_epoch=display_epoch;return true;
    }
    // The game's FG source Present owns this real-frame boundary. A physical
    // presentation must not consume the next real frame's early receipt.
    void seal_display_frame(std::uint64_t epoch,std::uint64_t source=0) noexcept {
        display_source=source;sealed_sources=early_sources;
        display_epoch=epoch;sealed_early=epoch?std::exchange(early_pending,0u):0u;
    }
    unsigned complete_display(unsigned current,bool frame_generation) noexcept {
        if(!frame_generation){early_pending=sealed_early=0;display_epoch=0;return current;}
        return current|(display_epoch?sealed_early:0u);
    }
};
}
