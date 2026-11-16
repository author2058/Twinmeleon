#pragma once
#include <algorithm>
#include <cmath>

namespace twinmeleon::ui {
// Presentation only: readiness remains owned by the existing host lifecycle.
class initializing_capsule_motion {
    double started_{};
    float from_{};
    bool entering_{};
    bool finish_entry_{};
public:
    static constexpr double duration=0.4;
    static constexpr double completion_hold=0.5;
    void show(double now) {
        if(!entering_){from_=value(now);started_=now;entering_=true;}
        finish_entry_=true;
    }
    float value(double now) const {
        const double p=std::clamp((now-started_)/duration,0.0,1.0);
        if(p==1.0) return entering_?1.0F:0.0F;
        const double eased=entering_?std::sin(p*1.5707963267948966):1.0-std::cos(p*1.5707963267948966);
        const float target=entering_?1.0F:0.0F;
        return from_+(target-from_)*static_cast<float>(eased);
    }
    float update(bool preparing,double now) {
        // An explicit source switch may finish in the same frame. Its notice
        // still enters fully, without pretending that the source remains busy.
        if(!preparing && entering_ && finish_entry_ && now-started_<duration)return value(now);
        if(preparing!=entering_) {
            // This is a visual hold only; host readiness and input stay live.
            from_=value(now);started_=now+(preparing?0.0:completion_hold);entering_=preparing;finish_entry_=false;
        }
        return value(now);
    }
    bool visible(double now) const {return entering_ || value(now)>0.0F;}
};
}
