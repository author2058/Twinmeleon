#pragma once
#include "../../../src/discovery/d3d12_downstream_replay.hpp"
#include <shellapi.h>
#include <map>
#include <set>
#include <mutex>

namespace reshade_source {
// Keep an explicit old-route override for comparison and compatibility.
inline bool IndependentSceneEnabled() {
    static const bool requested=[] {
        wchar_t value[4]{};
        const auto size=GetEnvironmentVariableW(L"TWINMELEON_INDEPENDENT_LATE_INPUT",value,4);
        if(!size) {
            int count=0;auto arguments=CommandLineToArgvW(GetCommandLineW(),&count);
            if(!arguments)throw std::runtime_error("Cannot read independent late input launch option");
            bool selected=true;
            for(int i=1;i<count;++i)if(_wcsicmp(arguments[i],L"-TwmnPlayerPipelineInput")==0)selected=false;
            LocalFree(arguments);return selected;
        }
        if(size!=1 || (value[0]!=L'0' && value[0]!=L'1'))
            throw std::runtime_error("TWINMELEON_INDEPENDENT_LATE_INPUT must be 0 or 1");
        return value[0]==L'1';
    }();
    const bool enabled=requested && ngx_source::source_api==12 && (ngx_source::staged_transport || ngx_source::late_input) &&
        twinmeleon::downstream_replay::publishing();
    twinmeleon::downstream_replay::defer_present_finish.store(enabled,std::memory_order_release);
    return enabled;
}
inline std::mutex immediate_mutex;
inline std::map<reshade::api::effect_runtime*,std::set<ID3D12GraphicsCommandList*>> immediate_records;
inline void ObserveIndependentCommands(reshade::api::effect_runtime* runtime) {
    if(!IndependentSceneEnabled() || !continuation::enabled || runtime->get_device()->get_api()!=reshade::api::device_api::d3d12)return;
    auto* commands=reinterpret_cast<ID3D12GraphicsCommandList*>(runtime->get_command_queue()->get_immediate_command_list()->get_native());
    // ReShade's own immediate recording is a public source too. It is not an
    // application-created command list, so ordinary init_list may not see it.
    continuation::Attach(commands);
    std::scoped_lock lock(immediate_mutex);
    if(immediate_records[runtime].insert(commands).second)
        continuation::report("independent_scene_commands",",\"list\":"+std::to_string(reinterpret_cast<uintptr_t>(commands))+",\"source\":\"ReShade immediate command list\"");
}
inline void RetireIndependentCommands(reshade::api::effect_runtime* runtime) {
    std::scoped_lock lock(immediate_mutex);
    if(const auto found=immediate_records.find(runtime);found!=immediate_records.end()) {
        for(auto* commands:found->second)continuation::Detach(commands);
        immediate_records.erase(found);
    }
}
inline bool IndependentScene(reshade::api::effect_runtime* runtime,const Inputs& input,
    twinmeleon::downstream_replay::boundary_frame& frame,bool may_seed,unsigned long long presentation,D3D12_RESOURCE_STATES color_state,
    ID3D12CommandQueue* application_queue=nullptr) {
    twinmeleon::frame_timeline::Scope cost("independent_scene_input");
    if(runtime->get_device()->get_api()!=reshade::api::device_api::d3d12)
        throw std::runtime_error("Independent late input requires D3D12");
    if(!twinmeleon::downstream_replay::publishing())
        throw std::runtime_error("Independent late input requires AudienceGamePostEffects");
    ObserveIndependentCommands(runtime);
    auto* queue=runtime->get_command_queue();if(!application_queue)queue->flush_immediate_command_list();
    ObserveIndependentCommands(runtime); // A flush may rotate its native recording.
    std::string failure;
    const auto native_queue=application_queue?application_queue:reinterpret_cast<ID3D12CommandQueue*>(queue->get_native());
    const auto color=reinterpret_cast<ID3D12Resource*>(input.color.handle);
    bool available=twinmeleon::downstream_replay::scene_boundary(
        native_queue,color,frame,failure);
    if(!failure.empty())throw twinmeleon::downstream_replay::frame_unavailable("Independent late input: "+failure);
    std::shared_ptr<continuation::RecordingObjects> recording;
    auto prepare_recording=[&] {
        if(recording)return;
        auto* immediate=reinterpret_cast<ID3D12GraphicsCommandList*>(queue->get_immediate_command_list()->get_native());
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        ngx_host::Check(native_queue->GetDevice(IID_PPV_ARGS(&device)),"Independent scene device");
        recording=continuation::AcquireRecording(*continuation::Find(immediate),device.Get(),D3D12_COMMAND_LIST_TYPE_DIRECT);
    };
    if(!available && may_seed) {
        // No NGX-derived frame is active. The unmodified native late scene is
        // the actual input of a late consumer; do not manufacture an NGX call.
        const auto source=twinmeleon::downstream_replay::scene_source_bit|presentation;
        prepare_recording();
        auto* commands=recording->list.Get();
        // Native calls do not mark ReShade's immediate list as nonempty. Use
        // the existing owned recording/retirement path, with no CPU GPU wait.
        {
            const twinmeleon::downstream_replay::native_evaluation_scope owned_commands;
            twinmeleon::downstream_replay::seed(commands,color,source,&color_state);
            twinmeleon::downstream_replay::activate_source(source);
            twinmeleon::downstream_replay::resolve_seed(commands,color,source,color_state);
        }
        available=twinmeleon::downstream_replay::scene_boundary(native_queue,color,frame,failure);
        if(!failure.empty())throw twinmeleon::downstream_replay::frame_unavailable("Independent native scene: "+failure);
        static bool reported=false;
        if(available && !reported) {
            const auto bridge=runtime->find_technique("TwinmeleonResources.addonfx","TwinmeleonResourceBindings");
            reported=true;continuation::report("independent_scene_native_seed",",\"presentation\":"+std::to_string(presentation)+
                ",\"source\":"+std::to_string(source)+",\"ngx_evaluation_added\":false,\"player_layout_in_input\":false"+
                ",\"depth_declared\":"+(input.depth_declared?"true":"false")+",\"depth_supplied\":"+(input.depth.handle?"true":"false")+
                ",\"bridge_technique_found\":"+(bridge.handle?"true":"false")+",\"bridge_technique_enabled\":"+
                (bridge.handle && runtime->get_technique_state(bridge)?"true":"false"));
        }
    }
    if(available && frame.replay_mask!=3u) {
        prepare_recording();
        if(!twinmeleon::downstream_replay::snapshot_scene(recording->list.Get(),color,color_state,frame,failure))
            throw twinmeleon::downstream_replay::frame_unavailable("Independent native snapshot: "+failure);
    }
    if(recording) {
        ngx_host::Check(recording->list->Close(),"Independent scene close");
        ID3D12CommandList* initialization[]={recording->list.Get()};
        const twinmeleon::downstream_replay::public_observation_scope owned_submission;
        continuation::SubmitObserved(native_queue,1,initialization);
        continuation::RetainDeferred(native_queue,{recording});
    }
    return available;
}
// Physical ReShade and logical pre-FG presentation share the same input owner.
inline void ProcessScene(reshade::api::effect_runtime* runtime,const Inputs& input,unsigned stage,
    reshade::api::resource_usage state,const char* boundary,bool source_effects,unsigned long long game_frame,
    ID3D12CommandQueue* application_queue=nullptr) {
    twinmeleon::downstream_replay::boundary_frame independent;
    bool bootstrap=false;
    if(IndependentSceneEnabled() && !IndependentScene(runtime,input,independent,
        ngx_source::session && ngx_source::session->has_completed,game_frame,
        state==reshade::api::resource_usage::present?D3D12_RESOURCE_STATE_PRESENT:D3D12_RESOURCE_STATE_RENDER_TARGET,application_queue)) {
        if(ngx_source::session && ngx_source::session->independent_scene_ready)
            throw twinmeleon::downstream_replay::frame_unavailable("Independent late input lost the current game frame after startup: stage="+
                std::to_string(stage)+", game_present="+std::to_string(game_frame)+", "+independent.unavailable);
        bootstrap=true;
    }
    if(independent.epoch && ngx_source::session)ngx_source::session->independent_scene_ready=true;
    Process(runtime,input,Bind(runtime,input),stage,state,boundary,independent.epoch?&independent:nullptr,bootstrap,source_effects,application_queue,game_frame);
}
}
