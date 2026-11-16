#include "../src/ui/layout_preferences.hpp"
#include <cstdlib>
#include <iostream>

void run_layout_preferences_tests() {
    using namespace twinmeleon::ui;
    auto require=[](bool value,const char* message){if(!value){std::cerr<<message<<'\n';std::exit(EXIT_FAILURE);}};
    auto p=layout_preferences{};
    p.direct[static_cast<unsigned>(layout::wipe)]={75,3};
    p.move(0,1);p.move(1,1);
    require(p.order[2]==layout::wipe,"Moving a row preserves its layout identity");
    require(p.direct[static_cast<unsigned>(layout::wipe)].modifiers==3,"Reordering retains the layout's direct binding");
    require(p.next(layout::full_b,[](auto){return true;})==layout::full_a,"Cycle follows the edited visible order");
    p.cycle.fill(false);
    require(p.next(layout::wipe,[](auto){return true;})==layout::wipe,"An empty cycle leaves the active layout unchanged");
    p.cycle[static_cast<unsigned>(layout::full_a)]=true;
    require(p.next(layout::wipe,[](auto value){return value!=layout::full_a;})==layout::wipe,"Unavailable layouts are skipped without changing a preference");
    auto o=layout_preferences::output();
    require(o.next(layout::follow,[](auto){return true;})==layout::wipe,"Output cycle starts Follow then Wipe");
    require(o.cycle[static_cast<unsigned>(layout::side_by_side)] && !p.cycle[static_cast<unsigned>(layout::side_by_side)],"The two endpoints keep independent cycle membership");
    for(const auto value:comparison_layout_order) {
        require(layout_for(display_for(value))==value,"Every player layout retains its selected highlight");
        require(layout_for(capture_for(value))==value,"Every audience layout retains its selected highlight");
    }
    require(layout_for(capture_for(layout::follow))==layout::follow,"Audience Follow remains independent");
    require(static_cast<unsigned>(twinmeleon::display_mode::wipe)==3 &&
        static_cast<unsigned>(twinmeleon::capture_layout::follow_player)==6,"Existing configuration enum values remain stable");
    auto fresh=layout_preferences{};
    const auto output=layout_preferences::output();
    for(unsigned i=0;i<fresh.count;++i)
        require(fresh.order[i]==output.order[i+1],"Both endpoint lists come from the same ordered layout catalog");
    require(!fresh.cycle[8] && !output.cycle[8],"The new crop row does not alter existing cycle membership");
    const std::array<unsigned,9> legacy={1,0,2,3,4,5,6,0,0};
    fresh.direct[6]={75,3};fresh.cycle[6]=true;
    require(fresh.restore_order(legacy,7),"Existing seven-row player order migrates");
    require(fresh.order[0]==layout::full_b && fresh.order[6]==layout::crop_top_bottom_fill && fresh.order[7]==layout::crop_top_bottom,
        "Migration inserts the new row before portrait while preserving the prior relative order");
    require(fresh.direct[6].key==75 && fresh.direct[6].modifiers==3 && fresh.cycle[6],"Portrait bindings and cycle membership retain their old IDs");
    auto migratedOutput=layout_preferences::output();
    require(migratedOutput.restore_order({7,0,1,2,3,4,5,6,0},8) && migratedOutput.order[7]==layout::crop_top_bottom_fill && migratedOutput.order[8]==layout::crop_top_bottom,
        "Existing audience rows migrate without moving Follow");
    require(fresh.restore_order({1,0,2,3,4,5,8,6,0},8),"New saved player order accepts sparse stable layout IDs");
    struct input { bool ctrl=false,alt=false,shift=false; bool is_key_pressed(unsigned key)const{return key==75;}bool is_key_down(unsigned key)const{return key==0x11?ctrl:key==0x12?alt:key==0x10?shift:key==75;} } keys;
    key_binding binding{75,3};keys.ctrl=keys.alt=true;
    require(binding.pressed(keys),"Ctrl+Alt direct binding is recognized");
    require(binding.down(keys),"Holding a movement binding respects its modifiers");keys.shift=true;
    require(!binding.pressed(keys),"An extra modifier does not trigger a different binding");
    require(!binding.down(keys),"An extra modifier does not move the wipe");
    const auto center=[](twinmeleon::display_mode mode,float t,float aspect){return twinmeleon::crop_center_percentage(mode,t,aspect);};
    using mode=twinmeleon::display_mode;
    const auto near=[](float a,float b){return a>b-0.001F && a<b+0.001F;};
    require(near(center(mode::crop_side_by_side,0.3F,16.0F/9),40),"Normalized crop 0.30 must display the actual 40% source center");
    require(near(center(mode::crop_top_bottom_fill,0,16.0F/9),25) && near(center(mode::crop_top_bottom_fill,1,16.0F/9),75),"Vertical crop percentages must use its actual source travel");
    require(near(center(mode::crop_top_bottom,0,16.0F/9),31.640625F) && near(center(mode::crop_top_bottom,1,16.0F/9),68.359375F),"Portrait crop percentages must follow its actual visible fraction");
    require(near(center(mode::crop_top_bottom,0,9.0F/16),25) && near(center(mode::crop_top_bottom,1,9.0F/16),75),"Portrait sources with vertical crop must use the vertical travel");
    require(near(center(mode::crop_top_bottom,0,9.0F/8),50),"A cropped layout with no actual travel must remain centered");
    for(const auto uncropped:{mode::full_a,mode::full_b,mode::wipe,mode::legacy_split_50_50,mode::side_by_side,mode::top_bottom})
        require(near(center(uncropped,0,16.0F/9),25) && near(center(uncropped,0.3F,16.0F/9),40) && near(center(uncropped,0.5F,16.0F/9),50) && near(center(uncropped,1,16.0F/9),75),"Uncropped layouts must preview normalized travel as 25%–75%");
    require(near(center(mode::crop_top_bottom,0.5F,16.0F/9),50),"Reset travel 0.50 must display actual center 50%");
    std::cout<<"Unified layout preference tests passed.\n";
}
