#include "d3d12_action_hook_state.hpp"
#include <algorithm>

namespace twinmeleon
{
d3d12_jitter_command_api d3d12_jitter_commands() noexcept
{
    return {{original_resource_barrier,original_set_pipeline_state,original_set_descriptor_heaps,
        original_set_compute_root_signature,original_set_compute_root_descriptor_table,
        original_set_compute_root_constants,original_dispatch,original_copy_buffer_region},
        original_copy_buffer_region,original_copy_resource};
}
std::uint64_t d3d12_action_recorder::jitter_shader_identity_locked(ID3D12GraphicsCommandList *&list)
{
    ++jitter_events_;
    if(state_.load(std::memory_order_acquire)==discovery_capture_state::recording ||
        state_.load(std::memory_order_acquire)==discovery_capture_state::armed) return 0;
    auto *state=runtime_restore_state_locked(list,false);
    if(!state)
        for(auto &candidate:runtime_command_states_)
            if(candidate.native_command_list==list) { state=&candidate; list=candidate.command_list; break; }
    if(!state || !state->pipeline_state) { ++jitter_state_misses_; return 0; }
    std::scoped_lock descriptor_lock(descriptor_mutex_);
    const auto *feature=pipeline_feature_locked(state->pipeline_state.Get());
    if(!feature || !feature->shader_hash) { ++jitter_shader_misses_; return 0; }
    return feature->shader_hash;
}
void d3d12_action_recorder::observe_jitter_binding(ID3D12GraphicsCommandList *list,
    UINT stage, UINT slot, ID3D12Resource *buffer, UINT64 offset, UINT bytes)
{
    // Original command trampolines can still pass through ReShade's event
    // layer. Own composition runs with this existing thread-local marker;
    // check it before taking the recorder mutex to avoid recursive observation.
    if(suppress_device_observation || !jitter_enabled() || !observation_enabled_.load(std::memory_order_acquire)) return;
    std::scoped_lock lock(mutex_);
    const scoped_device_observation_suppression suppress_own_objects;
    const auto identity=jitter_shader_identity_locked(list);
    if(!identity) return; // An unresolved identity cannot be persisted as a locator.
    UINT observed_state=UINT_MAX;
    if(auto *restore=runtime_restore_state_locked(list,false))
        for(const auto &value:restore->buffer_states)
            if(value.first==buffer) { observed_state=value.second; break; }
    runtime_jitter_source_.observe_binding(list,generic_dxgi_present_calls_,
        {stage,slot,0,bytes,0,identity},buffer,offset,d3d12_jitter_commands(),observed_state);
}
void d3d12_action_recorder::observe_jitter_values(ID3D12GraphicsCommandList *list,
    UINT stage, UINT slot, std::span<const std::byte> values)
{
    if(suppress_device_observation || !jitter_enabled() || !observation_enabled_.load(std::memory_order_acquire)) return;
    std::scoped_lock lock(mutex_);
    const scoped_device_observation_suppression suppress_own_objects;
    const auto identity=jitter_shader_identity_locked(list);
    if(!identity) return;
    runtime_jitter_source_.observe_values(list,generic_dxgi_present_calls_,
        {stage,slot,0,static_cast<UINT>(values.size()),0,identity},values,d3d12_jitter_commands());
}
void d3d12_action_recorder::set_jitter_preset(const std::wstring &path)
{ std::scoped_lock lock(mutex_); runtime_jitter_source_.set_preset(path); }
void d3d12_action_recorder::set_jitter_enabled(bool value)
{
    std::scoped_lock lock(mutex_);
    runtime_jitter_source_.set_enabled(value);
    jitter_feature_enabled_.store(value,std::memory_order_release);
}
void d3d12_action_recorder::save_jitter_for_preset(const std::wstring &path)
{ std::scoped_lock lock(mutex_); runtime_jitter_source_.save_for_preset(path); }
bool d3d12_action_recorder::calibrate_jitter()
{ std::scoped_lock lock(mutex_); return runtime_jitter_source_.request_calibration(); }
std::string d3d12_action_recorder::jitter_status()
{ std::scoped_lock lock(mutex_); return runtime_jitter_source_.status(); }
std::string d3d12_action_recorder::jitter_diagnostics()
{
    std::scoped_lock lock(mutex_);
    return "DX12 constant observation: events="+std::to_string(jitter_events_)+
        ", state_misses="+std::to_string(jitter_state_misses_)+
        ", shader_misses="+std::to_string(jitter_shader_misses_)+"; "+runtime_jitter_source_.diagnostics();
}
bool d3d12_action_recorder::jitter_calibrating()
{ std::scoped_lock lock(mutex_); return runtime_jitter_source_.busy(); }
}
