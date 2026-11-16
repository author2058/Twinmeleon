void seed(ID3D12GraphicsCommandList *context,ID3D12Resource *resource,unsigned long long source,
    const D3D12_RESOURCE_STATES *observed) noexcept {
    invoke([&](State &s) {
        if(s.done || !s.failure.empty())return;
        if(!publishing() && GetTickCount64()-s.started<s.after)return;
        if(s.seed_points.contains(source))throw std::runtime_error("Downstream source was declared twice");
        auto input=native(resource);ComPtr<ID3D12Device> device;
        Check(context->GetDevice(IID_PPV_ARGS(&device)),"Downstream source declaration device");
        auto &point=s.seed_points[source];point.original=input;
        point.independent=defer_present_finish.load(std::memory_order_relaxed);
        point.state=observed?*observed:known(s,input.Get());
        D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_DEFAULT;
        const auto shape=input->GetDesc();
        for(unsigned side=0;side<2 && !point.independent;++side) {
            Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_COPY_DEST,
                nullptr,IID_PPV_ARGS(&point.images[side])),"Downstream declared seed texture");
            point.images[side]->SetName(side?L"Twmn.G3.Seed.B":L"Twmn.G3.Seed.A");++s.private_allocations;
        }
    });
}
void activate_source(unsigned long long source) noexcept {
    configure_operation_statistics();
    invoke([&](State &s) {
        if(s.done || !s.failure.empty())return;
        const auto found=s.seed_points.find(source);
        if(found==s.seed_points.end())return;
        while(!s.retired.empty() && s.finished && s.finished->GetCompletedValue()>=s.retired.front().serial) {
            for(auto &draw:s.retired.front().drawings)s.drawing_pool.push_back(std::move(draw));s.retired.pop_front();
        }
        if(!s.active) {
            operation_trace::begin_frame();
            s.lists.clear();if(!s.presentation_transition)s.queue.Reset();s.threads.clear();s.executed_sources.clear();
            for(auto &w:s.branches){w.draws=w.dispatches=w.indirects=w.copies=w.clears=0;w.host_lane=-1;}
        }
        ++s.epoch;s.source_lists.clear();s.pending_private_barriers.clear();s.unmirrored_barrier_lists.clear();s.diagnostic_states.clear();
        s.demand.begin(found->second.independent);
        s.active=true;s.source=source;s.seed=found->second.original.Get();s.seed_state=found->second.state;
        if(source&scene_source_bit)++s.scene_sources;
        s.executed_sources.insert(source);s.operation="activate_submitted_source";
        Check(s.seed->GetDevice(IID_PPV_ARGS(&s.device)),"Downstream execution device");
        for(unsigned side=0;side<2;++side) {
            if(!found->second.images[side])continue;
            auto &image=s.branches[side].images[s.seed];image=Image{};
            image.adopt_owned(found->second.images[side],s.seed_state);image.epoch=s.epoch;image.presentation=s.serial+1;
            const auto shape=s.seed->GetDesc();
            if(shape.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER)
                image.immediate_range={s.seed->GetGPUVirtualAddress(),image.read()->GetGPUVirtualAddress(),shape.Width};
            for(UINT part=0;part<subresources(s,s.seed);++part)image.initialized.insert(part);
        }
    });
}
bool execution_active() noexcept {bool active=false;invoke([&](State &s){active=s.active && !s.done && s.failure.empty() && native_evaluation_depth==0 && s.demand.mask;});return active;}
bool dependent_resource(ID3D12Resource* resource) noexcept {
    bool dependent=false;invoke([&](State &s){if(running(s))for(unsigned side=0;side<2;++side)if(s.demand.mask&(1u<<side)){const auto& branch=s.branches[side];const auto found=branch.images.find(native(resource).Get());dependent|=found!=branch.images.end() && found->second.epoch==s.epoch;}});return dependent;
}
bool dependent_address(D3D12_GPU_VIRTUAL_ADDRESS address) noexcept {
    bool dependent=false;
    invoke([&](State &s){if(running(s))for(unsigned side=0;side<2;++side)if(s.demand.mask&(1u<<side))for(const auto& [resource,image]:s.branches[side].images) {
        if(image.epoch!=s.epoch || image.forgotten || !resource)continue;
        const auto shape=resource->GetDesc();if(shape.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER)continue;
        const auto base=resource->GetGPUVirtualAddress();
        dependent|=address>=base && address-base<shape.Width;
    }});
    return dependent;
}
void begin_commands(ID3D12GraphicsCommandList *list) noexcept {
    invoke([&](State &s){if(running(s)){
        s.contexts.erase(list);s.operation="execution_ordered_commands";
        // Import each original list's actual submitted entry, then apply its
        // native barriers in tape order. An opaque NGX list can change entry
        // states without appearing in the downstream private command tape.
        if(interleaved_commands_depth){s.states.clear();s.substates.clear();}
    }});
}
bool end_commands(ID3D12GraphicsCommandList *list) noexcept {
    bool work=false;invoke([&](State &s){work=s.failure.empty() && (s.lists.contains(list) || s.lists.contains(native(list).Get()));if(!s.failure.empty())s.native_borrows.clear();});return work;
}
