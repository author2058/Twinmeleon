// Included beside configure(). Explicit output resume starts a fresh recording
// after a pause. Retire earlier GPU uses before releasing private resources.
std::string restart_recording() {
    if(busy)return "Cannot restart recording inside a replay callback.";
    busy=true;struct Leave{~Leave(){busy=false;}}leave;
    auto& s=state();
    std::unique_lock lock(s.mutex);
    if(publishing())return "Disable game post-processing replay before retrying.";
    const auto queue=s.queue;
    auto fence=s.finished;
    const auto completed=s.serial;
    // Native descriptor/retirement callbacks must remain able to run while
    // another engine thread submits work needed by this queue's GPU waits.
    lock.unlock();
    const auto retirement_started=GetTickCount64();
    const auto retirement=twinmeleon::d3d12_replay_retirement::wait(queue.Get(),fence,completed+1);
    lock.lock();
    if(FAILED(retirement))return "Previous game effects could not be retired; HRESULT="+
        std::to_string(static_cast<unsigned>(retirement));
    if(publishing() || s.queue.Get()!=queue.Get() || s.serial!=completed)
        return "The graphics runtime changed while previous game effects were retiring.";
    const auto retirement_ms=GetTickCount64()-retirement_started;
    const auto previous=s.failure;
    const auto discarded=s.descriptors.versions.size();
    std::size_t mirror_pools=0;
    {std::scoped_lock pools_lock(s.descriptors.pools_mutex);mirror_pools=s.descriptors.pools.size();}
    s.active=false;s.published={};
    s.contexts.clear();s.lists.clear();s.source_lists.clear();
    s.pending_private_barriers.clear();s.unmirrored_barrier_lists.clear();
    s.branches={};s.native_scene.Reset();s.demand.begin(false);s.retired.clear();s.drawing_pool.clear();s.seed_points.clear();s.executed_sources.clear();
    clear_native_borrows(s);s.descriptor_arena.Clear();
    s.table_cache.clear();s.table_backings.clear();s.cpu_table_heaps.reset();s.binding_cache.clear();s.resource_tables.clear();
    const bool preserve_shader_metadata=retain_cpu_metadata.load(std::memory_order_relaxed);
    if(!preserve_shader_metadata)s.descriptors.clear();
    s.states.clear();s.substates.clear();s.enhanced_layouts.clear();
    s.state_observations.clear();s.nested_observations.clear();s.diagnostic_states.clear();
    s.queue.Reset();s.device.Reset();s.finished.Reset();s.presentation_handoff.Reset();s.presentation_handoff_value=0;s.presentation_transition=false;s.threads.clear();
    s.seed=nullptr;s.branch=0;s.operation="metadata";s.failed_resource=nullptr;
    s.failure_submission_recorded=false;s.failed_boundary_reported=false;s.done=false;
    s.failure.clear();
    failure_context::stopped.store(false,std::memory_order_release);
    logging::Checkpoint(logging::Level::info,
        "{\"event\":\"postfx_recording_restarted\",\"previous_error\":"+
        failure_context::Quote(previous)+",\"previous_descriptor_versions\":"+
        std::to_string(discarded)+",\"descriptor_versions_preserved\":"+(preserve_shader_metadata?"true":"false")+
        ",\"shader_mirror_pools_before_enable\":"+std::to_string(mirror_pools)+
        ",\"previous_completed_frames\":"+std::to_string(s.serial)+",\"retirement_ms\":"+std::to_string(retirement_ms)+"}");
    return {};
}
