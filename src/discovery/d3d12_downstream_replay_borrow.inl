D3D12_RESOURCE_STATES native_state(State &s,ID3D12Resource *resource,UINT part) {
    if(const auto found=s.native_borrow_indices.find({resource,part});found!=s.native_borrow_indices.end())
        return s.native_borrows[found->second].after;
    if(interleaved_commands_depth) {
        if(const auto parts=s.substates.find(resource);parts!=s.substates.end())
            if(const auto found=parts->second.find(part);found!=parts->second.end())return found->second;
        if(const auto found=s.states.find(resource);found!=s.states.end())return found->second;
    }
    D3D12_RESOURCE_STATES result{};const auto resolve=submitted_state_resolver.load(std::memory_order_acquire);
    if(!resolve || !resolve(resource,part,&result)) {
        s.failed_resource=resource;
        const auto shape=resource->GetDesc();D3D12_HEAP_PROPERTIES heap{};D3D12_HEAP_FLAGS flags{};
        const auto heap_status=resource->GetHeapProperties(&heap,&flags);
        throw std::runtime_error("Downstream original input has no submitted resource state resource="+
            std::to_string(reinterpret_cast<uintptr_t>(resource))+" part="+std::to_string(part)+
            " dimension="+std::to_string(shape.Dimension)+" width="+std::to_string(shape.Width)+
            " height="+std::to_string(shape.Height)+" arrays="+std::to_string(shape.DepthOrArraySize)+
            " mips="+std::to_string(shape.MipLevels)+" format="+std::to_string(shape.Format)+
            " resource_flags="+std::to_string(shape.Flags)+" heap_status="+std::to_string(static_cast<UINT>(heap_status))+
            " heap_type="+std::to_string(heap.Type)+" cpu_page="+std::to_string(heap.CPUPageProperty)+
            " memory_pool="+std::to_string(heap.MemoryPoolPreference)+" heap_flags="+std::to_string(flags)+
            " interleaved="+std::to_string(interleaved_commands_depth));
    }
    return result;
}
bool native_common_shader_read(State &s,ID3D12Resource* resource,const D3D12_RESOURCE_DESC& shape) {
    // COMMON shader reads promote implicitly, including ordinary textures.
    // Depth/stencil resources do not support this D3D12 promotion contract.
    if(shape.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)return false;
    const auto borrowed=s.native_borrow_indices.lower_bound({resource,0});
    if(borrowed!=s.native_borrow_indices.end() && borrowed->first.first==resource)return false;
    if(interleaved_commands_depth) {
        const auto parts=s.substates.find(resource);
        if(parts!=s.substates.end() && !parts->second.empty())return false;
        if(const auto base=s.states.find(resource);base!=s.states.end())return base->second==D3D12_RESOURCE_STATE_COMMON;
    }
    D3D12_RESOURCE_STATES value{};
    const auto uniform=uniform_submitted_state_resolver.load(std::memory_order_acquire);
    return uniform && uniform(resource,&value) && value==D3D12_RESOURCE_STATE_COMMON;
}
void borrow(State &s,ID3D12GraphicsCommandList *list,ID3D12Resource *resource,UINT part,D3D12_RESOURCE_STATES required) {
    if(owns(s,resource))return;
    const auto before=native_state(s,resource,part);
    if((before&required)==required)return;
    d3d12_replay_resource_parts::transition(list,resource,part,before,required);
    if(const auto found=s.native_borrow_indices.find({resource,part});found!=s.native_borrow_indices.end()) {
        s.native_borrows[found->second].after=required;return;
    }
    s.native_borrow_indices.emplace(std::make_pair(resource,part),s.native_borrows.size());
    s.native_borrows.push_back({resource,part,before,required});
}
void clear_native_borrows(State &s) {
    s.native_borrow_indices.clear();
    s.native_borrows.clear();
}
void release_borrows(State &s,ID3D12GraphicsCommandList *list) {
    for(auto it=s.native_borrows.rbegin();it!=s.native_borrows.rend();++it)
        d3d12_replay_resource_parts::transition(list,it->resource.Get(),it->part,it->after,it->before);
    clear_native_borrows(s);
}
