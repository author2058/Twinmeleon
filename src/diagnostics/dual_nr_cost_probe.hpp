#pragma once
#include <windows.h>
#include <array>
#include <atomic>
#include <chrono>
#include <iomanip>
#include <locale>
#include <sstream>
#include "frame_timeline.hpp"

// 2026-10-11 15:27 Asia/Taipei. Opt-in dual-host CPU/GPU summaries, never per-call logs.
namespace ngx_cost {
enum Metric { capture_ngx, capture_fx, boundary_ngx, boundary_fx, wait_ngx, wait_fx,
    return_wait_ngx, return_wait_fx, compose_gpu_ngx, compose_gpu_fx, host_evaluate,
    host_scene, host_finish, host_menu, host_ui_publish, ui_capture_wait, ui_publish_wait,
    game_present_wait_a, game_present_wait_b, return_record_ngx, return_record_fx,
    host_native_present, host_ui_conversion, source_ack, host_packet_gpu,
    host_additional_finish, host_present_outside_return, source_snapshot,
    source_audience, source_seed, source_additional_returns, source_composition,
    compose_cpu_formats, compose_cpu_descriptors, compose_cpu_commands, host_packet_queue_lag, compose_cpu_init,
    normalized_rebuild, compose_binding_update, compose_slot_allocate,
    host_present_callbacks, host_present_runtime_fx, host_present_gui_dxgi,
    host_present_callbacks_cpu, source_observation_record, source_observation_catalog, source_observation_transfer,
    source_game_present, source_postfx_audience_cpu,
    replay_tables, replay_before_draw, replay_prepare_draw, replay_after_draw,
    replay_view, replay_copy_views, replay_barriers, replay_finish,
    replay_clone, replay_create, replay_copy_slots,
    replay_route_sample64, replay_lock_sample64, legacy_pipeline_blob, legacy_pipeline_blob_skipped,
    source_recording_created, source_recording_reused,
    replay_view_apply, replay_view_mirror, replay_view_store, replay_copy_apply,
    replay_copy_lookup_sample64, replay_copy_target_sample64, replay_copy_index_sample64, replay_copy_notify_sample64,
    source_commit_list, source_commit_list_locked, source_commit_lookup, source_commit_snapshot,
    source_commit_states, source_commit_states_apply, source_commit_items,
    source_input_gpu, source_input_queue_lag, host_input_gpu,
    source_binding_reset,source_binding_copy,source_binding_restore,source_prefix_diagnostic,
    postfx_idle_metadata,
    capture_present, boundary_present, wait_present, return_wait_present,
    compose_gpu_present, return_record_present,
    input_reuse_wait_ngx, input_reuse_wait_present, input_reuse_wait_fx, count };
inline constexpr const char* names[] = {"capture_ngx", "capture_fx", "boundary_ngx", "boundary_fx", "wait_ngx", "wait_fx",
    "return_wait_ngx", "return_wait_fx", "compose_gpu_ngx", "compose_gpu_fx", "host_evaluate",
    "host_scene", "host_finish", "host_menu", "host_ui_publish", "ui_capture_wait", "ui_publish_wait",
    "game_present_wait_a", "game_present_wait_b", "return_record_ngx", "return_record_fx",
    "host_native_present", "host_ui_conversion", "source_ack", "host_packet_gpu",
    "host_additional_finish", "host_present_outside_return", "source_snapshot",
    "source_audience", "source_seed", "source_additional_returns", "source_composition",
    "compose_cpu_formats", "compose_cpu_descriptors", "compose_cpu_commands", "host_packet_queue_lag", "compose_cpu_init",
    "normalized_rebuild", "compose_binding_update", "compose_slot_allocate",
    "host_present_callbacks", "host_present_runtime_fx", "host_present_gui_dxgi",
    "host_present_callbacks_cpu", "source_observation_record", "source_observation_catalog", "source_observation_transfer",
    "source_game_present", "source_postfx_audience_cpu",
    "replay_tables", "replay_before_draw", "replay_prepare_draw", "replay_after_draw",
    "replay_view", "replay_copy_views", "replay_barriers", "replay_finish",
    "replay_clone", "replay_create", "replay_copy_slots",
    "replay_route_sample64", "replay_lock_sample64", "legacy_pipeline_blob", "legacy_pipeline_blob_skipped",
    "source_recording_created", "source_recording_reused",
    "replay_view_apply", "replay_view_mirror", "replay_view_store", "replay_copy_apply",
    "replay_copy_lookup_sample64", "replay_copy_target_sample64", "replay_copy_index_sample64", "replay_copy_notify_sample64",
    "source_commit_list", "source_commit_list_locked", "source_commit_lookup", "source_commit_snapshot",
    "source_commit_states", "source_commit_states_apply", "source_commit_items",
    "source_input_gpu", "source_input_queue_lag", "host_input_gpu",
    "source_binding_reset","source_binding_copy","source_binding_restore","source_prefix_diagnostic",
    "postfx_idle_metadata",
    "capture_present", "boundary_present", "wait_present", "return_wait_present",
    "compose_gpu_present", "return_record_present",
    "input_reuse_wait_ngx", "input_reuse_wait_present", "input_reuse_wait_fx"};
static_assert(std::size(names)==count);
struct Counter { std::atomic<unsigned long long> calls{0}, nanoseconds{0}; };
inline std::array<Counter,count> counters;
inline std::atomic<std::string(*)()> callback_summary{nullptr};
inline bool Enabled() {
    static const bool enabled=[] { wchar_t value[2]{};const bool result=GetEnvironmentVariableW(L"TWINMELEON_NGX_COST_PROBE",value,2)==1 && value[0]==L'1';twinmeleon::frame_timeline::Configure(result);return result; }();
    return enabled;
}
inline void Add(Metric metric,unsigned long long nanoseconds) {
    counters[metric].nanoseconds.fetch_add(nanoseconds,std::memory_order_relaxed);
    counters[metric].calls.fetch_add(1,std::memory_order_relaxed);
}
class Scope {
    Metric metric_;bool active_;std::chrono::steady_clock::time_point started_;
    twinmeleon::frame_timeline::Stamp timeline_;
public:
    explicit Scope(Metric metric,bool active=true):metric_(metric),active_(active && Enabled()) {
        if(active_){started_=std::chrono::steady_clock::now();if(metric<replay_tables || metric>=capture_present)timeline_=twinmeleon::frame_timeline::Begin();}
    }
    void Stop(){if(active_){Add(metric_,std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started_).count());twinmeleon::frame_timeline::End(timeline_,names[metric_]);active_=false;}}
    ~Scope(){Stop();}
};
inline std::string Summary(const char* actor) {
    if(!Enabled())return {};
    static std::atomic<unsigned long long> previous{GetTickCount64()};
    static std::atomic<unsigned> emitted{0};
    const auto now=GetTickCount64();auto then=previous.load();
    if(now-then<5000 || emitted.load()>=50 || !previous.compare_exchange_strong(then,now))return {};
    ++emitted;
    std::ostringstream result;result.imbue(std::locale::classic());result<<std::fixed<<std::setprecision(3);
    result<<",\"actor\":\""<<actor<<"\",\"seconds\":"<<(now-then)/1000.0<<",\"nested\":true,\"metrics\":[";
    bool separator=false;
    for(unsigned i=0;i<count;++i){
        const auto n=counters[i].calls.exchange(0),ns=counters[i].nanoseconds.exchange(0);
        if(!n)continue;if(separator)result<<',';separator=true;
        result<<"{\"name\":\""<<names[i]<<"\",\"calls\":"<<n<<",\"sum_ms\":"<<ns/1000000.0<<",\"mean_ms\":"<<ns/(1000000.0*n)<<'}';
    }
    result<<']';if(const auto callback=callback_summary.load())result<<callback();return result.str();
}
}
