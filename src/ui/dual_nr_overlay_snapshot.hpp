#pragma once
#include "comparison_output_status.hpp"
#include "../compositor/compositor_types.hpp"
#include <mutex>

namespace twinmeleon::ui {
// Completed CPU metadata only: no borrowed session, texture or GPU ownership.
// Publishing never holds this mutex across a host/GPU wait. Physical FG
// callbacks can therefore draw decorations while the next real frame runs.
struct dual_nr_overlay_frame {
    unsigned pair{};
    display_mode mode=display_mode::full_b;
    float wipe=0.5F;
    bool has_frame{};
    comparison_output_status outputs;
    layout_animation_frame animation{};
};
class dual_nr_overlay_snapshot {
    std::mutex mutex_;
    const void* runtime_=nullptr;
    dual_nr_overlay_frame frame_;
public:
    void publish(const void* runtime,const dual_nr_overlay_frame& frame) {
        std::scoped_lock lock(mutex_);runtime_=runtime;frame_=frame;
    }
    dual_nr_overlay_frame read(const void* runtime) {
        std::scoped_lock lock(mutex_);return runtime_==runtime?frame_:dual_nr_overlay_frame{};
    }
    void clear(const void* runtime) {
        std::scoped_lock lock(mutex_);if(runtime_==runtime){runtime_=nullptr;frame_={};}
    }
};
}
