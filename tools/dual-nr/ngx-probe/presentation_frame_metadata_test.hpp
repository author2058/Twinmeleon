#pragma once
#include "presentation_frame_metadata.hpp"
#include <cassert>

namespace presentation_frame_metadata_test {
inline void Run() {
    using namespace ngx_presentation_frame;
    Frames captured;captured.track(10);captured.track(20);captured.track(30);
    ngx_source::DisplaySettings display;display.wipe=.2F;
    for(unsigned depth=0;depth!=4;++depth) {
        captured.reset();captured.publish(1,{10,100,display});
        Recording recording;std::vector<Target> targets{captured.target(10)};
        recording.bound(targets,1);recording.bound(targets,1);
        assert(recording.writes.size()==1); // Repeated draws reuse the binding.
        captured.submitted(1,recording.writes);
        for(unsigned i=0;i<depth;++i){auto next=display;next.wipe=.8F;captured.publish(1,{11+i,101+i,next});}
        captured.seal(10,900);
        auto shown=captured.presented_runtime(900);
        assert(shown && shown->source==100 && shown->display.wipe==.2F);
        recording.reset();assert(recording.writes.empty());
        recording.bound(targets,1);captured.submitted(1,recording.writes);
        assert(captured.presented_runtime(900)->source==100); // Future writes do not change an already sealed presentation.
        captured.seal(10,900);assert(captured.presented_runtime(900)->source==100+depth);
    }
    captured.reset();captured.publish(1,{1,200,display});
    auto old=captured.target(20);Recording old_recording;old_recording.write(old);
    captured.forget(20);captured.track(20);captured.submitted(1,old_recording.writes);captured.seal(20,901);
    assert(!captured.presented_runtime(901)); // Reused addresses do not inherit retired content.
    Recording fresh;fresh.write(captured.target(20));captured.submitted(2,fresh.writes);captured.seal(20,901);
    assert(!captured.presented_runtime(901)); // A different queue cannot borrow the global latest frame.
    captured.submitted(1,fresh.writes);captured.seal(20,901);assert(captured.presented_runtime(901)->source==200);
    display.wipe=.6F;captured.publish(1,{2,201,display},20);
    assert(captured.presented_runtime(901)->source==201 && captured.presented_runtime(901)->display.wipe==.6F);
    captured.forget_runtime(901);assert(!captured.presented_runtime(901));
    captured.reset();assert(!captured.enabled() && !captured.presented_runtime(900));

    captured.publish(2,{1,300,display},30); // Present queue has an old late layout.
    display.wipe=.59F;captured.publish(1,{2,301,display,true});
    const auto signal=captured.release(1,42);
    assert(signal && !captured.release(2,17));
    Recording present;present.write(captured.target(30));
    assert(!captured.acquire(2,41,*signal) && !captured.acquire(1,42,*signal));
    captured.submitted(2,present.writes);captured.seal(30,902);
    assert(captured.presented_runtime(902)->source==300);

    display.wipe=.8F;captured.publish(1,{3,302,display,true});
    assert(captured.acquire(2,42,*signal)); // The wait takes the signaled frame, even if NGX has started a later one.
    assert(captured.presented_runtime(902)->source==300);
    captured.submitted(2,present.writes);captured.seal(30,902);
    assert(captured.presented_runtime(902)->source==301 && captured.presented_runtime(902)->display.wipe==.59F);

    captured.publish(2,{4,303,display},30); // A real late write supersedes the imported early layout.
    assert(!captured.acquire(2,42,*signal) && captured.presented_runtime(902)->source==303);
    captured.reset();assert(!captured.observes_handoffs() && !captured.acquire(2,42,*signal));
}
}
