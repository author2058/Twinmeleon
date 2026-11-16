#include "../tools/dual-nr/ngx-probe/startup_progress.hpp"
#include "../tools/dual-nr/ngx-probe/pair_display.hpp"
#include "../tools/dual-nr/ngx-probe/source_presentation_metadata.hpp"
#include "../src/ui/comparison_output_status.hpp"
#include "../src/diagnostics/logging.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool value,const char* message) {if(!value){std::cerr<<message<<'\n';throw std::runtime_error(message);}}
}
void run_dual_nr_startup_tests() {
    // A worker must select copied values without touching live DXGI objects.
    // Deliberately invalid pointers catch accidental interface calls here.
    {
        ngx_source::PresentationMetadata metadata;
        auto* chain=reinterpret_cast<reshade::api::swapchain*>(1);
        auto* other=reinterpret_cast<reshade::api::swapchain*>(2);
        auto* runtime=reinterpret_cast<reshade::api::effect_runtime*>(3);
        auto* window=reinterpret_cast<void*>(4);
        D3D12_RESOURCE_DESC desc{};desc.Width=1280;desc.Height=800;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        metadata.swapchains[chain]={10,desc};
        metadata.swapchains[other]={20,{}};
        metadata.runtimes[runtime]={10,30,window,reshade::api::device_api::d3d11};
        require(metadata.Description(window,99).Width==1280,"D3D11 transport must find presentation by source window, not its private D3D12 queue");
        require(metadata.Description(nullptr,30).Height==800 && metadata.Description(nullptr,99).Width==0,"Presentation queue identity was lost");
        require(metadata.RuntimeFor(chain)==runtime && metadata.RuntimeFor(other)==nullptr,"Same-window swapchains must retain distinct native identities");
        require(metadata.Matches(chain,10) && !metadata.Matches(chain,20),"Presentation state was attached to another swapchain");
        require(metadata.RuntimeFor(window,reshade::api::device_api::d3d11)==runtime && metadata.RuntimeFor(window,reshade::api::device_api::d3d12)==nullptr,"Logical presentation selected the wrong source API");
        metadata.swapchains[chain].description.Width=1920;
        require(metadata.Description(window,30).Width==1920,"Swapchain rebuild did not replace presentation dimensions");
        metadata.swapchains.erase(chain);
        require(metadata.Description(window,30).Width==0 && metadata.RuntimeFor(chain)==nullptr,"Destroyed swapchain metadata remained usable");
        metadata.swapchains[chain]={10,desc};metadata.runtimes.erase(runtime);
        require(metadata.Description(window,30).Width==0,"Destroyed runtime remained eligible for background startup");
    }
    // This source-order regression covers the startup failure that occurs before
    // any GPU host exists: invalid saved package -> install -> explicit Apply.
    // The real callbacks stay in observer.cpp; do not duplicate their setup here.
    std::ifstream observer("tools/dual-nr/ngx-probe/observer.cpp",std::ios::binary);
    require(static_cast<bool>(observer),"Normal-startup source contract is unavailable");
    const std::string source(std::istreambuf_iterator<char>(observer),{});
    const auto begin=source.find("void ConfigureNormalStartup() {");
    const auto end=source.find("void RequestSession(",begin);
    require(begin!=source.npos && end!=source.npos,"Normal-startup configuration boundary is missing");
    const auto startup=source.substr(begin,end-begin);
    const auto selection=startup.find("ngx_environment::ReadSession(normal_session_path,ngx_managed::selection,");
    require(selection!=startup.npos,"Saved selection must still be read and validated");
    for(const char* service:{"continuation::enabled=continuation::separate_submit=true;",
        "ngx_source::start_managed=&ngx_managed::Start;","ngx_source::stop_managed=&ngx_managed::Stop;",
        "ngx_source::report_lane_failure=&HostLaneFailed;","ngx_source::managed_lane_starter=&ngx_managed::Starter;",
        "ngx_source::retire_lane_ui=","ngx_source::start_managed_lane=&ngx_managed::StartLane;",
        "ngx_source::stop_managed_lane=&ngx_managed::StopLane;"})
        require(startup.find(service)<selection,"A saved-package error can still skip a normal runtime service");
    const auto attempted=startup.find("normal_configuration_attempted=true;");
    require(startup.find("ngx_source::stop_managed_lane=")<attempted && attempted<selection,
        "The one-shot configuration attempt must follow runtime setup, not mark incomplete setup as initialized");
    const auto validation=startup.find("ngx_environment::ValidateRuntime(ngx_managed::selection,&ReportLaneConfigurationFailure);");
    require(validation!=startup.npos && validation>selection,
        "Invalid saved packages must retain their original validation failure");
    require(source.find("if((processing_failed && !normal_startup) || (!continuation::enabled")!=source.npos,
        "An invalid normal selection must not discard resource observations needed by later Apply");
    for(unsigned previous=0;previous<3;++previous)for(unsigned mask=0;mask<4;++mask)for(unsigned current=0;current<3;++current) {
        const unsigned selected=(mask&1)+((mask>>1)&1),slot=mask==2?1:0;
        const unsigned expected=selected==1?slot+1:selected==2 && previous!=2?0:current;
        require(ngx_source::ComparisonAfterSelection(current,previous,selected,slot)==expected,
            "Selection transition failed to restore A/B or overwrote an existing dual comparison");
    }
    require(twinmeleon::logging::EventLevel("session_startup_policy")==twinmeleon::logging::Level::info,
        "Applied startup policy must remain visible without per-frame debug logging");
    require(twinmeleon::logging::EventLevel("session_apply_noop")==twinmeleon::logging::Level::info,
        "An unchanged Apply must be observable without enabling per-frame logs");
    for(const auto event:{"source_feature_released","source_feature_evaluated","source_feature_untracked","master_requested","lane_output_availability","lane_output_state","comparison_label_context"})
        require(twinmeleon::logging::EventLevel(event)==twinmeleon::logging::Level::info,
            "Source recovery transitions must be visible without per-frame logging");
    // Reproduce both directions with the real label projection: old output,
    // pending choice, applied choice, startup, and the first replacement frame.
    for(const unsigned target_slot:{0u,1u}) {
        ngx_source::DisplaySettings requested,completed;
        requested.pair=completed.pair=2-target_slot;
        requested.wipe=0.25F;completed.wipe=0.75F;
        const auto target_pair=ngx_source::ComparisonAfterSelection(requested.pair,1,1,target_slot);
        twinmeleon::ui::comparison_output_status starting{1u<<target_slot,0,0,1u<<target_slot,0};
        starting.player[target_slot]=starting.spectator[target_slot]=twinmeleon::ui::lane_output_state::starting;
        const std::array<std::string,2> captions{"A caption","B caption"};
        for(unsigned phase=0;phase<3;++phase) {
            if(phase)requested.pair=target_pair;
            const bool changing=phase!=2;
            const auto& projected=ngx_source::ComparisonLabelDisplay(requested,&completed,target_pair,changing);
            require(&projected==&requested && projected.wipe==0.25F,"An outgoing frame replaced the target label context");
            for(const bool audience:{false,true}) {
                const auto content=twinmeleon::ui::comparison_output_labels(captions,"Native",target_pair,starting,audience);
                require(content.captions[target_slot]==captions[target_slot] && content.captions[1-target_slot]=="Native" &&
                    content.preparing==(1u<<target_slot) && !content.unavailable,"A lane switch hid its startup label as Native");
            }
        }
        completed.pair=target_pair;
        require(&ngx_source::ComparisonLabelDisplay(requested,&completed,target_pair,false)==&completed,
            "A replacement frame did not restore completed-layout synchronization");
        require(&ngx_source::ComparisonLabelDisplay(requested,&completed,target_pair,true)==&requested,
            "Same-slot plugin replacement reused a prior plugin's presentation");
    }
    std::promise<void> delayed;
    auto work=delayed.get_future();
    require(!ngx_source::PollStartupWork(work),"An unfinished worker must not block the render thread");
    delayed.set_value();
    require(ngx_source::PollStartupWork(work),"A completed worker must be accepted without a delay");
    std::promise<void> known_failure;
    work=known_failure.get_future();known_failure.set_exception(std::make_exception_ptr(std::runtime_error("original host failure")));
    bool known_escaped=false;
    try {ngx_source::PollStartupWork(work);}catch(const std::runtime_error& error) {known_escaped=std::string(error.what())=="original host failure";}
    require(known_escaped,"A known failure must retain its original diagnostic");
    std::promise<void> unexpected_failure;
    work=unexpected_failure.get_future();unexpected_failure.set_exception(std::make_exception_ptr(std::logic_error("unexpected invariant failure")));
    bool unexpected_escaped=false;
    try {ngx_source::PollStartupWork(work);}catch(const std::logic_error& error) {unexpected_escaped=std::string(error.what())=="unexpected invariant failure";}
    require(unexpected_escaped,"An unexpected worker exception must escape with its original type and message");
    using ngx_host::LaneInputContract;
    const std::array<LaneInputContract,2> scenes{LaneInputContract::Effects(false),LaneInputContract::Effects(false)};
    ngx_source::StartupProgress progress;
    progress.Reset(2,scenes);progress.Observe(1);
    require(!progress.Ready(),"Loading a DLL does not prove readiness");
    progress.Completed(0,1);
    require(progress.LaneReady(0) && !progress.LaneReady(1) && !progress.Ready(),"Per-lane startup readiness must remain independent");
    progress.Completed(1,1);progress.Consumed(1);
    require(progress.Ready(),"A non-split scene requires only its observed public boundary");
    const std::array<LaneInputContract,2> combined{LaneInputContract::Combined(),LaneInputContract::Combined()};
    const auto& automatic=combined[0];
    require(!automatic.ImageInputObserved(6,0) && automatic.ImageInputObserved(7,0),
        "Present/FX notifications alone must not prove that an unknown producer has received image input");
    unsigned producing=automatic.ImageInputAfterReturn(0,ngx_host::present_stage,0);
    require(producing==0,"A notification without returned image work must not invent a producer");
    producing=automatic.ImageInputAfterReturn(producing,ngx_host::ngx_stage,64);
    require(producing==1 && !automatic.ImageInputObserved(6,producing) && automatic.ImageInputObserved(7,producing),
        "A known early producer must wait for its own missing NGX input");
    producing=automatic.ImageInputAfterReturn(producing,ngx_host::effects_stage,0);
    require(producing==1,"An empty later notification must preserve the actual early producer");
    producing=automatic.ImageInputAfterReturn(producing,ngx_host::effects_stage,2);
    require(producing==4 && automatic.ImageInputObserved(6,producing) && !automatic.ImageInputObserved(1,producing),
        "A real late output must replace the prior route and remain independent of missing NGX");
    require(LaneInputContract::Effects(true).ImageInputObserved(4,0) && LaneInputContract::Ngx().ImageInputObserved(1,0),
        "Single-route input status must use only that route");
    twinmeleon::ui::lane_output_facts image_facts;
    image_facts.selected=true;image_facts.image=true;
    require(twinmeleon::ui::classify_lane_output(image_facts)==twinmeleon::ui::lane_output_state::ready,
        "An actual late image must remain ready even before route evidence is sampled");
    image_facts.image=false;image_facts.image_input_observed=automatic.ImageInputObserved(6,producing);
    require(twinmeleon::ui::classify_lane_output(image_facts)==twinmeleon::ui::lane_output_state::no_image,
        "An observed producer input without returned image must remain distinguishable from missing input");
    producing=0;image_facts.image_input_observed=automatic.ImageInputObserved(6,producing);
    require(twinmeleon::ui::classify_lane_output(image_facts)==twinmeleon::ui::lane_output_state::waiting_input,
        "A new lane must not inherit the prior producer's route evidence");
    progress.Reset(1,combined);
    require(!progress.Accept(2),"A split FX bootstrap must follow Present");
    require(progress.Accept(1),"The native Present must be allowed to bootstrap");
    progress.Completed(0,1);progress.Consumed(1);
    require(!progress.Ready() && progress.Accept(2) && progress.Accept(0) && !progress.Accept(1),"A paused Present must accept independent NGX input without accepting another Present");
    progress.Completed(0,2);progress.Consumed(2);
    require(progress.Ready(),"ReShade-only startup cannot require a nonexistent game NGX call");
    progress.Observe(0);
    require(!progress.Ready() && progress.Accept(0),"A newly observed real NGX boundary needs its own preparation");
    progress.Completed(0,0);progress.Consumed(0);
    require(progress.Ready(),"Actual mixed public stages can share the same startup state");
    const std::array<LaneInputContract,2> mixed{LaneInputContract::Ngx(),LaneInputContract::Effects(true)};
    require(mixed[0].UsesReturnedOutput(0,0) && !mixed[1].UsesReturnedOutput(2,0) && mixed[1].UsesReturnedOutput(2,2),"A valid explicit NGX return must not require ReShade write observation, while scene returns still require observed writes");
    require(!LaneInputContract::Combined().UsesReturnedOutput(0,0),"An automatic scene lane's unused early output must remain native passthrough");
    require(ngx_host::Consumers(mixed,2,0)==1 && ngx_host::Consumers(mixed,2,1)==0 && ngx_host::Consumers(mixed,2,2)==2,"Explicit early and late lanes must consume only their own boundaries");
    const std::array<LaneInputContract,2> reversed{mixed[1],mixed[0]};
    require(ngx_host::Consumers(reversed,2,0)==2 && ngx_host::Consumers(reversed,2,2)==1,"Input contracts must not depend on the A/B slot order");
    progress.Reset(2,mixed);progress.Observe(0);progress.Observe(2);progress.Completed(0,0);progress.Consumed(0);
    require(progress.LaneReady(0) && !progress.LaneReady(1),"An NGX lane must not require another lane's scene stage to become ready");
    require(progress.BootstrapMask(3)==2 && progress.BootstrapMask(1)==0,"A ready lane must accept current input independently while another lane remains in bootstrap");
    progress.Completed(1,2);progress.Consumed(2);
    require(progress.Ready(),"Explicit early/late startup must not wait for an unused Present stage");
    const std::array<LaneInputContract,2> ngx_and_scene{LaneInputContract::Ngx(),LaneInputContract::Combined()};
    progress.Reset(2,ngx_and_scene);progress.Completed(1,1);progress.Consumed(1);
    require(progress.Accept(0) && ngx_host::Consumers(ngx_and_scene,2,0,progress.awaiting_effects)==3,"A paused scene lane must still consume real NGX input alongside its peer");
    progress.Observe(0);progress.Completed(0,0);progress.ConsumedLane(0,0);
    progress.Completed(1,0);progress.ConsumedLane(1,0);
    require(progress.awaiting_effects==2 && ngx_host::Consumers(ngx_and_scene,2,2,progress.awaiting_effects)==2 &&
        ngx_host::Consumers(ngx_and_scene,2,1,progress.awaiting_effects)==0,"Interleaved NGX must preserve the outstanding FX continuation");
    progress.Completed(1,2);progress.Consumed(2);
    require(progress.Ready() && !progress.awaiting_effects,"The matching FX must finish after the interleaved NGX input");
    progress.Reset(2,ngx_and_scene);progress.Completed(0,0);progress.Observe(0,1);
    require(progress.LaneReady(0) && progress.required[1]==6,"Observed stages must update only actual lane consumers, including while another lane is busy");
    progress.Completed(1,1);progress.ConsumedLane(1,1);
    require(progress.awaiting_effects==2 && progress.LaneReady(0),"A lane's Present continuation must not pause its peer");
    progress.Completed(1,2);progress.ConsumedLane(1,2);
    require(progress.Ready(),"Acknowledging a lane's FX must complete only that lane's split scene");
    progress.Reset(2,combined);progress.Observe(0,3);
    progress.Completed(0,0);progress.ConsumedLane(0,0);
    progress.Completed(1,0);progress.ConsumedLane(1,0);
    require(progress.CaptureMask(0,3)==0,"Completed NGX bootstraps must leave both lanes available for their missing Present/FX stages");
    require(progress.CaptureMask(1,3)==3,"Both missing Present stages must remain eligible after NGX preparation");
    progress.Completed(0,1);progress.ConsumedLane(0,1);
    progress.Completed(0,2);progress.ConsumedLane(0,2);
    require(progress.LaneReady(0) && !progress.LaneReady(1),"The starvation case must retain independent per-lane readiness");
    require(progress.CaptureMask(0,3)==1,"A ready A must continue NGX while B waits for its missing scene stages");
    require(progress.CaptureMask(1,3)==3 && progress.CaptureMask(1,2)==2,"Capture selection must preserve each caller's actual available-lane mask");
    progress.Completed(1,1);progress.ConsumedLane(1,1);
    require(progress.CaptureMask(0,1)==1 && progress.CaptureMask(2,2)==2,"B's real FX continuation must not block normal A processing");
    progress.Completed(1,2);progress.ConsumedLane(1,2);
    require(progress.Ready() && progress.CaptureMask(0,3)==3,"Fully prepared lanes must resume normal per-frame NGX processing");
    progress.ResetLane(1,combined[1]);progress.Observe(0,2);
    require(progress.CaptureMask(0,3)==3,"Reloading B must make its real NGX bootstrap eligible without resetting A");
    ngx_host::ValidateLaneSequence(3,3,0,0);
    ngx_host::ValidateLaneSequence(8,8,3,3);
    const auto rejected=[](unsigned sequence,unsigned submitted,unsigned predecessor,unsigned previous) {
        try{ngx_host::ValidateLaneSequence(sequence,submitted,predecessor,previous);}catch(const std::runtime_error&){return true;}return false;
    };
    require(rejected(8,8,8,8) && rejected(9,9,7,8) && rejected(9,10,8,8),"Per-lane sequence gaps must not weaken duplicate, predecessor or submitted-input checks");
    progress.Reset(2,mixed);progress.Completed(0,0);progress.Completed(1,2);
    progress.ResetLane(1,{0,false});
    require(progress.Ready() && progress.LaneReady(0) && !progress.LaneReady(1),"Unloading B must retain A's readiness and ignore the inactive slot");
    progress.ResetLane(1,mixed[1]);
    require(progress.LaneReady(0) && !progress.Ready() && progress.BootstrapMask(3)==2,"Reloading B must preserve A and bootstrap only B");
    progress.Reset(0,scenes);
    require(!progress.Ready(),"An unloaded lane cannot become green");
    require(std::abs(ngx_source::StartupOpacity(0)-1)<0.0001F && std::abs(ngx_source::StartupOpacity(0.5))<0.0001F && std::abs(ngx_source::StartupOpacity(1)-1)<0.0001F,"Startup green opacity must complete a smooth 1 Hz cycle");
    require(std::abs(ngx_source::StartupOpacity(0.25)-0.5F)<0.0001F && std::abs(ngx_source::StartupOpacity(0.75)-0.5F)<0.0001F,"Startup opacity must fade rather than blink on/off");
}
