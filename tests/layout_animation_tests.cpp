#include "../src/compositor/layout_animation.hpp"
#include "../src/ui/comparison_labels.hpp"
#include <stdexcept>

void run_layout_animation_tests()
{
    using namespace twinmeleon;
    const auto require=[](bool value){if(!value)throw std::runtime_error("Layout animation contract failed");};
    const auto close=[&](float a,float b){require(std::abs(a-b)<0.0001F);};
    layout_animator animator;
    layout_animation_duration=0;
    auto frame=animator.sample(pair_layout::full_b,0.5F,0.5F,16.0F/9,1,1,0);
    require(frame.valid && !frame.active);close(frame.current.lanes[1].destination[2],1);
    layout_animation_duration=2;
    frame=animator.sample(pair_layout::full_a,0.5F,0.5F,16.0F/9,1,1,10);
    require(frame.active);close(frame.progress,0);close(frame.divider,0);
    frame=animator.sample(pair_layout::full_a,0.5F,0.5F,16.0F/9,1,1,11);
    close(frame.progress,0.5F);close(frame.divider,0.5F);
    require(frame.overlap==layout_overlap::wipe);
    for(const auto& lane:frame.current.lanes){close(lane.destination[2],1);close(lane.destination[3],1);close(lane.source[2],1);}
    ui::comparison_labels labels;
    const auto positioned=ui::position_animated_labels(labels,frame,1920,1080,{{{200,54},{200,54}}});
    require(positioned[0].visible && positioned[1].visible);close(positioned[0].clip.width,960);close(positioned[1].clip.x,960);
    frame=animator.sample(pair_layout::full_a,0.5F,0.5F,16.0F/9,1,1,12);
    require(!frame.active);close(frame.current.lanes[0].destination[2],1);
    frame=animator.sample(pair_layout::player_side_by_side,0.5F,0.5F,16.0F/9,1,1,13);
    require(frame.overlap==layout_overlap::prefer_a);
    for(const auto& lane:frame.from.lanes){close(lane.destination[0],0);close(lane.destination[1],0);close(lane.destination[2],1);close(lane.destination[3],1);}
    frame=animator.sample(pair_layout::player_side_by_side,0.5F,0.5F,16.0F/9,1,1,14);
    close(frame.current.lanes[0].destination[1],0.125F);close(frame.current.lanes[0].destination[2],0.75F);
    const auto prior=frame.current;
    frame=animator.sample(pair_layout::player_top_bottom,0.5F,0.5F,16.0F/9,1,1,14);
    require(frame.current.lanes[0].destination==prior.lanes[0].destination);
    require(frame.overlap==layout_overlap::diagonal);
    layout_animation_duration=0;
    frame=animator.sample(pair_layout::player_top_bottom,0.5F,0.5F,16.0F/9,1,1,14);
    require(!frame.active);close(frame.current.lanes[0].destination[0],0.25F);close(frame.current.lanes[0].destination[3],0.5F);
    // Every existing endpoint retains its old source rectangle and canvas bounds.
    for(const auto kind:{pair_layout::full_a,pair_layout::full_b,pair_layout::split,pair_layout::side_by_side,pair_layout::top_bottom,
        pair_layout::crop_side_by_side,pair_layout::crop_top_bottom,pair_layout::player_side_by_side,pair_layout::player_top_bottom,
        pair_layout::player_crop_top_bottom,pair_layout::player_crop_side_by_side,pair_layout::crop_top_bottom_fill}) {
        const auto geometry=geometry_for(kind,0.3F,0.7F,16.0F/9,0.5F,1);
        for(const auto& lane:geometry.lanes)for(const auto& rectangle:{lane.destination,lane.source}) {
            for(const auto value:rectangle)require(std::isfinite(value) && value>=0 && value<=1);
            require(rectangle[0]+rectangle[2]<=1.0001F && rectangle[1]+rectangle[3]<=1.0001F);
        }
    }
    layout_animation_duration=2;
    for(const auto single:{pair_layout::full_a,pair_layout::full_b})for(const auto dual:{pair_layout::split,pair_layout::player_side_by_side,pair_layout::player_top_bottom}) {
        layout_animator motion;motion.sample(dual,0.4F,0.5F,16.0F/9,1,1,0);
        motion.sample(single,0.4F,0.5F,16.0F/9,1,1,1);
        const auto midway=motion.sample(single,0.4F,0.5F,16.0F/9,1,1,2);
        require(midway.overlap==(single==pair_layout::full_a?layout_overlap::prefer_a:layout_overlap::prefer_b));
        for(const auto& lane:midway.to.lanes){close(lane.destination[2],1);close(lane.destination[3],1);}
    }
    layout_animation_duration=0;
}
