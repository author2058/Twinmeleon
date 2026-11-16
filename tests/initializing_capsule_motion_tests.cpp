#include "../src/ui/initializing_capsule_motion.hpp"
#include "../src/ui/lane_indicator.hpp"
#include <stdexcept>

namespace {
void near(float actual,float expected,const char* message) {
    if(std::abs(actual-expected)>0.0001F) throw std::runtime_error(message);
}
}
void run_initializing_capsule_motion_tests() {
    using twinmeleon::ui::lane_indicator_state;
    using twinmeleon::ui::lane_indicator_color;
    using twinmeleon::ui::lane_output_state;
    lane_indicator_state a{lane_output_state::no_image},b{lane_output_state::ready};
    if(lane_indicator_color(a)!=IM_COL32(239,193,85,255))
        throw std::runtime_error("A ready host without current output must remain yellow in both UI locations");
    if(lane_indicator_color(b)!=IM_COL32(85,217,139,255))
        throw std::runtime_error("The other lane's current output must remain green");
    a.value=lane_output_state::preparing_image;a.pulse=0.5F;
    if(lane_indicator_color(a)!=IM_COL32(239,193,85,127))
        throw std::runtime_error("The startup notice and panel must share the same pulse alpha");
    a.value=lane_output_state::error;
    if(lane_indicator_color(a)!=IM_COL32(239,95,104,255) || lane_indicator_color(b)!=IM_COL32(85,217,139,255))
        throw std::runtime_error("A lane failure must override yellow without changing the healthy lane");
    a={lane_output_state::ready};
    if(lane_indicator_color(a)!=lane_indicator_color(b))
        throw std::runtime_error("A newly available output must recover the same ready indicator");
    if(lane_indicator_color({})!=IM_COL32(170,181,196,90))
        throw std::runtime_error("An unloaded lane must use the same inactive indicator");

    using twinmeleon::ui::initializing_capsule_motion;
    initializing_capsule_motion motion;
    near(motion.update(false,1.0),0,"An empty session must not show a capsule");
    near(motion.update(true,1.0),0,"Initialization must start outside the screen");
    near(motion.update(true,1.2),0.70710678F,"Entry must follow the 400 ms SineOut curve");
    near(motion.update(true,1.5),1,"A preparing session must stay at its resting position");
    near(motion.update(false,2.0),1,"Readiness must keep the capsule in place");
    near(motion.update(false,2.49),1,"Completion must hold for half a second");
    near(motion.update(false,2.5),1,"The exit must start only after the completion hold");
    near(motion.update(false,2.7),0.70710678F,"Exit must follow the 400 ms SineIn curve after the hold");
    near(motion.update(false,3.0),0,"A completed or failed initialization must leave the screen");
    if(motion.visible(3.0)) throw std::runtime_error("An exited capsule must stop drawing");

    motion.update(true,4.0);
    const auto interrupted=motion.update(true,4.1);
    near(motion.update(false,4.1),interrupted,"Early completion must not jump to the resting position");
    near(motion.update(false,4.3),interrupted,"Early completion must hold its continuous position");
    near(motion.update(true,4.3),interrupted,"Applying a selection during the hold must not jump");
    near(motion.update(true,4.8),1,"A new initialization must enter again");
    motion.update(false,5.0);
    const auto exiting=motion.update(false,5.7);
    near(exiting,0.70710678F,"Cancellation must use the same delayed exit animation");
    near(motion.update(true,5.7),exiting,"Applying a selection during exit must not jump");
    near(motion.update(true,6.2),1,"Reapplying during exit must restore the resting position");
    motion.update(false,6.3);
    near(motion.update(false,7.3),0,"Cancellation must finish the same exit animation");

    // A source selection can succeed before its first rendered UI frame.
    motion.show(8.0);
    near(motion.update(false,8.0),0,"An instant switch must still start outside the viewport");
    if(!motion.visible(8.0))throw std::runtime_error("An instant source switch lost its notice");
    near(motion.update(false,8.2),0.70710678F,"An instant switch must keep the original entry curve");
    near(motion.update(false,8.4),1,"An instant switch must finish entering before holding");
    near(motion.update(false,8.8),1,"An instant switch must keep the half-second completion hold");
    near(motion.update(false,9.1),0.70710678F,"An instant switch must keep the original exit curve");
    const auto during_exit=motion.value(9.1);
    motion.show(9.1);
    near(motion.update(false,9.1),during_exit,"A second source switch must not jump during exit");
    near(motion.update(false,9.6),1,"A repeated instant switch must enter again");
    near(motion.update(false,10.6),0,"A completed source switch must stop drawing");
}
