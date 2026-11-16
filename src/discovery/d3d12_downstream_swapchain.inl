namespace {
void forget_resource_metadata(State& s,ID3D12Resource* key) {
    s.states.erase(key);s.substates.erase(key);s.enhanced_layouts.forget(key);
    s.descriptors.forget(key);
    if(const auto found=s.resource_tables.find(key);found!=s.resource_tables.end()) {
        for(const auto& [identity,weak]:found->second)if(auto cached=weak.lock())
            if(const auto slots=cached->resources.find(key);slots!=cached->resources.end())
                cached->changes->slots.insert(slots->second.begin(),slots->second.end());
    }
    s.state_observations.erase(key);s.nested_observations.erase(key);
    for(auto& work:s.branches)if(auto found=work.images.find(key);found!=work.images.end())found->second.forgotten=true;
}
}
void forget(ID3D12Resource* resource) noexcept {
    invoke([&](State& s){forget_resource_metadata(s,native(resource).Get());},true);
}
std::string retire_swapchain_buffers(std::span<ID3D12Resource* const> buffers) {
    auto* existing=initialized_state.load(std::memory_order_acquire);
    if(!existing || buffers.empty())return {};
    if(busy)return "Cannot retire swap-chain buffers inside a replay callback.";
    busy=true;struct Leave{~Leave(){busy=false;}}leave;
    // This is a presentation lifecycle boundary, never a per-frame scan.
    std::vector<ComPtr<ID3D12Resource>> keep;
    std::set<ID3D12Resource*> keys;
    for(auto* buffer:buffers)if(buffer){keep.push_back(native(buffer));keys.insert(keep.back().Get());}
    const auto matches=[&](ID3D12Resource* resource){return keys.contains(resource);};
    auto& s=*existing;std::unique_lock lock(s.mutex);
    bool affected=false;
    for(const auto& [source,point]:s.seed_points)affected|=matches(point.original.Get());
    for(const auto& borrow:s.native_borrows)affected|=matches(borrow.resource.Get());
    for(const auto& work:s.branches)for(auto* key:keys)affected|=work.images.contains(key);
    for(const auto& frame:s.retired)for(const auto& image:frame.images)affected|=matches(image.Get());
    for(const auto& image:s.published.surfaces)affected|=matches(image.resource().Get());
    const auto queue=s.queue;const auto serial=s.serial;
    if(affected) {
        // A separate fence must not pre-complete the next published frame's serial.
        ComPtr<ID3D12Fence> retirement;
        const auto actual=native(queue.Get());lock.unlock();
        const auto result=d3d12_replay_retirement::wait(actual.Get(),retirement,1);
        lock.lock();
        if(FAILED(result))return "Swap-chain replay retirement failed; HRESULT="+std::to_string(static_cast<unsigned>(result));
        if(s.queue.Get()!=queue.Get() || s.serial!=serial)return "Replay advanced while swap-chain buffers were retiring.";
    }
    unsigned seeds=0,borrows=0,images=0,retired_images=0;
    bool published=false;
    for(auto it=s.seed_points.begin();it!=s.seed_points.end();) {
        if(!matches(it->second.original.Get())){++it;continue;}
        if(s.source==it->first){s.active=false;s.seed=nullptr;}
        s.executed_sources.erase(it->first);it=s.seed_points.erase(it);++seeds;
    }
    for(auto& work:s.branches)for(auto* key:keys) {
        const auto found=work.images.find(key);if(found==work.images.end())continue;
        for(const auto& image:s.published.surfaces)published|=image.resource().Get()==found->second.read();
        work.images.erase(found);++images;
    }
    for(auto& frame:s.retired)retired_images+=static_cast<unsigned>(std::erase_if(frame.images,[&](const auto& image){return matches(image.Get());}));
    borrows=static_cast<unsigned>(std::erase_if(s.native_borrows,[&](const auto& borrow){return matches(borrow.resource.Get());}));
    if(borrows){s.native_borrow_indices.clear();for(size_t i=0;i<s.native_borrows.size();++i){const auto& borrow=s.native_borrows[i];s.native_borrow_indices.emplace(std::make_pair(borrow.resource.Get(),borrow.part),i);}}
    for(const auto& image:s.published.surfaces)published|=matches(image.resource().Get());
    if(published)s.published={};
    std::erase_if(s.stage_pixels,[&](const auto& image){return matches(image.reference.Get());});
    for(auto* key:keys)forget_resource_metadata(s,key);
    logging::Checkpoint(logging::Level::info,"{\"event\":\"swapchain_replay_references_retired\",\"buffers\":"+std::to_string(keys.size())+
        ",\"pending_sources\":"+std::to_string(seeds)+",\"borrowed_resources\":"+std::to_string(borrows)+
        ",\"private_images\":"+std::to_string(images)+",\"retired_native_images\":"+std::to_string(retired_images)+
        ",\"published_invalidated\":"+(published?"true":"false")+",\"completed_serial\":"+std::to_string(serial)+"}");
    return {};
}
