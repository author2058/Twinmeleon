#pragma once
#include "../../../src/core/lane_frame_availability.hpp"

namespace ngx_source {
// The game continues through several public boundaries in one frame. Its
// later passthrough can already contain the player composition, so it cannot
// replace an earlier independent lane result in the audience pair.
class AudienceSelection {
    unsigned processed_=0;
public:
    unsigned CopyMask(unsigned processed) {
        processed&=3u;
        if(!processed && processed_)return 0;
        processed_|=processed;
        // A side without processing uses the native reference from the same
        // boundary as the other side's newly returned result.
        return processed?processed|(~processed_&3u):3u;
    }
    void EndFrame() {processed_=0;}
};
}
