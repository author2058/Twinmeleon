// Private branches start only where a host actually changed this source.
// Unchanged sides borrow one same-boundary native snapshot instead of replaying.
bool scene_boundary(ID3D12CommandQueue *queue,ID3D12Resource *resource,boundary_frame &frame,std::string &error) noexcept {
    frame={};error.clear();bool available=false;
    invoke([&](State &s) {
        if(!s.failure.empty()){error=s.failure;return;}
        if(!running(s)) {
            frame.unavailable="active="+std::to_string(s.active)+", done="+std::to_string(s.done)+
                ", source="+std::to_string(s.source)+", serial="+std::to_string(s.serial);
            return;
        }
        use_presentation_queue(s,queue);
        const auto target=native(resource);frame.replay_mask=s.demand.mask;
        for(unsigned side=0;side<2;++side) {
            if(!(s.demand.mask&(1u<<side))) {
                frame.surfaces[side]={target,native_state(s,target.Get(),0)};continue;
            }
            const auto found=s.branches[side].images.find(target.Get());
            if(found==s.branches[side].images.end() || found->second.epoch!=s.epoch)
                throw std::runtime_error("Independent scene has not reached current game surface side="+std::to_string(side));
            const auto& image=found->second;
            frame.surfaces[side]=image.publish();
        }
        frame.source=s.source;frame.serial=s.serial+1;frame.epoch=s.epoch;available=true;
    });
    if(!available && error.empty())invoke([&](State &s){error=s.failure;});
    return available;
}
bool snapshot_scene(ID3D12GraphicsCommandList *commands,ID3D12Resource *resource,D3D12_RESOURCE_STATES state,
    boundary_frame &frame,std::string &error) noexcept {
    error.clear();bool recorded=false;
    invoke([&](State &s) {
        if(!s.failure.empty()){error=s.failure;return;}
        if(!running(s) || s.epoch!=frame.epoch || s.source!=frame.source || s.demand.mask!=frame.replay_mask)
            throw std::runtime_error("Native scene snapshot belongs to another boundary");
        const unsigned unchanged=(~s.demand.mask)&3u;
        if(!unchanged){recorded=true;return;}
        const auto target=native(resource);const auto shape=target->GetDesc();
        if(!s.native_scene || !input_probe::SameShape(s.native_scene->GetDesc(),shape)) {
            D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_DEFAULT;
            Check(s.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_COMMON,
                nullptr,IID_PPV_ARGS(&s.native_scene)),"Native scene snapshot texture");++s.private_allocations;
        }
        change(commands,target.Get(),state,D3D12_RESOURCE_STATE_COPY_SOURCE);
        change(commands,s.native_scene.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
        commands->CopyResource(s.native_scene.Get(),target.Get());
        change(commands,s.native_scene.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
        change(commands,target.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,state);
        for(unsigned side=0;side<2;++side)if(unchanged&(1u<<side)) {
            auto& image=s.branches[side].images[target.Get()];
            image.borrow_native(s.native_scene,s.epoch,s.serial+1);
            frame.surfaces[side]=image.publish();
        }
        recorded=true;
    });
    if(!recorded && error.empty())invoke([&](State &s){error=s.failure;});
    return recorded;
}
bool return_scene(ID3D12GraphicsCommandList *commands,ID3D12Resource *resource,const boundary_frame &frame,
    const std::array<ID3D12Resource *,2> &outputs,unsigned mask,std::string &error,bool source_effects) noexcept {
    error.clear();bool recorded=false;
    invoke([&](State &s) {
        if(!s.failure.empty()){error=s.failure;return;}
        if(!running(s) || s.epoch!=frame.epoch || s.source!=frame.source)
            throw std::runtime_error("Independent scene return belongs to another game source");
        const auto target=native(resource);
        for(unsigned side=0;side<2;++side)if(mask&(1u<<side)) {
            auto found=s.branches[side].images.find(target.Get());
            if(found==s.branches[side].images.end() || found->second.epoch!=frame.epoch ||
               found->second.read()!=frame.surfaces[side].resource().Get() ||
               found->second.current_state(0)!=frame.surfaces[side].state())
                throw std::runtime_error("Independent scene return resource/state changed side="+std::to_string(side));
            if(!outputs[side])throw std::runtime_error("Independent scene return has no output");
            auto& destination=found->second;
            const auto writable=acquire_writable(s,commands,destination,target.Get(),D3D12_RESOURCE_STATE_COMMON);
            const auto destination_state=destination.current_state(0);
            change(commands,writable.resource,destination_state,D3D12_RESOURCE_STATE_COPY_DEST);
            change(commands,outputs[side],D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE);
            commands->CopyResource(writable.resource,outputs[side]);
            change(commands,outputs[side],D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON);
            change(commands,writable.resource,D3D12_RESOURCE_STATE_COPY_DEST,destination_state);
            destination.reset_state(destination_state);
            for(UINT part=0;part<subresources(s,target.Get());++part)destination.initialized.insert(part);
            s.branches[side].host_lane=static_cast<int>(side);s.demand.late_outputs(1u<<side);
        }
        // The native FX chain must see each unlaid-out side after player composition.
        // Borrowed native sides allocate only if that chain actually writes them.
        if(source_effects)s.demand.late_outputs(3u);
        recorded=true;
    });
    if(!recorded && error.empty())invoke([&](State &s){error=s.failure;});
    return recorded;
}
