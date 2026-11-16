// Consumer-owned resource subscriptions are updated only for consumed tables.
// Descriptor writers publish versions without touching these derived indices.
void unwatch_resources(State& s,CachedTable& cached) {
    for(const auto& [resource,slots]:cached.resources) {
        const auto found=s.resource_tables.find(resource);if(found==s.resource_tables.end())continue;
        found->second.erase(&cached);if(found->second.empty())s.resource_tables.erase(found);
    }
}
void refresh_table_slot(State& s,CachedTable& cached,const Context& context,ID3D12GraphicsCommandList* list,UINT i,const std::shared_ptr<View>& published) {
    auto& entry=cached.table;const auto& layout=cached.layout;const auto parameter=entry.parameter;
    const D3D12_CPU_DESCRIPTOR_HANDLE handle{cached.changes->first+SIZE_T(i)*cached.changes->stride};
    const auto value=published;
    if(value)materialize_shader_descriptor(s,s.device.Get(),*value);
    const auto own_previous=entry.views.size()?entry.views[i]:std::shared_ptr<View>{};
    d3d12_replay_table_updates::update_resource_links(cached.resources,i,
        own_previous?own_previous->resource:nullptr,own_previous?own_previous->counter:nullptr,
        value?value->resource:nullptr,value?value->counter:nullptr);
    if(own_previous)for(auto* resource:{own_previous->resource,own_previous->counter}) {
        if(!resource || cached.resources.contains(resource))continue;
        const auto found=s.resource_tables.find(resource);
        if(found!=s.resource_tables.end()) {
            found->second.erase(&cached);if(found->second.empty())s.resource_tables.erase(found);
        }
    }
    if(value)for(auto* resource:{value->resource,value->counter})
        if(resource)s.resource_tables[resource][&cached]=cached.weak_from_this();
    const auto previous=entry.backing->views[i];
    const bool valid=value && value->descriptor;
    if(bool(previous && previous->descriptor)!=valid) {
        if(valid)entry.backing->valid.insert(i);else entry.backing->valid.erase(i);
        entry.backing->ranges_dirty=true;
    }
    const auto detach=[&](ID3D12Resource* resource) {
        if(!resource)return;
        const auto old=entry.backing->resources.find(resource);if(old==entry.backing->resources.end())return;
        old->second.erase(i);if(old->second.empty())entry.backing->resources.erase(old);
    };
    if(previous!=value && previous){detach(previous->resource);detach(previous->counter);}
    if(previous!=value && value) {
        if(value->resource)entry.backing->resources[value->resource].insert(i);
        if(value->counter)entry.backing->resources[value->counter].insert(i);
        if(value->descriptor) {
            const auto target=entry.backing->original->GetCPUDescriptorHandleForHeapStart();
            native(s.device.Get())->CopyDescriptorsSimple(1,{target.ptr+SIZE_T(i)*cached.changes->stride},value->descriptor->cpu(),D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }
    }
    bool declared=false;std::string missing;
    if(cached.program && SUCCEEDED(cached.program->status))for(size_t r=0;r<layout.range_count();++r) {
        const auto& range=layout.ranges()[r];
        if(range.parameter_index!=parameter || range.type!=D3D12_DESCRIPTOR_RANGE_TYPE_SRV || i<range.start ||
            (range.count!=UINT_MAX && UINT64(i)-range.start>=range.count) ||
            !cached.program->Uses(range.shader_register+i-range.start,range.space,range.visibility,2,true))continue;
        if(value && value->kind==2 && !value->retired())continue;
        if(!missing.empty())continue;
        recovered_render_target existing;
        const auto resolver=render_target_resolver.load(std::memory_order_acquire);
        const bool publicly_known=resolver && resolver(native(s.device.Get()).Get(),handle,
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,existing);
        missing="{\"event\":\"g3_missing_shader_descriptor\",\"source\":"+std::to_string(s.source)+
            ",\"list\":"+std::to_string(reinterpret_cast<uintptr_t>(list))+
            ",\"pipeline\":"+std::to_string(reinterpret_cast<uintptr_t>(context.program_source))+
            ",\"parameter\":"+std::to_string(parameter)+",\"offset\":"+std::to_string(i)+
            ",\"table_gpu\":"+std::to_string(cached.gpu)+",\"descriptor_cpu\":"+std::to_string(handle.ptr)+
            ",\"kind\":"+std::to_string(value?value->kind:0)+
            ",\"existing_public_view\":"+(publicly_known?"true":"false")+
            ",\"existing_public_resource\":"+std::to_string(reinterpret_cast<uintptr_t>(existing.resource.Get()))+
            ",\"retired\":"+(value && value->retired()?"true":"false")+"}";
    }
    if(value)declared=layout.classify(parameter,i,static_cast<std::uint8_t>(value->kind))==d3d12_root_signature_layout::slot_match::declared;
    if(declared && (value->kind==2 || value->kind==3)) {
        if(!cached.program || FAILED(cached.program->status)) {
            if(s.validation || retain_cpu_metadata.load(std::memory_order_relaxed)) {
                void* frames[24]{};const auto frame_count=CaptureStackBackTrace(0,24,frames,nullptr);
                logging::Checkpoint(logging::Level::warn,"{\"event\":\"g3_shader_usage_unavailable\",\"source\":"+std::to_string(s.source)+
                    ",\"pipeline\":"+std::to_string(reinterpret_cast<uintptr_t>(context.program_source))+",\"metadata_found\":"+(cached.program?"true":"false")+
                    ",\"hresult\":"+std::to_string(static_cast<unsigned>(cached.program?cached.program->status:E_NOINTERFACE))+
                    ",\"compute\":"+(cached.compute?"true":"false")+",\"callers\":"+diagnostic_stack(frames,frame_count)+"}");
            }
            throw unsupported_operation(std::string("Downstream shader resource usage unavailable; encoding=")+
                (cached.program && cached.program->dxil?"DXIL/PSV0":"DXBC")+"; reflection HRESULT="+
                std::to_string(static_cast<unsigned>(cached.program?cached.program->status:E_NOINTERFACE)));
        }
        bool used=false;
        for(size_t range_index=0;range_index<layout.range_count();++range_index) {
            const auto& range=layout.ranges()[range_index];
            if(range.parameter_index==parameter && range.type==(value->kind==3?D3D12_DESCRIPTOR_RANGE_TYPE_UAV:D3D12_DESCRIPTOR_RANGE_TYPE_SRV) && i>=range.start &&
                (range.count==UINT_MAX || UINT64(i)-range.start<range.count))
                used|=cached.program->Uses(range.shader_register+i-range.start,range.space,range.visibility,value->kind);
        }
        declared=used;
    }
    if(s.validation && s.branch==0 && value && value->kind==3 && !declared && s.reported_uav_reads.insert(value->resource).second)
        logging::Checkpoint(logging::Level::info,"{\"event\":\"g3_undeclared_uav_skipped\",\"source\":"+std::to_string(s.source)+
            ",\"resource\":"+std::to_string(reinterpret_cast<uintptr_t>(value->resource))+
            ",\"parameter\":"+std::to_string(parameter)+",\"offset\":"+std::to_string(i)+"}");
    if(previous!=value)entry.backing->views.set(i,value);
    entry.declared.set(i,declared);
    entry.uavs.set(i,declared && value && value->kind==3);
    if(missing.empty())cached.missing.erase(i);else cached.missing[i]=std::move(missing);
    ++s.table_slots_resolved;
}
void refresh_table(State& s,CachedTable& cached,const Context& context,ID3D12GraphicsCommandList* list) {
    cached.pending.clear();
    s.descriptors.versions.poll(cached.watch,[&](UINT index,const std::shared_ptr<View>& value){cached.pending.emplace_back(index,value);});
    for(const auto& [index,value]:cached.pending) {
        refresh_table_slot(s,cached,context,list,index,value);cached.changes->slots.erase(index);
    }
    for(const auto i:cached.changes->slots)
        refresh_table_slot(s,cached,context,list,i,s.descriptors.get(cached.changes->first+SIZE_T(i)*cached.changes->stride));
    cached.pending.clear();cached.changes->slots.clear();
    cached.table.views=cached.table.backing->views;
    if(cached.table.backing->ranges_dirty) {
        auto& backing=*cached.table.backing;backing.ranges.clear();
        for(const auto slot:backing.valid) {
            if(!backing.ranges.empty() && backing.ranges.back().first+backing.ranges.back().second==slot)++backing.ranges.back().second;
            else backing.ranges.push_back({slot,1});
        }
        backing.ranges_dirty=false;
    }
    cached.table.missing_shader_srv=cached.missing.empty()?std::string{}:cached.missing.begin()->second;
    cached.last_serial=s.serial+1;
}
const std::vector<Table>& tables(State& s,Context& context,ID3D12GraphicsCommandList* list,bool compute=false) {
    ngx_cost::Scope cost(ngx_cost::replay_tables);
    auto& prepared=compute?context.compute_prepared:context.graphics_prepared;
    if(prepared.valid) {
        for(std::size_t i=0;i<prepared.entries.size();++i) {
            auto& entry=*prepared.entries[i];entry.last_serial=s.serial+1;
            refresh_table(s,entry,context,list);
            if(prepared.tables[i].views.identity()!=entry.table.views.identity() ||
                prepared.tables[i].declared.identity()!=entry.table.declared.identity()) {
                const auto offset=prepared.tables[i].offset;
                prepared.tables[i]=entry.table;prepared.tables[i].offset=offset;
            }
        }
        ++s.table_cache_hits;return prepared.tables;
    }
    auto *recorder = active_recorder.load(std::memory_order_acquire);
    if (!recorder) throw std::runtime_error("Downstream descriptor observer is absent");
    const auto layout = recorder->diagnostic_root_layout(compute ? context.compute_root : context.root);
    if (layout.state() != d3d12_root_signature_layout::status::complete) {
        report_missing_root(s,context,compute,layout.state());
        throw unsupported_operation("Downstream root signature layout is unavailable root="+
            std::to_string(reinterpret_cast<uintptr_t>(compute?context.compute_root:context.root))+
            " compute="+std::to_string(compute)+" pipeline="+
            std::to_string(reinterpret_cast<uintptr_t>(context.program_source)));
    }
    auto& result=prepared.tables;result.clear();prepared.entries.clear();prepared.key.clear();
    UINT offset=0;
    for (auto [parameter, gpu] : compute ? context.compute_tables : context.graphics_tables) {
        D3D12_CPU_DESCRIPTOR_HANDLE cpu{}; UINT remaining = 0, increment = 0;
        D3D12_DESCRIPTOR_HEAP_TYPE type{};
        if (!d3d12_bound_descriptor_table::resolve(s.device.Get(),context.native_heaps,gpu,cpu,remaining,increment,type))
            throw std::runtime_error("Downstream GPU descriptor table is outside the currently bound heaps");
        if(s.validation && !s.reported_heap_catalog_disagreement) {
            D3D12_CPU_DESCRIPTOR_HANDLE old_cpu{};UINT old_remaining=0,old_increment=0;D3D12_DESCRIPTOR_HEAP_TYPE old_type{};
            const auto old_found=recorder->diagnostic_descriptor_table(gpu,old_cpu,old_remaining,old_increment,old_type);
            if(!old_found || old_cpu.ptr!=cpu.ptr || old_remaining!=remaining || old_increment!=increment || old_type!=type) {
                logging::Checkpoint(logging::Level::info,"{\"event\":\"g3_bound_heap_catalog_disagreement\",\"source\":"+std::to_string(s.source)+
                    ",\"table_gpu\":"+std::to_string(gpu.ptr)+",\"catalog_cpu\":"+std::to_string(old_cpu.ptr)+
                    ",\"bound_cpu\":"+std::to_string(cpu.ptr)+",\"catalog_remaining\":"+std::to_string(old_remaining)+
                    ",\"bound_remaining\":"+std::to_string(remaining)+"}");
                s.reported_heap_catalog_disagreement=true;
            }
        }
        if (type == D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER) continue;
        UINT count = 0;
        UINT64 declared_count = 0;
        for (size_t i = 0; i < layout.range_count(); ++i) {
            const auto &range = layout.ranges()[i];
            if (range.parameter_index != parameter) continue;
            auto end = range.count == UINT_MAX ? remaining : UINT64(range.start) + range.count;
            declared_count = (std::max)(declared_count, end);
            if(context.program && SUCCEEDED(context.program->status) &&
                (range.type==D3D12_DESCRIPTOR_RANGE_TYPE_SRV || range.type==D3D12_DESCRIPTOR_RANGE_TYPE_UAV))
                end=(std::min)(end,context.program->RequiredDescriptors(range.shader_register,range.count,range.space,range.visibility,
                    range.type==D3D12_DESCRIPTOR_RANGE_TYPE_SRV?2:3,range.start));
            if (end > remaining) {
                std::string usage="[";
                if(context.program)for(const auto &binding:context.program->bindings) {
                    if(usage.size()>1)usage+=',';
                    usage+="{\"first\":"+std::to_string(binding.first)+",\"count\":"+std::to_string(binding.count)+",\"space\":"+std::to_string(binding.space)+",\"kind\":"+std::to_string(binding.kind)+",\"visibility\":"+std::to_string(binding.visibility)+"}";
                }
                logging::Checkpoint(logging::Level::error,"{\"event\":\"g3_descriptor_range_overflow\",\"source\":"+std::to_string(s.source)+
                    ",\"compute\":"+(compute?"true":"false")+",\"root\":"+std::to_string(reinterpret_cast<uintptr_t>(compute?context.compute_root:context.root))+
                    ",\"pipeline\":"+std::to_string(reinterpret_cast<uintptr_t>(context.program_source))+",\"parameter\":"+std::to_string(parameter)+
                    ",\"table_gpu\":"+std::to_string(gpu.ptr)+",\"cpu\":"+std::to_string(cpu.ptr)+",\"remaining\":"+std::to_string(remaining)+
                    ",\"range_start\":"+std::to_string(range.start)+",\"range_count\":"+std::to_string(range.count)+",\"range_type\":"+std::to_string(range.type)+
                    ",\"register\":"+std::to_string(range.shader_register)+",\"space\":"+std::to_string(range.space)+",\"usage\":"+usage+"]}");
                throw std::runtime_error("Downstream descriptor range exceeds its actual heap");
            }
            count = (std::max)(count, static_cast<UINT>(end));
        }
        if(!s.reported_shader_table_extent && count<declared_count) {
            logging::Checkpoint(logging::Level::info,"{\"event\":\"g3_shader_table_extent\",\"source\":"+std::to_string(s.source)+
                ",\"compute\":"+(compute?"true":"false")+",\"parameter\":"+std::to_string(parameter)+
                ",\"root_declared_extent\":"+std::to_string(declared_count)+",\"shader_required_extent\":"+std::to_string(count)+
                ",\"heap_remaining\":"+std::to_string(remaining)+"}");
            s.reported_shader_table_extent=true;
        }
        const State::TableKey key{cpu.ptr,reinterpret_cast<std::uintptr_t>(compute?context.compute_root:context.root),
            reinterpret_cast<std::uintptr_t>(context.program.Get()),parameter,count,increment};
        auto& saved=s.table_cache[key];
        if(!saved) {
            saved=std::make_shared<CachedTable>();saved->gpu=gpu.ptr;saved->compute=compute;s.new_table_cache_entries=true;
            saved->layout=layout;saved->program=context.program;saved->root=compute?context.compute_root:context.root;
            saved->changes=std::make_shared<d3d12_replay_table_updates::Changes>();
            *saved->changes={s.descriptors.canonical(cpu.ptr),count,increment,{}};
            saved->watch=s.descriptors.versions.watch(saved->changes->first,count,increment);
            auto& entry=saved->table;entry.parameter=parameter;entry.declared.resize(count);entry.uavs.resize(count);
            auto& backing=s.table_backings[{cpu.ptr,count,increment}];entry.backing=backing.lock();
            if(!entry.backing) {
                entry.backing=std::make_shared<TableBacking>();entry.backing->id=++s.next_table_backing_id;
                entry.backing->views.resize(count);backing=entry.backing;
                if(count) {
                    failure_context::current.descriptor_type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
                    failure_context::current.descriptor_count=count;
                    failure_context::current.descriptor=cpu.ptr;
                    const auto device=native(s.device.Get());
                    if(!s.cpu_table_heaps || s.cpu_table_heaps->device()!=device.Get())
                        s.cpu_table_heaps=std::make_shared<cpu_table_heaps::Pool>(device.Get());
                    entry.backing->original_lease=s.cpu_table_heaps->acquire(count,Check);
                    entry.backing->original=entry.backing->original_lease->heap;
                }
            }
            for(UINT i=0;i<count;++i)refresh_table_slot(s,*saved,context,list,i,
                s.descriptors.get(saved->changes->first+SIZE_T(i)*increment));
        }
        refresh_table(s,*saved,context,list);
        result.push_back(saved->table);result.back().offset=offset;
        prepared.entries.push_back(saved);prepared.key.push_back(saved->table.backing->id);offset+=count;
    }
    prepared.valid=true;return result;
}
