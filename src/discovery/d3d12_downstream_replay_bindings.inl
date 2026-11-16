// CPU source tables are updated by descriptor-write notifications. Private
// GPU slices stay immutable until their queue fence completes. Cache reuse is
// limited to this frame because the arena can recycle completed older pages.
void prepare_private_descriptors(State& s,Context& context,Drawing& draw,bool compute) {
    const auto& prepared=compute?context.compute_prepared:context.graphics_prepared;
    auto [found_cache,inserted]=s.binding_cache.try_emplace(prepared.key);
    if(inserted)s.new_table_cache_entries=true;
    auto& cache=found_cache->second;cache.last_serial=s.serial+1;
    auto& previous=cache.sides[s.branch];
    auto& bindings=s.descriptor_binding_scratch;bindings.clear();
    // Only resources which actually acquired a private counterpart can change
    // the GPU view. Their reverse slot index replaces a whole-table scan.
    for(UINT table=0;table<draw.tables.size();++table) {
        const auto& source=draw.tables[table];auto& slots=s.descriptor_slot_scratch;slots.clear();
        for(const auto& [resource,image]:s.work().images) {
            if(image.epoch!=s.epoch)continue;
            const auto found=source.backing->resources.find(resource);
            if(found!=source.backing->resources.end())slots.insert(slots.end(),found->second.begin(),found->second.end());
        }
        std::sort(slots.begin(),slots.end());slots.erase(std::unique(slots.begin(),slots.end()),slots.end());
        for(const auto slot:slots)if(const auto& view=source.views[slot];source.declared[slot] && view && !view->retired()) {
            const auto resource=mapped_read(s,view->resource),counter=mapped_read(s,view->counter);
            if(resource!=view->resource || counter!=view->counter)bindings.push_back({table,slot,resource,counter});
        }
    }
    // A private RTV/DSV does not imply different shader inputs. The interleaved
    // draw can retain the exact descriptor heaps/tables used by its native
    // counterpart. An unused bindless slot must not force a private heap.
    if(bindings.empty()){draw.original_bindings=true;return;}
    bool same=previous.frame==s.serial+1 && previous.heap && previous.versions.size()==draw.tables.size() && previous.bindings==bindings;
    if(same)for(std::size_t i=0;i<draw.tables.size();++i)
        same&=previous.versions[i]==draw.tables[i].views.identity();
    if(same){draw.shader=previous.heap;draw.shader_offset=previous.offset;++s.private_descriptor_reuses;return;}
    UINT total=0;for(const auto& table:draw.tables)total+=static_cast<UINT>(table.views.size());
    if(!total)return;
    constexpr auto type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    ensure_heap(s,draw.shader,draw.shader_offset,type,total,true);
    auto device=native(s.device.Get());ComPtr<ID3D12DescriptorHeap> heap;
    heap=draw.shader;
    auto start=heap->GetCPUDescriptorHandleForHeapStart();
    auto actual_start=native(heap.Get())->GetCPUDescriptorHandleForHeapStart();
    const auto stride=device->GetDescriptorHandleIncrementSize(type);
    start.ptr+=SIZE_T(draw.shader_offset)*stride;actual_start.ptr+=SIZE_T(draw.shader_offset)*stride;
    for(const auto& table:draw.tables)if(!table.views.empty()) {
        const auto from=table.backing->original->GetCPUDescriptorHandleForHeapStart();
        for(const auto& [first,count]:table.backing->ranges)
            device->CopyDescriptorsSimple(count,{actual_start.ptr+SIZE_T(table.offset+first)*stride},
                {from.ptr+SIZE_T(first)*stride},type);
    }
    // Patching a private descriptor still goes through the existing facade
    // observation path; ordinary original descriptors use the native bulk copy.
    for(const auto& binding:bindings) {
        const auto& table=draw.tables[binding.table];
        const D3D12_CPU_DESCRIPTOR_HANDLE target{start.ptr+SIZE_T(table.offset+binding.slot)*stride};
        const D3D12_CPU_DESCRIPTOR_HANDLE native_target{actual_start.ptr+SIZE_T(table.offset+binding.slot)*stride};
        create(s,*table.views[binding.slot],target,native_target);
    }
    PrivateDescriptors version;version.heap=heap;version.offset=draw.shader_offset;version.frame=s.serial+1;
    version.bindings=bindings;version.snapshots=draw.tables;
    version.versions.reserve(draw.tables.size());
    for(const auto& table:draw.tables)version.versions.push_back(table.views.identity());
    previous=std::move(version);++s.private_descriptor_versions;
}
void bind_operation_descriptors(State& s,const Context& context,const Drawing& draw,
    ID3D12GraphicsCommandList* list,bool compute) {
    if(draw.original_bindings) {
        list->SetDescriptorHeaps(static_cast<UINT>(context.heaps.size()),context.heaps.data());
        for(auto [parameter,value]:context.graphics_tables)list->SetGraphicsRootDescriptorTable(parameter,value);
        for(auto [parameter,value]:context.compute_tables)list->SetComputeRootDescriptorTable(parameter,value);
        return;
    }
    std::vector<ID3D12DescriptorHeap*> heaps;
    if(draw.shader)heaps.push_back(draw.shader.Get());
    for(auto* heap:context.heaps)if(heap->GetDesc().Type==D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER)heaps.push_back(heap);
    list->SetDescriptorHeaps(static_cast<UINT>(heaps.size()),heaps.data());
    for(const auto& table:draw.tables) {
        if(table.views.empty())continue;
        auto gpu=descriptor_gpu(s,draw.shader.Get(),draw.shader_offset);
        gpu.ptr+=UINT64(table.offset)*s.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        if(compute)list->SetComputeRootDescriptorTable(table.parameter,gpu);
        else list->SetGraphicsRootDescriptorTable(table.parameter,gpu);
    }
    for(auto [parameter,gpu]:compute?context.compute_tables:context.graphics_tables) {
        D3D12_CPU_DESCRIPTOR_HANDLE cpu{};UINT remaining=0,increment=0;D3D12_DESCRIPTOR_HEAP_TYPE type{};
        if(d3d12_bound_descriptor_table::resolve(s.device.Get(),context.native_heaps,gpu,cpu,remaining,increment,type) && type==D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER) {
            if(compute)list->SetComputeRootDescriptorTable(parameter,gpu);
            else list->SetGraphicsRootDescriptorTable(parameter,gpu);
        }
    }
}
