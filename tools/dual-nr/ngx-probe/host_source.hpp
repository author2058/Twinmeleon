#pragma once
#include "../../../src/discovery/d3d12_downstream_replay.hpp"
#include "creation_parameters.hpp"
#include "host_contract.hpp"
#include "source_fg_observation.hpp"
#include "resource_transport.hpp"
#include "lane_transport.hpp"
#include <memory>
#include <map>
#include <functional>
#include "pair_display.hpp"
#include "audience_pair.hpp"
#include "post_effects_audience.hpp"
#include "audience_fg_ngx.hpp"
#include "audience_fg_inputs.hpp"
#include "../../../src/diagnostics/dual_nr_cost_probe.hpp"

namespace ngx_source {
using namespace ngx_host;
inline constexpr ngx_cost::Metric StageCost(unsigned stage,ngx_cost::Metric ngx,ngx_cost::Metric present,ngx_cost::Metric fx) noexcept {
    if(stage==ngx_stage)return ngx;
    return stage==present_stage?present:fx;
}
inline bool enabled=false,replace_evaluation=false;
inline bool late_input=false;
inline bool staged_transport=false;
inline std::array<LaneInputContract,2> input_contracts{};
inline bool asynchronous_startup=false;
// Latched at the real publication boundary, never at extra FG presentations.
inline unsigned observed_input_stages=0,last_input_stages=0;
inline void (*report_lane_failure)(unsigned,const std::string&)=nullptr;
// Driver runtime used by the simulated game caller. The observed outer entry may
// belong to a game proxy; do not load that proxy into another plugin package.
inline std::string source_api_runtime;
inline unsigned source_api=12;
inline D3D12_RESOURCE_DESC (*presentation_description)(ID3D12CommandQueue*)=nullptr;
inline auto& lifecycle_mutex=continuation::submission_mutex;
inline std::atomic<unsigned> returned_evaluation{};
inline FrameParameters PrepareFrame(ngx_abi::Feature feature,unsigned long long id,const ngx_parameters::Snapshot& creation,const ngx_parameters::Snapshot& evaluation,std::span<ID3D12Resource* const> primary,std::span<ID3D12Resource* const> observed,ngx_abi::Parameters* params) {
    // Creation was classified once at the feature boundary.
    const auto bindings=ngx_parameters::CollectResources(creation,evaluation,primary,observed,&continuation::FindResourceByAddress);
    FrameParameters result; result.frame.feature=feature; result.frame.feature_id=id; result.frame.source_api_runtime=source_api_runtime;
    result.frame.creation=ngx_parameters::Prepare(creation,bindings,"creation"); result.frame.evaluation=ngx_parameters::Prepare(evaluation,bindings,"evaluation");
    for(size_t j=primary.size();j<bindings.size();++j)result.resources.emplace_back(bindings[j]);
    NgxCheck(params->Get("Width",&result.width),"NGX source active width"); NgxCheck(params->Get("Height",&result.height),"NGX source active height"); return result;
}
inline std::map<unsigned long long,FrameParameters> frames;
inline UINT64 deadline=0;
inline unsigned lane_count=1;
inline std::array<unsigned,2> lane_slots{0,1};
inline bool native_ui=false;
inline bool audience_enabled=false;
inline unsigned target_frames=30;
inline bool exercise_display=false;
inline std::wstring ready_file;
struct Session;
inline void(*start_managed)(Session&)=nullptr;
inline void(*stop_managed)(Session&)=nullptr;
inline void(*start_managed_lane)(Session&,unsigned)=nullptr;
inline void(*stop_managed_lane)(Session&,unsigned)=nullptr;
inline std::function<void(Session&,unsigned)>(*managed_lane_starter)(unsigned)=nullptr;
inline void (*retire_lane_ui)(unsigned)=nullptr;
struct Session {
    Shared* shared=nullptr; HANDLE mapping=nullptr,failed_event=nullptr,gpu_event=nullptr;
    std::array<LaneTransport,2> lanes;
    std::array<std::atomic<bool>,2> lifecycle_busy{};
    std::array<bool,2> failure_reported{};
    std::vector<HANDLE> shared_handles;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12Resource> native_output;
    ComPtr<ID3D12Resource> composition_output;
    struct Result {unsigned writes=0,sequence=0;unsigned long long source_sequence=0;};
    struct Bank {
        std::array<D3D12_RESOURCE_DESC,3> original_inputs{};
        D3D12_RESOURCE_DESC output{};
        std::array<ComPtr<ID3D12Resource>,2> returns;
        std::array<Result,2> results;
        ComPtr<ID3D12Resource> native_output,composition_output;
        bool initialized=false,captured=false,cost_shape_reported=false;
    };
    std::array<Bank,3> banks;
    unsigned active_bank=0;
    AudiencePair audience;
    PostEffectsAudience post_effects_audience;
    unsigned audience_late_processed=0;
    twmn_audience_fg::InputFrame audience_fg_input;
    twinmeleon::lane_frame_availability frame_outputs;
    void DrainAudience() {
        CompleteReturn();
        const auto& output=post_effects_audience;
        if(output.ready && output.serial)WaitFence(output.ready.Get(),output.serial,gpu_event,shared->deadline);
    }
    ngx_pixels::Probe pixels;
    std::array<ComPtr<ID3D12Resource>,2> normalized;
    std::array<Kernel,2> normalize;
    Kernel seed;
    D3D12_RESOURCE_DESC published_shape{};
    std::optional<FrameParameters> pending;
    ComPtr<ID3D12Fence> ready,consumed;
    twinmeleon::d3d12_boundary_compositor compositor;
    ComPtr<ID3D12CommandAllocator> allocator; ComPtr<ID3D12GraphicsCommandList> commands;
    unsigned completed=0;
    unsigned pending_return=0,pending_return_stage=0;
    std::optional<FrameParameters> return_parameters;
    bool has_completed=false;
    void ShutdownCheckpoint(const char* phase) {
        twmn_gpu_shutdown::Checkpoint("source_session",phase,device.Get(),
            {{"ready",ready.Get(),completed},{"consumed",consumed.Get(),completed},
             {"lane_a_ready",lanes[0].ready.Get(),lanes[0].packet.sequence},{"lane_a_done",lanes[0].host_done.Get(),lanes[0].packet.sequence},{"lane_a_consumed",lanes[0].consumed.Get(),lanes[0].packet.sequence},
             {"lane_b_ready",lanes[1].ready.Get(),lanes[1].packet.sequence},{"lane_b_done",lanes[1].host_done.Get(),lanes[1].packet.sequence},{"lane_b_consumed",lanes[1].consumed.Get(),lanes[1].packet.sequence},
             {"audience_ready",post_effects_audience.ready.Get(),post_effects_audience.serial}},
            {{"native_output",native_output.Get()},{"composition_output",composition_output.Get()},
             {"lane_a_return",banks[active_bank].returns[0].Get()},{"lane_b_return",banks[active_bank].returns[1].Get()}});
    }
    bool synchronized=false;
    bool independent_scene_ready=false;
    std::array<unsigned,2> synchronized_stages{};
    std::array<unsigned,2> image_input_stages{};
    void ObserveReturnedOutput(unsigned lane,unsigned stage,unsigned writes) {
        image_input_stages[lane]=shared->lanes[lane].input.ImageInputAfterReturn(image_input_stages[lane],stage,writes);
    }
    ComparisonOutputStages layout_stages;
    struct DeferredPresent {
        unsigned long long frame=0;
        unsigned sequence=0;
        ID3D12Resource* target=nullptr;
    } deferred_present;
    void BeginScene() {
        layout_stages.BeginScene();
        deferred_present={};
    }
    const Result* ContinuedPresent(unsigned lane,unsigned sequence) const {
        const auto& bank=banks[present_stage];
        const auto& result=bank.results[lane];
        return sequence && result.sequence==sequence && result.writes && bank.returns[lane]?&result:nullptr;
    }
    DisplaySettings completed_display;
    // The next late scene continues the early output consumed by the game.
    bool early_display_pending=false;
    DisplaySettings early_display;
    unsigned early_display_sequence=0;
    unsigned capture_consumers=0,bootstrap_consumers=0;
    continuation::Execute execute;
    ComPtr<ID3D12CommandQueue> source_queue,pending_return_queue;
    ComPtr<ID3D12QueryHeap> cost_queries;
    ComPtr<ID3D12Resource> cost_readback;
    UINT64 cost_frequency=0;
    UINT64 cost_calibrated_gpu=0,cost_calibrated_cpu=0;
    bool cost_timeline=false;
    twinmeleon::frame_timeline::Context cost_context;
    void BeginGpuCost(ID3D12CommandQueue* queue) {
        if(!ngx_cost::Enabled())return;
        if(!cost_queries) {
            D3D12_QUERY_HEAP_DESC query{};query.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP;query.Count=2;
            Check(device->CreateQueryHeap(&query,IID_PPV_ARGS(&cost_queries)),"Cost timestamp heap");
            D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=16;desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&cost_readback)),"Cost timestamp readback");
            Check(queue->GetTimestampFrequency(&cost_frequency),"Cost timestamp frequency");
        }
        cost_timeline=twinmeleon::frame_timeline::Active();
        if(cost_timeline){Check(queue->GetClockCalibration(&cost_calibrated_gpu,&cost_calibrated_cpu),"Timeline source clock calibration");cost_context=twinmeleon::frame_timeline::context;}
        commands->EndQuery(cost_queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0);
    }
    void EndGpuCost() {
        if(!cost_queries)return;
        commands->EndQuery(cost_queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,1);
        commands->ResolveQueryData(cost_queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,2,cost_readback.Get(),0);
    }
    void ReadGpuCost(unsigned stage) {
        if(!cost_queries)return;
        // Sixteen bytes of timing metadata, never a framebuffer readback.
        UINT64* ticks=nullptr;const D3D12_RANGE range{0,16};
        Check(cost_readback->Map(0,&range,reinterpret_cast<void**>(&ticks)),"Cost timestamp Map");
        const auto start=ticks[0],end=ticks[1],elapsed=end-start;const D3D12_RANGE empty{};cost_readback->Unmap(0,&empty);
        ngx_cost::Add(StageCost(stage,ngx_cost::compose_gpu_ngx,ngx_cost::compose_gpu_present,ngx_cost::compose_gpu_fx),
            static_cast<unsigned long long>(elapsed*1000000000.0/cost_frequency));
        if(cost_timeline){const auto frequency=twinmeleon::frame_timeline::Frequency();const auto convert=[&](UINT64 tick){return static_cast<double>(cost_calibrated_cpu)+(static_cast<double>(tick)-cost_calibrated_gpu)*frequency/cost_frequency;};twinmeleon::frame_timeline::Gpu("source_return",convert(start),convert(end),reinterpret_cast<uint64_t>(source_queue.Get()),cost_context);}
    }
    void CompleteReturn() {
        if(!pending_return)return;
        // GPU ordering already protects the game's same-frame continuation.
        // Wait here only before reusing transport storage, rebinding or teardown.
        // The active session's render owner calls this; retirement owns an old
        // session exclusively. Lane workers must not drain the shared session.
        {ngx_cost::Scope wait_cost(StageCost(pending_return_stage,ngx_cost::return_wait_ngx,ngx_cost::return_wait_present,ngx_cost::return_wait_fx));WaitFence(consumed.Get(),pending_return,gpu_event,shared->deadline);}
        ReadGpuCost(pending_return_stage);
        pixels.Complete();
        return_parameters.reset();
        pending_return=0;
        pending_return_queue.Reset();
    }
    using Shapes=std::array<D3D12_RESOURCE_DESC,4>;
    static Shapes Describe(const continuation::Segment& segment) {
        Shapes result{};for(unsigned i=0;i<result.size();++i)if(segment.inputs[i])result[i]=segment.inputs[i]->GetDesc();return result;
    }
    Session(ID3D12CommandQueue* queue,const Shapes& shapes,unsigned stage,unsigned first,continuation::Execute submit):execute(submit),source_queue(queue) {
        if(!execute) throw std::runtime_error("NGX source submission entry is missing");
        Check(queue->GetDevice(IID_PPV_ARGS(&device)),"NGX source device");
        const auto pid=GetCurrentProcessId();
        mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),Name(pid,L"metadata").c_str());
        if(!mapping || GetLastError()==ERROR_ALREADY_EXISTS) throw std::runtime_error("NGX source metadata create failed");
        shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
        if(!shared) throw std::runtime_error("NGX source metadata map failed");
        new(shared) Shared{}; shared->producer_pid=pid; shared->adapter=device->GetAdapterLuid(); shared->deadline=deadline; shared->lane_count=lane_count;
        shared->staged_transport=staged_transport;shared->source_api=source_api;
        if(presentation_description)shared->presentation=presentation_description(queue);
        shared->first_sequence=(staged_transport || asynchronous_startup)?1:first; shared->generation=transport_generation; completed=shared->first_sequence-1;
        shared->native_ui=native_ui; shared->ui.target_frames=target_frames;
        for(unsigned i=0;i<lane_count;++i) {
            shared->lanes[i].input=input_contracts[i];
            shared->lanes[i].first_sequence=completed+1;
            shared->lanes[i].predecessor=shared->lanes[i].submitted=completed;
        }
        failed_event=Event(pid,L"failed",true,true);
        for(unsigned i=0;i<lane_count;++i)lanes[i].Initialize(device.Get(),*shared,i);
        gpu_event=CreateEventW(nullptr,FALSE,FALSE,nullptr); if(!gpu_event) throw std::runtime_error("NGX source GPU event create failed");
        Check(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&ready)),"NGX source ready fence"); Check(device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&consumed)),"NGX source consumed fence");
        shared_handles.push_back(Share(device.Get(),ready.Get(),pid,L"ready-fence")); shared_handles.push_back(Share(device.Get(),consumed.Get(),pid,L"consumed-fence"));
        BindBank(shapes,stage);
        shared->ui.options={static_cast<unsigned>(shared->output.Width),shared->output.Height};
        Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"NGX source copy allocator"); Check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&commands)),"NGX source copy list");
        Check(commands->Close(),"NGX source initial return list close");
        if(staged_transport){for(auto& kernel:normalize)kernel.Init(device.Get(),color_copy_shader);seed.Init(device.Get(),color_copy_shader);}
        continuation::report("bridge_created",",\"pid\":"+std::to_string(pid)+",\"protocol\":"+std::to_string(protocol)+",\"lane_count\":"+std::to_string(lane_count)+",\"scene_count\":1");
    }
    Session(ID3D12CommandQueue* queue,const continuation::Segment& segment,continuation::Execute submit=continuation::original_execute)
        :Session(queue,Describe(segment),frames.at(segment.evaluation).input_stage,static_cast<unsigned>(segment.evaluation),submit) { Start(); }
    void Start() {
        const auto pid=shared->producer_pid;
        if(start_managed) start_managed(*this);
        else if(replace_evaluation) {
            const auto marker=CreateFileW(ready_file.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(marker==INVALID_HANDLE_VALUE) throw std::runtime_error("NGX source ready marker create failed");
            const auto text=std::to_string(pid); DWORD written=0; const bool success=WriteFile(marker,text.data(),static_cast<DWORD>(text.size()),&written,nullptr)!=FALSE; CloseHandle(marker);
            if(!success || written!=text.size()) throw std::runtime_error("NGX source ready marker write failed");
        }
    }
    void ResetLane(unsigned index,bool start,unsigned first) {
        auto& lane=lanes[index];const auto epoch=shared->lanes[index].epoch+1;
        lane.~LaneTransport();new(&lane)LaneTransport{};
        shared->lanes[index]=LaneOutput{};shared->lanes[index].epoch=epoch;
        shared->lanes[index].input=input_contracts[index];shared->lanes[index].first_sequence=first;
        shared->lanes[index].submitted=shared->lanes[index].predecessor=first-1;
        synchronized_stages[index]=image_input_stages[index]=0;if(start)failure_reported[index]=false;
        for(auto& bank:banks){bank.returns[index].Reset();bank.results[index]={};}
        if(!start)return;
        lane.Initialize(device.Get(),*shared,index);
        for(unsigned stage=0;stage<banks.size();++stage)if(banks[stage].initialized && input_contracts[index].Consumes(stage)) {
            const auto& bank=banks[stage];lane.PrepareBank(device.Get(),{bank.original_inputs[0],bank.original_inputs[1],bank.original_inputs[2],bank.output},stage);
        }
    }
    ~Session() { if(shared) UnmapViewOfFile(shared); for(auto handle:shared_handles) if(handle) CloseHandle(handle); for(auto handle:{mapping,failed_event,gpu_event}) if(handle) CloseHandle(handle); }
    bool ShapeChanged(const continuation::Segment& segment,unsigned stage) const {
        const auto& bank=banks.at(stage);if(!bank.initialized)return false;
        if(!input_probe::SameShape(bank.output,segment.inputs[3]->GetDesc()))return true;
        for(unsigned i=0;i<3;++i) {
            const auto desc=segment.inputs[i]?segment.inputs[i]->GetDesc():D3D12_RESOURCE_DESC{};
            if(!input_probe::SameShape(bank.original_inputs[i],desc))return true;
        }
        return false;
    }
    void RebindBank(unsigned stage,const Shapes& shapes) {
        if(pending)throw std::logic_error("Cannot replace a bank with normal input in flight");
        CompleteReturn();
        auto& bank=banks.at(stage);
        for(unsigned lane=0;lane<lane_count;++lane)if(input_contracts[lane].Consumes(stage) && !shared->lanes[lane].failed)
            lanes[lane].RebindBank(device.Get(),shapes,stage);
        if(!input_probe::SameShape(bank.output,shapes[3])) {
            bank.native_output.Reset();bank.composition_output.Reset();
            if(active_bank==stage){native_output.Reset();composition_output.Reset();}
        }
        bank.original_inputs={shapes[0],shapes[1],shapes[2]};bank.output=shapes[3];
        bank.output.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
        bank.returns={};bank.results={};bank.captured=false;bank.cost_shape_reported=false;
    }
    void BindBank(const continuation::Segment& segment,unsigned stage) { BindBank(Describe(segment),stage); }
    void PrepareBank(const Shapes& shapes,unsigned stage) {
        auto& bank=banks.at(stage);
        if(!bank.initialized) {
            bank.original_inputs={shapes[0],shapes[1],shapes[2]};bank.output=shapes[3];
            bank.output.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
            for(unsigned i=0;i<lane_count;++i)if(input_contracts[i].Consumes(stage) && !lifecycle_busy[i])lanes[i].PrepareBank(device.Get(),shapes,stage);
            bank.initialized=true;
        } else {
            if(!input_probe::SameShape(bank.output,shapes[3]))throw std::runtime_error("Source output bank shape changed without lifecycle retirement");
            for(unsigned i=0;i<3;++i)if(!input_probe::SameShape(bank.original_inputs[i],shapes[i]))throw std::runtime_error("Source input bank shape changed without lifecycle retirement");
        }
    }
    void BindBank(const Shapes& shapes,unsigned stage) {
        PrepareBank(shapes,stage);
        if(banks[active_bank].initialized) {
            auto& previous=banks[active_bank];previous.native_output=native_output;previous.composition_output=composition_output;
        }
        active_bank=stage;shared->input_stage=stage;shared->input_generation=1;
        auto& bank=banks[stage];shared->output=bank.output;
        native_output=bank.native_output;composition_output=bank.composition_output;
        if(staged_transport && stage!=ngx_stage)shared->ui.options={static_cast<unsigned>(bank.output.Width),bank.output.Height};
        for(unsigned i=0;i<lane_count;++i)if(!lifecycle_busy[i])lanes[i].output=bank.returns[i];
    }
    bool Wait(HANDLE event,unsigned index,bool block=true) {
        HANDLE waits[4]={failed_event,lanes[index].failed_event,event,lanes[index].process};const unsigned count=lanes[index].process?4u:3u;
        const auto result=WaitForMultipleObjects(count,waits,FALSE,block?Remaining(shared->deadline):0);
        if(!block && result==WAIT_TIMEOUT)return false;
        if(result==WAIT_OBJECT_0 || shared->failed) throw HostFailure("NGX host lane "+std::to_string(shared->failed-1)+": "+shared->lanes[shared->failed-1].error);
        if(result==WAIT_OBJECT_0+1 || shared->lanes[index].failed)throw HostFailure(index,shared->lanes[index].error);
        if(result==WAIT_OBJECT_0+3) {
            Sleep(500); DWORD exit_code=0;
            if(!GetExitCodeProcess(waits[result-WAIT_OBJECT_0],&exit_code)) throw std::runtime_error("NGX host exit query win32="+std::to_string(GetLastError()));
            unsigned exited=0; while(exited<lane_count && lanes[exited].process!=waits[result-WAIT_OBJECT_0])++exited;
            throw HostFailure(index,"NGX host process exited lane "+std::to_string(exited)+" pid="+std::to_string(shared->lanes[exited].host_pid)+" exit_code="+std::to_string(exit_code));
        }
        if(result!=WAIT_OBJECT_0+2) throw std::runtime_error("NGX host lane "+std::to_string(index)+" wait="+std::to_string(result));
        return true;
    }
    void FailLane(unsigned index,const std::string& detail) {
        if(!report_lane_failure)throw HostFailure(index,detail);
        shared->lanes[index].failed=1;
        shared->lanes[index].awaiting_effects=0;
        shared->active_consumers&=~(1u<<index);
        layout_stages.ResetLane(index);
        if(!failure_reported[index]){
            failure_reported[index]=true;synchronized_stages[1-index]=0;
            report_lane_failure(index,detail);
        }
    }
    D3D12_RESOURCE_STATES State(ID3D12Resource* resource,unsigned subresource) {
        D3D12_RESOURCE_STATES state{};
        if(continuation::ResolveSubmittedState(resource,subresource,&state,ngx_source_consumption::ReadPurpose::input))return state;
        throw std::runtime_error("NGX source input state was not observed at submission");
    }
    void Submit(ID3D12CommandQueue* queue) { Check(commands->Close(),"NGX source list close"); ID3D12CommandList* lists[]={commands.Get()}; execute(queue,1,lists); }
    bool LaneAvailable(unsigned index) const {
        // PollLanes clears busy after either start or retirement. Only a live
        // transport distinguishes the two; test busy before reading worker-owned
        // handles. Capture and native UI must use the same lifecycle boundary.
        return index<lane_count && !lifecycle_busy[index] && !shared->lanes[index].failed && lanes[index].input;
    }
    unsigned ConsumersFor(unsigned stage) const {
        unsigned awaiting=0;
        for(unsigned i=0;i<lane_count;++i)if(shared->lanes[i].awaiting_effects)awaiting|=1u<<i;
        auto result=Consumers(input_contracts,lane_count,stage,awaiting);
        for(unsigned i=0;i<lane_count;++i)if(!LaneAvailable(i))result&=~(1u<<i);
        return result;
    }
    bool Active(unsigned lane) const {return (shared->active_consumers&(1u<<lane))!=0;}
    unsigned IndependentSide(unsigned lane) const {return lane_count==1?1u:lane_slots.at(lane);}
    void IndependentSampling(const FrameParameters& parameters,bool begin) {
        const auto& frame=parameters.independent_scene;
        if(!frame.epoch)return;
        for(unsigned side=0;side<2;++side) {
            if(side && frame.surfaces[side].resource().Get()==frame.surfaces[0].resource().Get())continue;
            ngx_resources::Change(commands.Get(),frame.surfaces[side].resource().Get(),
                begin?frame.surfaces[side].state():D3D12_RESOURCE_STATE_COMMON,
                begin?D3D12_RESOURCE_STATE_COMMON:frame.surfaces[side].state());
        }
    }
    bool PixelNgxReady() const {
        bool any=false;
        for(unsigned i=0;i<lane_count;++i)if(shared->lanes[i].host_pid && shared->lanes[i].input.Consumes(ngx_stage)) {
            if(lifecycle_busy[i].load() || !(synchronized_stages[i]&(1u<<ngx_stage)) || !ngx_pixels::ModelReady(shared->lanes[i].host_pid))return false;
            any=true;
        }
        return any;
    }
    void ConsumedStage() {
        for(unsigned i=0;i<lane_count;++i)if(Active(i) && shared->lanes[i].input.split_scene)
            shared->lanes[i].awaiting_effects=shared->lanes[i].input.AwaitingEffectsAfter(active_bank,shared->lanes[i].awaiting_effects!=0);
    }
    void CaptureInputs(ID3D12CommandQueue* queue,const continuation::Segment& segment) {
        const twinmeleon::downstream_replay::public_observation_scope internal_commands;
        // D3D12 can record/queue the next input while the previous return is
        // pending: the queue already owns its same-frame dependency. Keep the
        // bridge and explicit CPU pixel reads at their existing completion point.
        const bool pixel_boundary=pixels.Active() ||
            (!ngx_pixels::Config().directory.empty() && ngx_pixels::Selected(segment.evaluation));
        if(shared->source_api==11 || pixel_boundary ||
           (pending_return && pending_return_queue.Get()!=queue))CompleteReturn();
        if(ngx_cost::Enabled())twinmeleon::frame_timeline::SetContext(segment.evaluation,0,frames.at(segment.evaluation).input_stage);
        ngx_cost::Scope cost(StageCost(frames.at(segment.evaluation).input_stage,ngx_cost::capture_ngx,ngx_cost::capture_present,ngx_cost::capture_fx));
        const auto capture_tick=GetTickCount64();
        if(pending)throw std::runtime_error("NGX source input already pending");
        auto parameters=std::move(frames.at(segment.evaluation));frames.erase(segment.evaluation);
        if(parameters.input_stage==effects_stage && !parameters.independent_layout &&
            parameters.scene_frame==deferred_present.frame && segment.inputs[3].Get()==deferred_present.target)
            parameters.continued_present=deferred_present.sequence;
        if(parameters.independent_scene.epoch)independent_scene_ready=true;
        ngx_pixels::InputBoundary(segment.evaluation,parameters.input_stage,segment.list.Get());
        const auto sequence=(staged_transport || asynchronous_startup)?++completed:static_cast<unsigned>(segment.evaluation);
        if(ngx_cost::Enabled()){twinmeleon::frame_timeline::SetContext(segment.evaluation,sequence,parameters.input_stage);twinmeleon::frame_timeline::Mark("source_capture");}
        if(!asynchronous_startup)capture_consumers=ConsumersFor(parameters.input_stage);
        if(!capture_consumers)throw std::runtime_error("Source packet has no consuming lane");
        if(ngx_observation_copy::enabled && parameters.input_stage==ngx_stage){
            ngx_observation_copy::SnapshotStats observation_stats;
            parameters.observations=ngx_observation_copy::Snapshot(queue,&observation_stats);
            static unsigned reports=0;
            if(reports++%300==0)continuation::report("observation_copy_summary",",\"source_sequence\":"+std::to_string(segment.evaluation)+",\"buffers\":"+std::to_string(parameters.observations.size())+",\"snapshot_allocations\":"+std::to_string(ngx_observation_copy::allocations.load())+",\"recorded_copy_commands\":"+std::to_string(ngx_observation_copy::copies.load())+",\"recorded_copy_bytes\":"+std::to_string(ngx_observation_copy::copy_bytes.load())+",\"created_eight_byte_buffers\":"+std::to_string(ngx_observation_copy::created_eight.load())+",\"live_objects\":"+std::to_string(observation_stats.live)+",\"retired_objects\":"+std::to_string(observation_stats.retired)+",\"unsubmitted_objects\":"+std::to_string(observation_stats.unsubmitted)+",\"other_queue_objects\":"+std::to_string(observation_stats.other_queue));
        }
        BindBank(segment,parameters.input_stage);
        shared->active_consumers=capture_consumers&~bootstrap_consumers;
        shared->source_sequence=segment.evaluation;shared->sequence=sequence;
        shared->input_width=parameters.width;shared->input_height=parameters.height;
        pixels.Begin(shared->generation,sequence,segment.evaluation,parameters.input_stage);
        std::array<ID3D12CommandList*,2> snapshot_commands{};
        unsigned snapshot_count=0;
        for(unsigned i=0;i<lane_count;++i)if(capture_consumers&(1u<<i)) {
            auto& lane=lanes[i];
            twinmeleon::frame_timeline::LaneContext timeline_lane(lane_slots[i]);
            twinmeleon::frame_timeline::Scope timeline_snapshot("lane_snapshot",0,reinterpret_cast<uint64_t>(queue));
            // Only this input-copy allocator is being reused here. Its ready
            // fence covers the prior copy; waiting for the later host output
            // and game writeback would unnecessarily stall input preparation.
            if(lane.submitted) {
                // Attribute allocator reuse to the input that last used it.
                ngx_cost::Scope wait_cost(StageCost(lane.packet.input_stage,ngx_cost::input_reuse_wait_ngx,
                    ngx_cost::input_reuse_wait_present,ngx_cost::input_reuse_wait_fx));
                WaitFence(lane.ready.Get(),lane.packet.sequence,gpu_event,shared->deadline);
            }
            auto lane_segment=segment;
            const auto& independent=parameters.independent_scene;
            // The paused FX pass continues its own lane's full Present image.
            auto* present_color=ContinuedPresent(i,parameters.continued_present)?banks[present_stage].returns[i].Get():nullptr;
            if(independent.epoch)lane_segment.inputs[0]=independent.surfaces[IndependentSide(i)].resource();
            else if(present_color)lane_segment.inputs[0]=present_color;
            lane.RecordInputs(device.Get(),lane_segment,parameters,sequence,(bootstrap_consumers&(1u<<i))!=0,[&](auto resource,auto subresource){
                if(present_color && resource==present_color)return D3D12_RESOURCE_STATE_COMMON;
                if(independent.epoch)for(unsigned side=0;side<2;++side)if(resource==independent.surfaces[side].resource().Get())return independent.surfaces[side].state();
                return State(resource,subresource);
            },&pixels,lane_slots[i],queue);
            snapshot_commands[snapshot_count++]=lane.commands.Get();
        }
        {twinmeleon::frame_timeline::Scope submission("source_input_batch",snapshot_count,reinterpret_cast<uint64_t>(queue));execute(queue,snapshot_count,snapshot_commands.data());}
        for(unsigned i=0;i<lane_count;++i)if(capture_consumers&(1u<<i)) {
            auto& lane=lanes[i];auto& slot=shared->lanes[i];
            twinmeleon::frame_timeline::LaneContext timeline_lane(lane_slots[i]);
            lane.PublishInput(queue);
            slot.packet=static_cast<const InputPacket&>(lane.packet);slot.predecessor=slot.submitted;slot.submitted=sequence;
            if(replace_evaluation){twinmeleon::frame_timeline::Mark("input_notify",slot.host_pid);if(!SetEvent(lane.input))throw std::runtime_error("NGX source input notification failed");}
        }
        Check(queue->Signal(ready.Get(),sequence),"NGX source snapshot ready signal");
        if(twmn_audience_fg::Requested() && parameters.input_stage==ngx_stage) {
            for(unsigned lane=0;lane<lane_count;++lane)if(capture_consumers&(1u<<lane)) {
                auto& input=audience_fg_input;const auto& captured=lanes[lane].banks[ngx_stage];
                input.constants=parameters.audience_constants.value_or(twmn_audience_fg::CommonConstants{});input.constants_serial=parameters.audience_constants_serial;
                input.source=segment.evaluation;input.view_width=static_cast<unsigned>(banks[ngx_stage].output.Width);
                input.view_height=banks[ngx_stage].output.Height;input.depth=captured.snapshots[1];input.motion=captured.snapshots[2];
                input.ready=lanes[lane].ready;input.ready_value=lanes[lane].packet.sequence;
                input.native_queue=queue;input.application_queue=queue;
                if(const auto* app=continuation::application_submission;app && app->native_queue==queue)input.application_queue=app->queue;
                break;
            }
        }
        if(shared->active_consumers)pending=std::move(parameters);
        if(asynchronous_startup && !banks[active_bank].captured) {
            banks[active_bank].captured=true;
            continuation::report("host_prepare_capture",",\"generation\":"+std::to_string(shared->generation)+",\"input_stage\":"+std::to_string(active_bank)+",\"source_sequence\":"+std::to_string(segment.evaluation)+",\"consumers\":"+std::to_string(capture_consumers)+",\"bootstrap_consumers\":"+std::to_string(bootstrap_consumers)+",\"elapsed_ms\":"+std::to_string(GetTickCount64()-capture_tick));
        }
        if(twmn_diagnostics::Detailed()) {
            std::ostringstream fields;
            const auto& shape=banks[active_bank].output;
            fields<<",\"generation\":"<<shared->generation<<",\"evaluation\":"<<sequence<<",\"source_sequence\":"<<segment.evaluation
                <<",\"input_stage\":"<<active_bank<<",\"consumers\":"<<capture_consumers
                <<",\"output_width\":"<<shape.Width<<",\"output_height\":"<<shape.Height<<",\"output_format\":"<<shape.Format<<",\"resource_banks\":[";
            bool comma=false;
            for(unsigned i=0;i<lane_count;++i)if(capture_consumers&(1u<<i)) {
                if(comma)fields<<',';comma=true;
                const auto& packet=lanes[i].packet;
                fields<<"{\"lane\":"<<i<<",\"epoch\":"<<packet.input_epoch<<",\"resource_generation\":"<<packet.input_generation<<'}';
            }
            fields<<']';continuation::report("input_snapshot",fields.str());
        }
        if(!replace_evaluation){WaitFence(ready.Get(),sequence,gpu_event,shared->deadline);for(auto& lane:lanes)if(lane.pending){lane.additional.Retire(lane.pending->frame,lane.packet.input_stage==ngx_stage);lane.pending.reset();}pending.reset();completed=sequence;}
    }
    bool PollOutput(unsigned index,bool block) {
        auto& lane=lanes[index];auto& slot=shared->lanes[index];
        if(slot.failed)throw HostFailure(index,slot.error);
        if(!lane.output_received) {
            if(block)Wait(lane.output_event,index);
            else {
                HANDLE events[4]={failed_event,lane.failed_event,lane.output_event,lane.process};const unsigned count=lane.process?4u:3u;
                const auto result=WaitForMultipleObjects(count,events,FALSE,0);
                if(result==WAIT_OBJECT_0 || shared->failed)throw HostFailure("NGX host lane "+std::to_string(shared->failed-1)+": "+shared->lanes[shared->failed-1].error);
                if(result==WAIT_OBJECT_0+1 || slot.failed)throw HostFailure(index,slot.error);
                if(result==WAIT_OBJECT_0+3)throw HostFailure(index,"NGX host process exited during preparation lane "+std::to_string(index)+" pid="+std::to_string(slot.host_pid));
                if(result==WAIT_TIMEOUT)return false;
                if(result!=WAIT_OBJECT_0+2)throw std::runtime_error("NGX preparation output poll win32="+std::to_string(GetLastError()));
            }
            if(slot.completed!=lane.packet.sequence)throw std::runtime_error("NGX preparation output sequence mismatch lane "+std::to_string(index));
            lane.output_received=true;
        }
        return true;
    }
    void ImportOutput(unsigned index) {
        auto& lane=lanes[index];auto& bank=lane.banks[lane.packet.input_stage];
        if(!bank.returned)bank.returned=Open<ID3D12Resource>(device.Get(),shared->producer_pid,LaneSuffix(index,ResourceSuffix(lane.packet,L"output-resource").c_str()).c_str());
        if(!lane.host_done)lane.host_done=Open<ID3D12Fence>(device.Get(),shared->producer_pid,LaneSuffix(index,L"host-fence",lane.epoch).c_str());
        const auto desc=bank.returned->GetDesc();
        if(desc.Width!=lane.packet.output.Width || desc.Height!=lane.packet.output.Height || desc.Format!=lane.packet.output.Format)throw std::runtime_error("NGX preparation output does not match input shape");
    }
    bool ReceiveOutput(unsigned index,bool block) {
        if(!PollOutput(index,block))return false;
        ImportOutput(index);auto& lane=lanes[index];const auto value=lane.host_done->GetCompletedValue();
        if(value==UINT64_MAX)throw std::runtime_error("NGX preparation device removed");
        if(block && value<lane.packet.sequence)WaitFence(lane.host_done.Get(),lane.packet.sequence,gpu_event,shared->deadline);
        const bool complete=value>=lane.packet.sequence || block;
        if(complete)ObserveReturnedOutput(index,lane.packet.input_stage,shared->lanes[index].output_writes);
        return complete;
    }
    void Acknowledge(unsigned index,ID3D12CommandQueue* return_queue=nullptr) {
        auto& lane=lanes[index];const auto stage=lane.packet.input_stage;
        Check((return_queue?return_queue:source_queue.Get())->Signal(lane.consumed.Get(),lane.packet.sequence),"lane consumed signal");
        lane.additional.Retire(lane.pending->frame,lane.packet.input_stage==ngx_stage);lane.pending.reset();
        shared->lanes[index].awaiting_effects=shared->lanes[index].input.AwaitingEffectsAfter(stage,shared->lanes[index].awaiting_effects!=0);
        if(!SetEvent(lane.ack))throw std::runtime_error("Lane consumption notification failed");
    }
    bool DiscardLane(unsigned index,bool block) {
        auto& lane=lanes[index];if(!lane.pending)return true;
        if(!ReceiveOutput(index,block))return false;
        continuation::report("host_bootstrap_discarded",",\"generation\":"+std::to_string(shared->generation)+",\"lane\":"+std::to_string(index)+",\"transport_sequence\":"+std::to_string(lane.packet.sequence)+",\"source_sequence\":"+std::to_string(lane.packet.source_sequence)+",\"input_stage\":"+std::to_string(lane.packet.input_stage));
        Acknowledge(index);return true;
    }
    bool DiscardPrepared(bool block) {
        for(unsigned i=0;i<lane_count;++i)if(lanes[i].pending && !shared->lanes[i].failed && !DiscardLane(i,block))return false;
        pending.reset();return true;
    }
    void Boundary(ID3D12CommandQueue* queue,const continuation::Segment& segment) {
        const twinmeleon::downstream_replay::public_observation_scope internal_commands;
        // The return allocator and its retained references are reused below.
        // The next input has already been queued/notified, so its independent
        // CPU preparation can overlap the preceding return's GPU completion.
        CompleteReturn();
        ngx_cost::Scope cost(StageCost(active_bank,ngx_cost::boundary_ngx,ngx_cost::boundary_present,ngx_cost::boundary_fx));
        const auto sequence=(staged_transport || asynchronous_startup)?shared->sequence:static_cast<unsigned>(segment.evaluation);
        if(!pending || shared->sequence!=sequence)throw std::runtime_error("NGX source output has no matching input snapshot");
        auto& parameters=*pending;
        if(shared->source_sequence!=segment.evaluation || (staged_transport && parameters.input_stage!=active_bank))
            throw std::runtime_error("NGX host return differs from the actual source boundary");
        unsigned returned_lanes=0;
        for(unsigned i=0;i<lane_count;++i) {
            if(!Active(i))continue;
            try {
            auto& lane=lanes[i]; auto& slot=shared->lanes[i];
            twinmeleon::frame_timeline::LaneContext timeline_lane(lane_slots[i]);
            if(!lane.process) { Wait(lane.registered,i); Sleep(500); lane.process=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,slot.host_pid); if(!lane.process) throw std::runtime_error("NGX registered host process open failed"); }
            {ngx_cost::Scope wait_cost(StageCost(active_bank,ngx_cost::wait_ngx,ngx_cost::wait_present,ngx_cost::wait_fx));PollOutput(i,true);}
            if(slot.completed!=sequence) throw std::runtime_error("NGX host output sequence mismatch lane "+std::to_string(i));
            ImportOutput(i);lane.output=lane.banks[active_bank].returned;
            if(lane.output->GetDesc().Width!=segment.inputs[3]->GetDesc().Width || lane.output->GetDesc().Height!=segment.inputs[3]->GetDesc().Height || lane.output->GetDesc().Format!=segment.inputs[3]->GetDesc().Format) throw std::runtime_error("NGX host output does not match original target");
            Check(queue->Wait(lane.host_done.Get(),sequence),"NGX source host output GPU wait");
            banks[active_bank].returns[i]=lane.output;banks[active_bank].results[i]={slot.output_writes,sequence,shared->source_sequence};
            ObserveReturnedOutput(i,active_bank,slot.output_writes);
            if(!parameters.independent_bootstrap && slot.input.UsesReturnedOutput(active_bank,slot.output_writes))
                returned_lanes|=1u<<i;
            twinmeleon::frame_timeline::Mark("output_received",slot.host_pid);
            } catch(const HostFailure& error){if(error.lane!=i)throw;FailLane(i,error.what());}
        }
        if(!shared->active_consumers){pending.reset();completed=sequence;returned_evaluation=sequence;return;}
        Check(queue->Wait(ready.Get(),sequence),"NGX source snapshots ready GPU wait");
        ngx_cost::Scope recording_cost(StageCost(active_bank,ngx_cost::return_record_ngx,ngx_cost::return_record_present,ngx_cost::return_record_fx));
        Check(allocator->Reset(),"NGX source return allocator reset"); Check(commands->Reset(allocator.Get(),nullptr),"NGX source return list reset");
        BeginGpuCost(queue);
        IndependentSampling(parameters,true);
        auto target=segment.inputs[3].Get(); const auto before=State(target,0);
        DisplaySettings settings;bool comparison_written=false;
        { std::scoped_lock lock(display_mutex); settings=display; }
        if(exercise_display && sequence<=12) {
            const DisplaySettings cases[]={{0,1,0.5F},{0,0,0.5F},{0,2,0.0F},{0,2,1.0F},{0,2,0.5F},{1,2,0.5F},{2,2,0.5F},{0,2,0.5F},{0,2,0.25F},{0,2,0.75F},{0,2,0.5F,false},{0,2,0.5F}};
            settings=cases[sequence-1]; std::scoped_lock lock(display_mutex); display=settings;
        }
        const bool display_space=staged_transport && parameters.input_stage!=ngx_stage && early_display_pending &&
            !parameters.independent_scene.epoch && !parameters.continued_present;
        if(staged_transport && early_display_pending && !parameters.continued_present)settings=early_display;
        if(lane_count==1)settings.pair=lane_slots[0]+1;
        const bool comparison_allowed=!parameters.independent_bootstrap &&
            (!parameters.independent_layout || parameters.input_stage==effects_stage || (!staged_transport && parameters.input_stage==present_stage));
        const bool defer_present=staged_transport && parameters.input_stage==present_stage &&
            !early_display_pending && !parameters.independent_layout && parameters.scene_frame;
        const unsigned compared=lane_count==1?1u:twinmeleon::comparison_plugin_mask(settings.pair,3u);
        const bool defer_ngx=staged_transport && parameters.input_stage==ngx_stage &&
            !layout_stages.NeedsNgxLayout(returned_lanes,compared);
        const bool publish_comparison=comparison_allowed && !defer_present && !defer_ngx;
        if(comparison_allowed && !publish_comparison && twmn_diagnostics::Detailed())
            continuation::report("boundary_layout_deferred",",\"generation\":"+std::to_string(shared->generation)+
                ",\"evaluation\":"+std::to_string(sequence)+",\"source_sequence\":"+std::to_string(segment.evaluation)+
                ",\"input_stage\":"+std::to_string(active_bank)+",\"scene_frame\":"+std::to_string(parameters.scene_frame)+
                ",\"target\":"+std::to_string(reinterpret_cast<uintptr_t>(target)));
        for(unsigned i=0;i<lane_count;++i)if(Active(i))
            pixels.Record(device.Get(),commands.Get(),target,before,lanes[i].output.Get(),D3D12_RESOURCE_STATE_COMMON,lane_slots[i],"output");
        if(active_bank==ngx_stage && parameters.independent_layout && twinmeleon::downstream_replay::enabled()) {
            unsigned changed=0;
            if(!parameters.independent_bootstrap)for(unsigned i=0;i<lane_count;++i)if(Active(i) &&
                shared->lanes[i].input.UsesReturnedOutput(active_bank,banks[active_bank].results[i].writes))
                changed|=1u<<IndependentSide(i);
            twinmeleon::downstream_replay::select_seed_branches(segment.evaluation,changed);
        }
        if(active_bank==ngx_stage && twinmeleon::downstream_replay::enabled())
            twinmeleon::downstream_replay::resolve_seed(commands.Get(),target,segment.evaluation,before);
        if(active_bank==ngx_stage && twinmeleon::downstream_replay::enabled())
            for(unsigned i=0;i<lane_count;++i)if(Active(i) && shared->lanes[i].input.UsesReturnedOutput(active_bank,shared->lanes[i].output_writes) &&
                (!settings.pair || lane_slots[i]==settings.pair-1) && !parameters.independent_bootstrap)
                twinmeleon::downstream_replay::host_seed(commands.Get(),target,lanes[i].output.Get(),segment.evaluation,lane_slots[i],parameters.independent_layout?IndependentSide(i):settings.pair?1:lane_slots[i],settings.mode);
        if(lane_count>=1 && publish_comparison) {
            // Preserve the actual boundary's original output before overwriting
            // it: native NGX Output or the completed game scene for late input.
            if(!parameters.independent_scene.epoch && (settings.pair!=0 || staged_transport || shared->active_consumers!=((1u<<lane_count)-1))) {
                ngx_cost::Scope snapshot_cost(ngx_cost::source_snapshot);
                if(!native_output) { auto desc=target->GetDesc();desc.MipLevels=1; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS; native_output=Texture(device.Get(),desc,false,D3D12_RESOURCE_STATE_COMMON); }
                ngx_resources::CopyBaseImage(commands.Get(),target,before,native_output.Get(),D3D12_RESOURCE_STATE_COMMON);
                if(twmn_diagnostics::Detailed()) continuation::report("native_output_snapshot",",\"evaluation\":"+std::to_string(sequence)+",\"original_target\":"+std::to_string(reinterpret_cast<uintptr_t>(target))+",\"resource\":"+std::to_string(reinterpret_cast<uintptr_t>(native_output.Get()))+",\"width\":"+std::to_string(target->GetDesc().Width)+",\"height\":"+std::to_string(target->GetDesc().Height));
            }
            LARGE_INTEGER now{}; QueryPerformanceCounter(&now);
            ID3D12Resource* a=nullptr;
            ID3D12Resource* b=nullptr;
            std::array<unsigned,2> stages{active_bank,active_bank};
            std::array<unsigned long long,2> source_sequences{shared->source_sequence,shared->source_sequence};
            unsigned audience_processed=0;
            {
                auto choose=[&](unsigned lane,unsigned side){
                    const unsigned stage=active_bank;
                    stages[side]=stage;
                    // This lane did not consume this boundary. Preserve the
                    // game's continued image instead of reusing an early/raw
                    // host texture or waiting for work never requested.
                    if(!Active(lane)) {
                        source_sequences[side]=segment.evaluation;
                        if(twmn_diagnostics::Detailed())continuation::report("lane_output_passthrough",",\"generation\":"+std::to_string(shared->generation)+",\"evaluation\":"+std::to_string(sequence)+",\"lane\":"+std::to_string(lane)+",\"input_stage\":"+std::to_string(stage)+",\"reason\":\"not_a_stage_consumer\"");
                        return parameters.independent_scene.epoch?parameters.independent_scene.surfaces[IndependentSide(lane)].resource().Get():native_output.Get();
                    }
                    const auto& current=banks[stage].results[lane];
                    if(current.sequence!=sequence || current.source_sequence!=segment.evaluation)
                        throw std::runtime_error("Selected host output belongs to another source call");
                    const bool returned=(returned_lanes&(1u<<lane))!=0;
                    const auto* continued=returned?nullptr:ContinuedPresent(lane,parameters.continued_present);
                    const auto& result=continued?*continued:current;
                    const auto output_stage=continued?present_stage:stage;
                    stages[side]=output_stage;source_sequences[side]=result.source_sequence;
                    if(returned || continued)audience_processed|=1u<<side;
                    const auto reference=parameters.independent_scene.epoch?parameters.independent_scene.surfaces[IndependentSide(lane)].resource().Get():native_output.Get();
                    const auto resource=(returned || continued)?banks[output_stage].returns[lane].Get():reference;
                    if(twmn_diagnostics::Detailed()) continuation::report("lane_output_selected",",\"generation\":"+std::to_string(shared->generation)+",\"evaluation\":"+std::to_string(sequence)+",\"lane\":"+std::to_string(lane)+",\"slot\":"+std::to_string(lane_slots[lane])+",\"input_stage\":"+std::to_string(output_stage)+",\"source_sequence\":"+std::to_string(result.source_sequence)+",\"result_sequence\":"+std::to_string(result.sequence)+",\"writes\":"+std::to_string(result.writes)+",\"native_passthrough\":"+(returned || continued?"false":"true")+",\"resource\":"+std::to_string(reinterpret_cast<uintptr_t>(resource))+",\"width\":"+std::to_string(resource->GetDesc().Width)+",\"height\":"+std::to_string(resource->GetDesc().Height)+",\"format\":"+std::to_string(resource->GetDesc().Format));
                    return resource;
                };
                const auto side_input=[&](unsigned side) {
                    const auto slot=twinmeleon::comparison_plugin_slot(settings.pair,side);
                    if(slot<0)return parameters.independent_scene.epoch?parameters.independent_scene.surfaces[0].resource().Get():native_output.Get();
                    return choose(lane_count==1?0u:static_cast<unsigned>(slot),side);
                };
                a=side_input(0);b=side_input(1);
            }
            const auto side_name=[&](unsigned side) {
                const auto slot=twinmeleon::comparison_plugin_slot(settings.pair,side);
                return slot<0?"Native":slot?"B":"A";
            };
            const twinmeleon::frame_pair pair{TextureRef(a),TextureRef(b),sequence,now.QuadPart,{twinmeleon::comparison_type::unknown,staged_transport?"dual-joint-host":late_input?"dual-reshade-host":"dual-ngx-host",side_name(0),side_name(1)}};
            if(!pair.valid()) throw std::runtime_error("NGX FramePair is invalid");
            const bool normalize_inputs=staged_transport || shared->output.MipLevels!=1;
            if(normalize_inputs) {
                // Retain raw provenance in FramePair. Normalize the renderer's
                // inputs explicitly on the GPU; float transport preserves HDR
                // values until the existing consumer chooses its target format.
                published_shape=shared->output;published_shape.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;published_shape.MipLevels=1;
                ID3D12Resource* sources[]={a,b};
                ID3D12Resource* converted[2]{};
                for(unsigned i=0;i<2;++i) {
                    if(i && sources[i]==sources[0]){converted[i]=converted[0];continue;}
                    const auto desc=sources[i]->GetDesc();
                    if(desc.Format==published_shape.Format && desc.Width==published_shape.Width && desc.Height==published_shape.Height && desc.MipLevels==1) {
                        converted[i]=sources[i];continue;
                    }
                    if(!normalized[i] || !input_probe::SameShape(normalized[i]->GetDesc(),published_shape)) {
                        if(!normalize[i].pipeline)normalize[i].Init(device.Get(),color_copy_shader);
                        normalized[i]=Texture(device.Get(),published_shape,false,D3D12_RESOURCE_STATE_COMMON);
                        if(ngx_cost::Enabled())ngx_cost::Add(ngx_cost::normalized_rebuild,0);
                    }
                    const D3D12_RESOURCE_BARRIER begin[]={Transition(sources[i],D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),Transition(normalized[i].Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS)};
                    commands->ResourceBarrier(2,begin);
                    normalize[i].Draw(device.Get(),commands.Get(),sources[i],desc.Format,normalized[i].Get(),static_cast<unsigned>(desc.Width),desc.Height,static_cast<unsigned>(published_shape.Width),published_shape.Height);
                    const D3D12_RESOURCE_BARRIER end[]={Transition(sources[i],D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON),Transition(normalized[i].Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON)};commands->ResourceBarrier(2,end);
                    converted[i]=normalized[i].Get();
                }
                a=converted[0];b=converted[1];
            } else published_shape=shared->output;
            // Both sides still reference the already composed game scene.
            // No late consumer changed color; retain that scene's layout.
            const bool unchanged_display=display_space && a==b;
            comparison_written=!unchanged_display;
            if(ngx_cost::Enabled() && !banks[active_bank].cost_shape_reported) {
                banks[active_bank].cost_shape_reported=true;
                const auto sa=a->GetDesc(),sb=b->GetDesc(),st=target->GetDesc();
                continuation::report("composition_cost_shape",",\"input_stage\":"+std::to_string(active_bank)+",\"a_width\":"+std::to_string(sa.Width)+",\"a_height\":"+std::to_string(sa.Height)+",\"a_format\":"+std::to_string(sa.Format)+",\"b_width\":"+std::to_string(sb.Width)+",\"b_height\":"+std::to_string(sb.Height)+",\"b_format\":"+std::to_string(sb.Format)+",\"target_format\":"+std::to_string(st.Format)+",\"target_flags\":"+std::to_string(st.Flags)+",\"normalized_flags\":"+std::to_string(published_shape.Flags));
            }
            // Swap-chain buffers need not support UAV writes. Reuse the same
            // compositor on a private UAV target and copy back on the GPU.
            auto destination=target;auto destination_before=before;
            if(!(target->GetDesc().Flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) || shared->output.MipLevels!=1) {
                if(!composition_output) {auto desc=shared->output;desc.MipLevels=1;composition_output=Texture(device.Get(),desc,false,D3D12_RESOURCE_STATE_COMMON);}
                destination=composition_output.Get();destination_before=D3D12_RESOURCE_STATE_COMMON;
            }
            // Full B keeps the destination, so seed it with comparison side B.
            const auto seed_shape=b->GetDesc(),destination_shape=destination->GetDesc();
            const bool seed_copy=seed_shape.Format==destination_shape.Format && seed_shape.Width==destination_shape.Width && seed_shape.Height==destination_shape.Height;
            if(!unchanged_display) {
            ngx_cost::Scope seed_cost(ngx_cost::source_seed);
            if(normalize_inputs && !seed_copy) {
                if(!seed.pipeline)seed.Init(device.Get(),color_copy_shader);
                ngx_resources::Change(commands.Get(),b,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                ngx_resources::Change(commands.Get(),destination,destination_before,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                seed.Draw(device.Get(),commands.Get(),b,b->GetDesc().Format,destination,static_cast<unsigned>(published_shape.Width),published_shape.Height,static_cast<unsigned>(shared->output.Width),shared->output.Height);
                ngx_resources::Change(commands.Get(),b,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON);
                ngx_resources::Change(commands.Get(),destination,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,destination_before);
            } else {
                ngx_resources::CopyBaseImage(commands.Get(),b,D3D12_RESOURCE_STATE_COMMON,destination,destination_before);
            }
            }
            // The game continues post-processing this target. The divider belongs
            // to the final overlay, using this same frame's latched split below.
            twinmeleon::d3d12_boundary_settings compose; compose.mode=DisplayMode(settings.mode); compose.wipe_position=settings.wipe; compose.show_divider=false; compose.crop_position=settings.crop; compose.automatic_alignment=compose.alignment_enabled=false; compose.inputs_in_display_space=display_space;
            compose.animate_layout=true;compose.animation_override=display_space?&settings.animation:nullptr;
            if(!unchanged_display) {
                ngx_cost::Scope composition_cost(ngx_cost::source_composition);
                if(!compositor.compose_to(commands.Get(),a,b,D3D12_RESOURCE_STATE_COMMON,destination,destination_before,compose,CommandApi())) {
                    const auto describe=[](const char* role,ID3D12Resource* resource) {
                        const auto desc=resource->GetDesc();
                        return std::string("; ")+role+"={width="+std::to_string(desc.Width)+", height="+std::to_string(desc.Height)+
                            ", format="+std::to_string(desc.Format)+", mips="+std::to_string(desc.MipLevels)+", array="+std::to_string(desc.DepthOrArraySize)+
                            ", samples="+std::to_string(desc.SampleDesc.Count)+", flags="+std::to_string(desc.Flags)+"}";
                    };
                    throw HostFailure("NGX FramePair composition reason="+std::to_string(static_cast<unsigned>(compositor.last_failure_reason()))+
                        ", stage="+std::to_string(active_bank)+", source="+std::to_string(segment.evaluation)+
                        describe("a",a)+describe("b",b)+describe("target",destination));
                }
            }
            if(!display_space)settings.animation=compositor.completed_layout();
            // A/B inputs remain immutable through composition. Copy after it
            // so audience metadata carries this frame's completed animation;
            // retain the shared selection mask and per-side provenance.
            if(audience_enabled){
                ngx_cost::Scope audience_cost(ngx_cost::source_audience);
                const bool post_effects=twinmeleon::downstream_replay::publishing() && source_api==12;
                if(active_bank!=ngx_stage && !parameters.independent_scene.epoch)audience_late_processed|=audience_processed;
                if(!post_effects || active_bank!=ngx_stage)
                    audience.Copy(queue,commands.Get(),a,b,sequence,settings,audience_processed,stages,source_sequences);
            }
            if(!unchanged_display && destination!=target) {
                ngx_resources::CopyBaseImage(commands.Get(),destination,destination_before,target,before);
            }
            if(twmn_diagnostics::Detailed()) continuation::report("boundary_composition",",\"generation\":"+std::to_string(shared->generation)+",\"evaluation\":"+std::to_string(sequence)+",\"source_sequence\":"+std::to_string(segment.evaluation)+",\"input_stage\":"+std::to_string(parameters.input_stage)+",\"display_space\":"+(display_space?"true":"false")+",\"early_display_sequence\":"+std::to_string(display_space?early_display_sequence:0)+",\"continued_present_sequence\":"+std::to_string(parameters.continued_present)+",\"scene_frame\":"+std::to_string(parameters.scene_frame)+",\"target\":"+std::to_string(reinterpret_cast<uintptr_t>(target))+",\"queue\":"+std::to_string(reinterpret_cast<uintptr_t>(queue))+",\"animation_divider\":"+std::to_string(settings.animation.divider));
            if(twmn_diagnostics::Detailed()) continuation::report("frame_pair",",\"generation\":"+std::to_string(shared->generation)+",\"input_stage\":"+std::to_string(parameters.input_stage)+",\"evaluation\":"+std::to_string(sequence)+",\"a\":"+std::to_string(pair.a.native_resource)+",\"b\":"+std::to_string(pair.b.native_resource)+",\"a_stage\":"+std::to_string(stages[0])+",\"b_stage\":"+std::to_string(stages[1])+",\"a_source_sequence\":"+std::to_string(source_sequences[0])+",\"b_source_sequence\":"+std::to_string(source_sequences[1])+",\"a_format\":"+std::to_string(pair.a.format)+",\"b_format\":"+std::to_string(pair.b.format)+",\"normalized_format\":"+std::to_string(published_shape.Format)+",\"pair\":"+std::to_string(settings.pair)+",\"mode\":"+std::to_string(settings.mode)+",\"wipe\":"+std::to_string(settings.wipe));
        }
        // A deferred color layout must still return the NGX call's other outputs.
        if(comparison_allowed && active_bank==ngx_stage) {
            const auto lane=Active(lane_count-1)?lane_count-1:0u;
            ngx_cost::Scope additional_cost(ngx_cost::source_additional_returns);
            lanes[lane].additional.CopyReturns(device.Get(),commands.Get(),shared->producer_pid,lane,lanes[lane].pending->frame,sequence,shared->lanes[lane]);
        }
        IndependentSampling(parameters,false);
        if(parameters.independent_scene.epoch) {
            std::array<ID3D12Resource*,2> outputs{};unsigned mask=0;
            for(unsigned lane=0;lane<lane_count;++lane)if(Active(lane) &&
                shared->lanes[lane].input.UsesReturnedOutput(active_bank,banks[active_bank].results[lane].writes)) {
                const auto side=IndependentSide(lane);outputs[side]=banks[active_bank].returns[lane].Get();mask|=1u<<side;
            }
            twinmeleon::frame_timeline::Scope independent_return_cost("independent_scene_return",mask);
            std::string failure;
            if(!twinmeleon::downstream_replay::return_scene(commands.Get(),segment.inputs[3].Get(),parameters.independent_scene,outputs,mask,failure,parameters.source_effects && publish_comparison))
                throw twinmeleon::downstream_replay::frame_unavailable("Independent late return: "+failure);
            static std::array<unsigned,3> reported_masks{UINT_MAX,UINT_MAX,UINT_MAX};
            if(reported_masks[active_bank]!=mask) {
                reported_masks[active_bank]=mask;
                continuation::report("independent_scene_boundary",",\"input_stage\":"+std::to_string(active_bank)+",\"source_sequence\":"+std::to_string(segment.evaluation)+",\"game_source\":"+std::to_string(parameters.independent_scene.source)+",\"returned_mask\":"+std::to_string(mask)+",\"player_layout_in_input\":false");
            }
        }
        if(parameters.independent_bootstrap) {
            static unsigned bootstrap_stages=0;
            if(!(bootstrap_stages&(1u<<active_bank))) {
                bootstrap_stages|=1u<<active_bank;
                continuation::report("independent_scene_bootstrap",",\"input_stage\":"+std::to_string(active_bank)+",\"source_sequence\":"+std::to_string(segment.evaluation)+",\"player_writeback\":false,\"player_layout_in_input\":false");
            }
        }
        EndGpuCost();
        recording_cost.Stop();
        Submit(queue); if(lane_count>=1) { ID3D12CommandList* submitted[]={commands.Get()}; compositor.finish_submission(queue,1,submitted,[](ID3D12CommandQueue* q,ID3D12Fence* f,UINT64 v){return q->Signal(f,v);}); }
        Check(queue->Signal(consumed.Get(),sequence),"NGX source output consumed signal");
        pending_return=sequence;pending_return_stage=active_bank;pending_return_queue=queue;
        if(const auto summary=ngx_cost::Summary("source");!summary.empty())continuation::report("runtime_cost",summary);

        for(unsigned i=0;i<lane_count;++i) if(Active(i) && twmn_diagnostics::Detailed()) continuation::report("host_return",",\"evaluation\":"+std::to_string(sequence)+",\"lane\":"+std::to_string(i)+",\"host_pid\":"+std::to_string(shared->lanes[i].host_pid)+",\"consumed_fence\":"+std::to_string(sequence)+",\"original_target\":"+std::to_string(reinterpret_cast<uintptr_t>(target)));
        for(unsigned i=0;i<lane_count;++i)if(Active(i) && !(synchronized_stages[i]&(1u<<parameters.input_stage))) {
            synchronized_stages[i]|=1u<<parameters.input_stage;
            const auto& slot=shared->lanes[i];
            continuation::report("host_lane_synchronized",",\"generation\":"+std::to_string(shared->generation)+",\"lane\":"+std::to_string(i)+",\"input_stage\":"+std::to_string(parameters.input_stage)+",\"transport_sequence\":"+std::to_string(sequence)+",\"predecessor\":"+std::to_string(slot.predecessor)+",\"source_sequence\":"+std::to_string(segment.evaluation)+",\"consumers\":"+std::to_string(shared->active_consumers)+",\"output_writes\":"+std::to_string(slot.output_writes)+",\"returned_output\":"+(slot.input.UsesReturnedOutput(parameters.input_stage,slot.output_writes)?"true":"false"));
        }
        // Output receipts also drive availability when player layout is deferred.
        if(!parameters.independent_bootstrap)
            for(unsigned i=0;i<lane_count;++i)if(Active(i))frame_outputs.received(1u<<lane_slots[i],
                (returned_lanes&(1u<<i))!=0,active_bank==ngx_stage,segment.evaluation);
        if(publish_comparison){
            completed_display=settings;pair_frame=sequence;
            if(source_api==12 && comparison_written)ngx_presentation_frame::frames.publish(reinterpret_cast<uint64_t>(queue),
                {sequence,segment.evaluation,settings,parameters.input_stage==ngx_stage},reinterpret_cast<uint64_t>(target));
        }
        if(staged_transport) {
            if(parameters.input_stage==ngx_stage)layout_stages.NgxReturned(returned_lanes);
            if(parameters.input_stage==present_stage)layout_stages.PresentReturned(returned_lanes);
            if(parameters.input_stage==effects_stage)layout_stages.CompleteScene(returned_lanes);
            if(defer_present)deferred_present={parameters.scene_frame,sequence,target};
            if(publish_comparison && parameters.input_stage!=effects_stage) {
                early_display_pending=true;early_display=settings;early_display_sequence=sequence;
            } else if(!parameters.continued_present || early_display_sequence<=parameters.continued_present) {
                early_display_pending=false;
            }
        }
        if(asynchronous_startup && !synchronized) {
            synchronized=true;
            unsigned count=0;for(unsigned i=0;i<lane_count;++i)if(Active(i))++count;
            continuation::report("host_first_synchronized",",\"generation\":"+std::to_string(shared->generation)+",\"transport_sequence\":"+std::to_string(sequence)+",\"source_sequence\":"+std::to_string(segment.evaluation)+",\"input_stage\":"+std::to_string(parameters.input_stage)+",\"matching_outputs\":"+std::to_string(count)+",\"consumers\":"+std::to_string(shared->active_consumers));
        }
        // Input resources and observation snapshots can still be read by the
        // submitted GPU work after the CPU acknowledgement. Keep their leases
        // until CompleteReturn observes the real consumption fence.
        return_parameters=std::move(pending);pending.reset();
        completed=sequence; has_completed=true; returned_evaluation=sequence;
        {ngx_cost::Scope ack_cost(ngx_cost::source_ack);for(unsigned i=0;i<lane_count;++i)if(Active(i))Acknowledge(i,queue);}
    }
};
inline std::unique_ptr<Session> session;
}
#include "host_startup.hpp"
namespace ngx_source {
inline void Boundary(ID3D12CommandQueue* queue,ID3D12Fence*,UINT64,const continuation::Segment& segment) {
    std::scoped_lock lock(lifecycle_mutex);
    if(!enabled || !segment.inputs[0]) {frames.erase(segment.evaluation);return;}
    const unsigned stage=ngx_stage;
    if(segment.capture_inputs || !replace_evaluation) {
        if(!AcceptInput(queue,segment,stage,continuation::SubmitObserved)) {
            if(twmn_source_fg::Get().diagnostic && startup.activated) {
                static std::set<unsigned> reported;
                const unsigned pending=(session && session->lanes[0].pending?1u:0u)|(session && session->lanes[1].pending?2u:0u);
                const unsigned bank=session?session->active_bank:0;
                if(reported.insert(pending|(bank<<2)).second)
                    continuation::report("source_fg_input_rejected",",\"source_sequence\":"+std::to_string(segment.evaluation)+
                        ",\"lane_pending\":"+std::to_string(pending)+",\"active_stage\":"+std::to_string(bank)+
                        ",\"source_pending\":"+(session && session->pending?std::string("true"):std::string("false"))+
                        ",\"pending_source\":"+std::to_string(session?session->shared->source_sequence:0)+
                        ",\"bank_work_stage\":"+std::to_string(startup.bank_work_stage)+
                        ",\"capture_consumers\":"+std::to_string(session?session->capture_consumers:0));
            }
            frames.erase(segment.evaluation);return;
        }
        session->CaptureInputs(queue,segment);
    } else if(session && session->pending && session->shared->source_sequence==segment.evaluation)session->Boundary(queue,segment);
}
inline void Finish() { if(session) for(unsigned i=0;i<lane_count;++i) SetEvent(session->lanes[i].closing); }
inline void StopManaged() { if(session && stop_managed) { session->CompleteReturn(); Finish(); stop_managed(*session); } }
}
