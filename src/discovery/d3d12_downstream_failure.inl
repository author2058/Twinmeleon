// Included in State. No per-call history or resource-table scan is needed:
// this snapshot reads existing state once, at the first failure of the device.
void fail(const std::string &message) {
    failure_context::stopped.store(true,std::memory_order_release);
    if (!failure.empty()) return;
    failure = message;
    void* callers[24]{};
    const auto caller_count=CaptureStackBackTrace(0,24,callers,nullptr);
    std::ostringstream snapshot;
    snapshot<<"{\"event\":\"postfx_first_failure\",\"source\":"<<source
        <<",\"serial\":"<<serial<<",\"epoch\":"<<epoch<<",\"branch\":"<<branch
        <<",\"host_lane\":"<<work().host_lane<<",\"operation\":"<<failure_context::Quote(operation)
        <<",\"error\":"<<failure_context::Quote(failure)<<failure_context::Fields()
        <<",\"seed_resource\":"<<reinterpret_cast<uintptr_t>(seed)
        <<",\"failed_resource\":"<<reinterpret_cast<uintptr_t>(failed_resource)
        <<",\"resources\":"<<work().images.size()<<",\"draws\":"<<work().draws
        <<",\"dispatches\":"<<work().dispatches<<",\"copies\":"<<work().copies
        <<",\"indirects\":"<<work().indirects<<",\"clears\":"<<work().clears<<",\"seeds\":"<<seed_points.size()
        <<",\"seed_registry\":"<<seed_registry<<",\"seed_catalog\":"<<seed_catalog
        <<",\"private_lists\":"<<lists.size()<<",\"retained_frames\":"<<retired.size()
        <<",\"last_queue\":"<<reinterpret_cast<uintptr_t>(queue.Get())
        <<",\"fence\":"<<reinterpret_cast<uintptr_t>(finished.Get());
    // These are owned COM objects, never a query on failed_resource (which may
    // already be retired). UINT64_MAX is recorded verbatim, not called idle.
    if(finished)snapshot<<",\"fence_completed\":"<<finished->GetCompletedValue();
    if(device)snapshot<<",\"device_removed\":"<<static_cast<unsigned>(device->GetDeviceRemovedReason());
    // Heap queries and catalog traversal happen only after the first fault.
    UINT64 cpu_descriptor_heaps=0,cpu_descriptor_slots=0;
    for(const auto& [key,entry]:table_backings)if(const auto backing=entry.lock();backing && backing->original) {
        ++cpu_descriptor_heaps;cpu_descriptor_slots+=backing->original->GetDesc().NumDescriptors;
    }
    snapshot<<",\"cached_tables\":"<<table_cache.size()<<",\"binding_cache\":"<<binding_cache.size()
        <<",\"cpu_descriptor_heaps\":"<<cpu_descriptor_heaps<<",\"cpu_descriptor_slots\":"<<cpu_descriptor_slots
        <<",\"descriptor_pages\":"<<descriptor_arena.size();
    snapshot<<",\"command_contexts\":"<<contexts.size()<<",\"capture_snapshots\":[";
    for(unsigned type=0;type<4;++type) {
        if(type)snapshot<<',';
        snapshot<<"{\"type\":"<<type<<",\"created\":"<<failure_context::capture_descriptor_created[type].load(std::memory_order_relaxed)
            <<",\"live\":"<<failure_context::capture_descriptor_live[type].load(std::memory_order_relaxed)<<'}';
    }
    snapshot<<"],\"snapshot_pool_heaps\":[";
    for(unsigned type=0;type<4;++type) {
        if(type)snapshot<<',';
        snapshot<<"{\"type\":"<<type<<",\"created\":"<<failure_context::capture_pool_created[type].load(std::memory_order_relaxed)
            <<",\"live\":"<<failure_context::capture_pool_live[type].load(std::memory_order_relaxed)<<'}';
    }
    snapshot<<"],\"native_resets\":"<<failure_context::capture_native_resets.load(std::memory_order_relaxed)
        <<",\"capture_resets\":"<<failure_context::capture_recording_resets.load(std::memory_order_relaxed);
    const auto known=states.find(failed_resource);
    if(known!=states.end())snapshot<<",\"known_resource_state\":"<<static_cast<unsigned>(known->second);
    const auto image=work().images.find(failed_resource);
    if(image!=work().images.end() && image->second.read()) {
        const auto shape=image->second.read()->GetDesc();
        snapshot<<",\"private_resource\":{\"address\":"<<reinterpret_cast<uintptr_t>(image->second.read())
            <<",\"width\":"<<shape.Width<<",\"height\":"<<shape.Height<<",\"format\":"<<shape.Format
            <<",\"flags\":"<<shape.Flags<<",\"mips\":"<<shape.MipLevels<<",\"samples\":"<<shape.SampleDesc.Count
            <<",\"state\":"<<static_cast<unsigned>(image->second.current_state(0))<<'}';
    }
    snapshot<<",\"seed_state\":"<<static_cast<unsigned>(seed_state)
        <<",\"action\":\"stop_private_replay_preserve_native\",\"retry\":false"
        <<",\"callers\":"<<diagnostic_stack(callers,caller_count)<<'}';
    logging::Checkpoint(logging::Level::error,snapshot.str());
    if (!directory.empty()) {
        std::ofstream file(directory / "failure.json",std::ios::binary);
        file<<snapshot.str()<<'\n';
    }
    OutputDebugStringA(("Twinmeleon downstream replay: " + failure + "\n").c_str());
    release_manual_capture();
}
