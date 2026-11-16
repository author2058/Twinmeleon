#pragma once

namespace twinmeleon::ui {
// Use the UI's existing counters, including frames which reuse cached geometry.
class panel_framerate {
    int frame_=0;
    double time_=0,rate_=0;
    bool initialized_=false;
public:
    void reset() {initialized_=false;rate_=0;}
    double sample(int frame,double time) {
        if(!initialized_ || frame<frame_ || time<time_) {
            frame_=frame;time_=time;rate_=0;initialized_=true;
        }
        const double elapsed=time-time_;
        if(elapsed>=0.1) {
            rate_=static_cast<double>(frame-frame_)/elapsed;
            frame_=frame;time_=time;
        }
        return rate_;
    }
};
}
