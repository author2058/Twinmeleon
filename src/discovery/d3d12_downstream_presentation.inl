namespace {
// All private submission, scene input and final publication use this owner.
// An observed presentation consumer or owner transition permits a handoff;
// arbitrary game queues still require an explicit synchronization graph.
void use_queue(State& s,ID3D12CommandQueue* queue,bool presentation_consumer=false) {
    if(s.queue.Get()==queue){s.presentation_transition=false;return;}
    const auto target=native(queue);
    if(s.queue) {
        const auto source=native(s.queue.Get());
        if(source.Get()==target.Get()){s.presentation_transition=false;return;}
        if((!native_presentation_depth && !presentation_consumer && !s.presentation_transition) || source->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            target->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT)
            throw std::runtime_error("Downstream private work crosses queues without an observed synchronization graph; producer="+
                std::to_string(reinterpret_cast<uintptr_t>(source.Get()))+", consumer="+
                std::to_string(reinterpret_cast<uintptr_t>(target.Get()))+", producer_type="+std::to_string(source->GetDesc().Type)+
                ", consumer_type="+std::to_string(target->GetDesc().Type)+", presentation_depth="+std::to_string(native_presentation_depth)+
                ", presentation_consumer="+std::to_string(presentation_consumer)+", owner_transition="+std::to_string(s.presentation_transition));
        if(!s.presentation_handoff)Check(s.device->CreateFence(0,D3D12_FENCE_FLAG_NONE,
            IID_PPV_ARGS(&s.presentation_handoff)),"Downstream presentation handoff fence");
        const auto value=++s.presentation_handoff_value;
        Check(source->Signal(s.presentation_handoff.Get(),value),"Downstream presentation producer signal");
        Check(target->Wait(s.presentation_handoff.Get(),value),"Downstream presentation consumer wait");
        static std::atomic<bool> reported=false;
        if(!reported.exchange(true))logging::Checkpoint(logging::Level::info,
            "{\"event\":\"postfx_presentation_queue_handoff\",\"source\":"+std::to_string(s.source)+
            ",\"producer_queue\":"+std::to_string(reinterpret_cast<uintptr_t>(source.Get()))+
            ",\"consumer_queue\":"+std::to_string(reinterpret_cast<uintptr_t>(target.Get()))+
            ",\"fence_value\":"+std::to_string(value)+",\"cpu_wait\":false}");
    }
    s.queue=queue;s.presentation_transition=false;
}
// FG may present on a worker after the application's Present call. These two
// explicit consumer boundaries therefore do not depend on thread-local scope.
void use_presentation_queue(State& s,ID3D12CommandQueue* queue){use_queue(s,queue,true);}
void retire_private_frame(State& s,ID3D12CommandQueue* queue) {
    if(queue) {
        if(!s.finished)Check(s.device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&s.finished)),"Downstream lifetime fence");
        Check(queue->Signal(s.finished.Get(),s.serial),"Downstream lifetime signal");
    }
    State::Retired retirement;retirement.serial=s.serial;
    for(auto& work:s.branches) {
        for(auto& drawing:work.drawings)retirement.drawings.push_back(std::move(drawing));work.drawings.clear();
        for(auto it=work.images.begin();it!=work.images.end();) {
            if(it->second.presentation==s.serial)retirement.images.push_back(it->second.retain());
            if(it->second.forgotten)it=work.images.erase(it);else ++it;
        }
    }
    for(const auto source:s.executed_sources)for(const auto& image:s.seed_points.at(source).images)retirement.images.push_back(image);
    for(const auto source:s.executed_sources)s.seed_points.erase(source);s.executed_sources.clear();
    s.retired.push_back(std::move(retirement));
}
void discard_private_frame(State& s) {
    if(s.active){++s.serial;retire_private_frame(s,s.queue.Get());s.active=false;}
    // Pending sources belong to the outgoing session/owner too. A delayed
    // native tape must not reactivate them after its hosts have been retired.
    s.seed_points.clear();s.published={};s.lists.clear();s.source_lists.clear();
    s.pending_private_barriers.clear();s.unmirrored_barrier_lists.clear();
}
}
