#pragma once
#include "startup_progress.hpp"
#include <future>
#include <chrono>
#include <functional>

namespace ngx_source {
// The render thread owns capture and writeback. This worker owns only resource
// construction/process lifecycle, so it never touches a live game framebuffer,
// a D3D11 immediate context, or the source's command-list state tracker.
struct HostStartup {
    std::future<void> work;
    std::array<std::future<void>,2> imports;
    std::array<std::future<void>,2> lane_work;
    std::unique_ptr<Session> constructed;
    StartupProgress progress;
    std::atomic<bool> activated=false;
    bool retiring=false;
    std::array<std::optional<Session::Shapes>,3> rebuild_shapes;
    unsigned rebuild_mask=0;
    unsigned bank_work_stage=3;
    UINT64 first_present=0,last_present=0,maximum_present_gap=0;
    unsigned preparing_presents=0;
    bool Busy() const { return work.valid(); }
    bool LaneBusy(unsigned lane) const {return lane_work[lane].valid();}
    bool LaneReady(unsigned lane) const {return progress.LaneReady(lane) && !LaneBusy(lane);}
    bool Rebuilding() const {return std::any_of(rebuild_shapes.begin(),rebuild_shapes.end(),[](const auto& shapes){return shapes.has_value();});}
    bool PollLanes() {
        bool done=true;
        for(unsigned i=0;i<lane_work.size();++i)if(lane_work[i].valid()) {
            try {
                if(PollStartupWork(lane_work[i])) {
                    if(retire_lane_ui)retire_lane_ui(i);
                    if(session)session->lifecycle_busy[i]=false;
                }
                else done=false;
            } catch(const HostFailure& error){
                if(!session || error.lane!=i)throw;
                session->lifecycle_busy[i]=false;session->FailLane(i,error.what());
            }
        }
        return done;
    }
    bool Poll() {
        PollLanes();
        if(!work.valid())return true;
        if(!PollStartupWork(work))return false; // Preserve the original worker exception.
        bank_work_stage=3;
        if(constructed)session=std::move(constructed);
        if(retiring){retiring=false;++transport_generation;Reset();}
        return true;
    }
    void Join() { for(auto& pending:lane_work)if(pending.valid())pending.wait();PollLanes();if(work.valid())work.wait();Poll();for(auto& pending:imports)if(pending.valid()){pending.wait();pending.get();} }
    bool Preparing() const { return asynchronous_startup && !activated; }
    void Reset() { progress.Reset(lane_count,input_contracts);activated=false;first_present=last_present=maximum_present_gap=0;preparing_presents=0;rebuild_shapes={};rebuild_mask=0; }
    bool RefreshShapes(const continuation::Segment& segment,unsigned stage) {
        const bool shape_changed=session->ShapeChanged(segment,stage);
        // A deferred request can become obsolete while its prior packet drains.
        // Returning to the current bank cancels it instead of installing stale shapes.
        if(!shape_changed && rebuild_shapes[stage]) {
            rebuild_shapes[stage].reset();rebuild_mask=0;
            for(unsigned changed_stage=0;changed_stage<rebuild_shapes.size();++changed_stage)if(rebuild_shapes[changed_stage])
                for(unsigned lane=0;lane<lane_count;++lane)if(input_contracts[lane].Consumes(changed_stage) && !session->failure_reported[lane])rebuild_mask|=1u<<lane;
        }
        if(shape_changed) {
            if(!rebuild_shapes[stage]){
                const auto shapes=Session::Describe(segment);const auto& bank=session->banks.at(stage);
                std::string fields=",\"input_stage\":"+std::to_string(stage)+",\"shapes\":[";
                for(unsigned i=0;i<4;++i){const auto& before=i<3?bank.original_inputs[i]:bank.output;const auto& after=shapes[i];
                    if(i)fields+=',';fields+="{\"slot\":"+std::to_string(i)+",\"before\":["+std::to_string(before.Width)+','+std::to_string(before.Height)+','+std::to_string(before.Format)+"],\"after\":["+std::to_string(after.Width)+','+std::to_string(after.Height)+','+std::to_string(after.Format)+"]}";}
                continuation::report("source_shape_change",fields+']');
            }
            rebuild_shapes[stage]=Session::Describe(segment);
            for(unsigned lane=0;lane<lane_count;++lane)if(input_contracts[lane].Consumes(stage) && !session->failure_reported[lane])rebuild_mask|=1u<<lane;
        }
        if(!Rebuilding())return true;
        for(unsigned lane=0;lane<lane_count;++lane)if((rebuild_mask&(1u<<lane)) && (LaneBusy(lane) || session->lanes[lane].pending))
            return !rebuild_shapes[stage].has_value();
        const auto rebound=rebuild_mask;
        // The previous packet has completed. Publish fresh bank generations;
        // the existing host opens them on its next real input, without another
        // bootstrap, module load, feature creation or history reset.
        for(unsigned changed=0;changed<rebuild_shapes.size();++changed)if(rebuild_shapes[changed]) {
            session->RebindBank(changed,*rebuild_shapes[changed]);
            continuation::report("host_resources_rebound",",\"input_stage\":"+std::to_string(changed)+",\"consumers\":"+std::to_string(rebound)+",\"host_processes_preserved\":true");
        }
        rebuild_shapes={};rebuild_mask=0;
        return true;
    }
    void Presented() {
        if(!asynchronous_startup || activated || !progress.lanes)return;
        const auto now=GetTickCount64();
        if(last_present)maximum_present_gap=std::max(maximum_present_gap,now-last_present);
        else first_present=now;
        last_present=now;++preparing_presents;
    }
    void Create(ID3D12CommandQueue* queue,const continuation::Segment& segment,unsigned stage,continuation::Execute submit) {
        const auto shapes=Session::Describe(segment);
        const auto first=static_cast<unsigned>(segment.evaluation);
        ComPtr<ID3D12CommandQueue> owned=queue;
        Reset();progress.Observe(stage);
        continuation::report("host_prepare_started",",\"generation\":"+std::to_string(transport_generation)+",\"input_stage\":"+std::to_string(stage)+",\"native_pipeline_continues\":true");
        work=std::async(std::launch::async,[this,owned,shapes,stage,first,submit] {
            constructed=std::make_unique<Session>(owned.Get(),shapes,stage,first,submit);
            constructed->Start();
            continuation::report("host_resources_prepared",",\"generation\":"+std::to_string(constructed->shared->generation));
        });
    }
    void Bank(const Session::Shapes& shapes,unsigned stage) {
        bank_work_stage=stage;
        work=std::async(std::launch::async,[shapes,stage] {session->PrepareBank(shapes,stage);});
    }
    void Import(unsigned lane) {
        imports[lane]=std::async(std::launch::async,[lane] {
            const auto begin=GetTickCount64();
            session->ImportOutput(lane);
            continuation::report("host_prepare_import",",\"generation\":"+std::to_string(session->shared->generation)+",\"lane\":"+std::to_string(lane)+",\"input_stage\":"+std::to_string(session->lanes[lane].packet.input_stage)+",\"elapsed_ms\":"+std::to_string(GetTickCount64()-begin));
        });
    }
    void RetireLane(unsigned index) {
        session->CompleteReturn();
        // Hide the lane immediately, but preserve its shared UI publication
        // until the worker has closed its host. PollLanes then clears the UI;
        // resetting it here invalidates a consumption event still in flight.
        session->lifecycle_busy[index]=true;activated=false;
        session->layout_stages.ResetLane(index);
        progress.ResetLane(index,{0,false});
        auto importing=std::move(imports[index]);const auto first=session->completed+1;
        lane_work[index]=std::async(std::launch::async,[index,first,importing=std::move(importing)]() mutable {
            if(importing.valid()){importing.wait();importing.get();}
            auto& source=*session;auto& lane=source.lanes[index];
            if(lane.pending && !source.shared->failed && !source.shared->lanes[index].failed)source.DiscardLane(index,true);
            if(lane.closing)SetEvent(lane.closing);
            if(stop_managed_lane)stop_managed_lane(source,index);
            source.ResetLane(index,false,first);
        });
    }
    void StartLane(unsigned index,std::function<void(Session&,unsigned)> start) {
        session->CompleteReturn();
        session->lifecycle_busy[index]=true;activated=false;
        session->layout_stages.ResetLane(index);
        progress.lanes=lane_count;progress.ResetLane(index,input_contracts[index]);
        const auto first=session->completed+1;
        lane_work[index]=std::async(std::launch::async,[index,first,start=std::move(start)] {
            auto& source=*session;
            try {source.ResetLane(index,true,first);start(source,index);}
            catch(const std::runtime_error& error){
                if(FAILED(source.device->GetDeviceRemovedReason()))throw;
                throw HostFailure(index,error.what());
            }
        });
    }
    void Retire(bool destroy=true) {
        auto old=std::move(session);
        // A failed construction can still own a successfully launched lane.
        if(!old)old=std::move(constructed);
        if(!old){if(destroy)++transport_generation;Reset();return;}
        retiring=destroy;activated=false;
        work=std::async(std::launch::async,[this,old=std::move(old),destroy]() mutable {
            twmn_gpu_shutdown::Window diagnostic_window;
            old->ShutdownCheckpoint("before_pending_output_discard");
            // Finish the in-flight bootstrap without writing it into the game.
            // A Present continuation can then close before requesting another FX.
            if(!old->shared->failed)old->DiscardPrepared(true);
            old->DrainAudience();
            old->ShutdownCheckpoint("before_helpers_close");
            for(unsigned i=0;i<old->shared->lane_count;++i)SetEvent(old->lanes[i].closing);
            if(stop_managed)stop_managed(*old);
            old->ShutdownCheckpoint("after_helpers_close");
            // WM_CLOSE stops helpers but leaves the shared input/UI owner alive
            // until ReShade's runtime teardown detaches the window and views.
            if(destroy){old->ShutdownCheckpoint("before_session_resources_release");old.reset();twmn_gpu_shutdown::Checkpoint("source_session","after_session_resources_release",nullptr);}
            else constructed=std::move(old);
        });
    }
    void CompleteBootstrap() {
        auto& source=*session;
        for(unsigned i=0;i<source.shared->lane_count;++i) {
            if(LaneBusy(i) || source.shared->lanes[i].failed)continue;
            try {
            auto& lane=source.lanes[i];if(!lane.pending || !lane.bootstrap)continue;
            if(imports[i].valid()) {if(!PollStartupWork(imports[i]))continue;}
            if(!source.PollOutput(i,false))continue;
            if(!lane.banks[lane.packet.input_stage].returned || !lane.host_done){Import(i);continue;}
            if(!source.ReceiveOutput(i,false))continue;
            const auto stage=lane.packet.input_stage;const auto sequence=lane.packet.sequence;
            if(!source.DiscardLane(i,false))continue;
            progress.Completed(i,stage);progress.ConsumedLane(i,stage);
            continuation::report("host_lane_prepared",",\"generation\":"+std::to_string(source.shared->generation)+",\"lane\":"+std::to_string(i)+",\"slot\":"+std::to_string(lane_slots[i])+",\"input_stage\":"+std::to_string(stage)+",\"transport_sequence\":"+std::to_string(sequence)+",\"source_sequence\":"+std::to_string(lane.packet.source_sequence));
            if(progress.LaneReady(i))continuation::report("host_lane_activated",",\"generation\":"+std::to_string(source.shared->generation)+",\"lane\":"+std::to_string(i)+",\"slot\":"+std::to_string(lane_slots[i])+",\"bootstrap_output_discarded\":true,\"latest_input\":true");
            } catch(const HostFailure& error){if(error.lane!=i)throw;source.FailLane(i,error.what());}
        }
    }

};
inline HostStartup startup;

inline bool AcceptInput(ID3D12CommandQueue* queue,const continuation::Segment& segment,unsigned stage,continuation::Execute submit) {
    observed_input_stages|=1u<<stage;
    if(!asynchronous_startup) {
        if(!(session?session->ConsumersFor(stage):Consumers(input_contracts,lane_count,stage)))return false;
        if(!session)session=std::make_unique<Session>(queue,segment,submit);
        else if(session->ShapeChanged(segment,stage))session->RebindBank(stage,Session::Describe(segment));
        return true;
    }
    const bool worker_ready=startup.Poll();
    if(session)startup.CompleteBootstrap();
    if(!session) {
        if(worker_ready && Consumers(input_contracts,lane_count,stage))startup.Create(queue,segment,stage,submit);
        return false;
    }
    if(!worker_ready) {
        if(startup.bank_work_stage==stage || startup.rebuild_shapes[stage] || session->ShapeChanged(segment,stage))return false;
    } else if(!startup.RefreshShapes(segment,stage))return false;
    for(unsigned i=0;i<lane_count;++i)if(!startup.LaneBusy(i) && session->shared->lanes[i].failed && !session->failure_reported[i])session->FailLane(i,session->shared->lanes[i].error);
    const auto consumers=session->ConsumersFor(stage);
    if(!consumers)return false;
    startup.progress.Observe(stage,consumers);
    if(!session->banks[stage].initialized) {
        if(worker_ready)startup.Bank(Session::Describe(segment),stage);
        return false;
    }
    session->capture_consumers=session->bootstrap_consumers=0;
    for(unsigned i=0;i<lane_count;++i)if((consumers&(1u<<i)) && !session->lanes[i].pending) {
        session->capture_consumers|=1u<<i;
    }
    session->capture_consumers=startup.progress.CaptureMask(stage,session->capture_consumers);
    session->bootstrap_consumers=startup.progress.BootstrapMask(session->capture_consumers);
    if(startup.progress.Ready() && !startup.activated) {
        startup.activated=true;
        continuation::report("host_prepare_activated",",\"generation\":"+std::to_string(session->shared->generation)+",\"source_sequence\":"+std::to_string(segment.evaluation)+",\"bootstrap_output_discarded\":true,\"latest_input\":true");
        continuation::report("host_prepare_presents",",\"generation\":"+std::to_string(session->shared->generation)+",\"count\":"+std::to_string(startup.preparing_presents)+",\"elapsed_ms\":"+std::to_string(startup.last_present-startup.first_present)+",\"maximum_gap_ms\":"+std::to_string(startup.maximum_present_gap));
    }
    return session->capture_consumers!=0;
}
}
