#pragma once
#include "audience_selection.hpp"
#include "lane_input_contract.hpp"
#include <stdexcept>

inline void AudienceSelectionTest() {
    using ngx_source::AudienceSelection;
    auto expect=[](unsigned actual,unsigned expected) {
        if(actual!=expected)throw std::runtime_error("Audience selection lost per-frame output provenance");
    };
    AudienceSelection selection;
    expect(selection.CopyMask(2),3); // Early B, matching native A.
    expect(selection.CopyMask(2),3); // B genuinely writes again at Present.
    expect(selection.CopyMask(0),0); // Empty FX must retain both snapshots.
    selection.EndFrame();
    expect(selection.CopyMask(0),3); // NR off: refresh the current reference.
    expect(selection.CopyMask(0),3);
    expect(selection.CopyMask(0),3);
    selection.EndFrame();
    expect(selection.CopyMask(3),3); // Two early consumers.
    expect(selection.CopyMask(1),1); // Only A has a genuine later output.
    expect(selection.CopyMask(0),0);
    selection.EndFrame();
    expect(selection.CopyMask(0),3);
    expect(selection.CopyMask(1),3); // Actual A with matching native B.
    expect(selection.CopyMask(2),2); // B later updates without replacing A.
    selection.EndFrame();
    expect(selection.CopyMask(0),3); // No previous-frame processing survives.

    twinmeleon::lane_frame_availability outputs;
    expect(outputs.complete(),0); // A running game can have no plugin input.
    const auto automatic=ngx_host::LaneInputContract::Combined();
    outputs.received(3,automatic.UsesReturnedOutput(ngx_host::present_stage,0));
    outputs.received(3,automatic.UsesReturnedOutput(ngx_host::effects_stage,0));
    expect(outputs.complete(),0); // Empty scene roundtrips are not plugin output.
    outputs.received(1);outputs.received(2);
    expect(outputs.complete(),3); // Early A and late B are independent.
    expect(outputs.complete(),0); // No stale frame survives the next Present.
    outputs.received(2);expect(outputs.complete(),2); // B continues while A is missing.
    outputs.received(3);expect(outputs.complete(),3); // Both recover without reset.

    outputs.received(3,true,true,10);outputs.seal_display_frame(100,10);
    expect(outputs.begin_audience_frame(true),true);expect(outputs.complete(),3);
    outputs.received(2,true,true,11); // The next NGX input can precede an extra physical present.
    expect(outputs.begin_audience_frame(true),false);
    outputs.seal_display_frame(101,11);
    expect(outputs.begin_audience_frame(true),true);expect(outputs.complete(),2);
    outputs.seal_display_frame(102,12);
    expect(outputs.begin_audience_frame(true),true);expect(outputs.complete(),0); // A genuinely empty real frame still falls back.
    expect(outputs.begin_audience_frame(true),false);
    expect(outputs.begin_audience_frame(false),true); // FG off restores ordinary per-Present consumption.
    outputs.received(1);expect(outputs.complete(),1);
}
