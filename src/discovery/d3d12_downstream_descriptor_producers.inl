// Producers preserve each native API's immediate CPU version semantics. Only
// retirement takes the exclusive gate; ordinary descriptor writes are parallel.
template<class Action> void invoke_descriptors(Action action) noexcept {
    if((!enabled() && !retain_cpu_metadata.load(std::memory_order_relaxed)) || busy)return;
    busy=true;struct Exit{~Exit(){busy=false;}}exit;
    try {
        auto& s=state();std::shared_lock guard(s.descriptors.gate);
        if(s.done.load(std::memory_order_acquire) && !retain_cpu_metadata.load(std::memory_order_relaxed))return;
        scoped_device_observation_suppression suppressed;
        action(s);
    }catch(const std::runtime_error& error){auto& s=state();std::scoped_lock lock(s.mutex);s.fail(error.what());}
}
void view(ID3D12Device *device,D3D12_CPU_DESCRIPTOR_HANDLE handle,UINT kind,ID3D12Resource *resource,
    ID3D12Resource *counter,const void *description) noexcept {
    ngx_cost::Scope idle_cost(ngx_cost::postfx_idle_metadata,
        !busy && retain_cpu_metadata.load(std::memory_order_relaxed) && !enabled());
    ngx_cost::Scope cost(ngx_cost::replay_view,enabled() && !busy);
    invoke_descriptors([&](State& s) {
        const bool metadata_only=!enabled() || s.done.load(std::memory_order_acquire);
        // A private shader heap must retain its CBV/SRV/UAV entries together;
        // retaining only the first missing SRV would leave neighboring inputs blank.
        if(metadata_only && (kind<1 || kind>3))return;
        ngx_cost::Scope apply_cost(ngx_cost::replay_view_apply);
        View value;value.kind=kind;value.resource=native(resource).Get();value.counter=native(counter).Get();value.implicit=!description;
        // Preserve the existing pipeline fingerprint without consulting possibly
        // retired resources during a later one-time consumer handoff.
        value.content_signature=descriptor_content_signature(kind,resource,counter,description);
        value.lifetime=s.descriptors.lifetime(value.resource);value.counter_lifetime=s.descriptors.lifetime(value.counter);
        if(description)switch(kind) {
        case 1:value.cbv=*static_cast<const D3D12_CONSTANT_BUFFER_VIEW_DESC*>(description);break;
        case 2:value.srv=*static_cast<const D3D12_SHADER_RESOURCE_VIEW_DESC*>(description);break;
        case 3:value.uav=*static_cast<const D3D12_UNORDERED_ACCESS_VIEW_DESC*>(description);break;
        case 4:value.rtv=*static_cast<const D3D12_RENDER_TARGET_VIEW_DESC*>(description);break;
        case 5:value.dsv=*static_cast<const D3D12_DEPTH_STENCIL_VIEW_DESC*>(description);break;
        }
        if(kind<=3 && !metadata_only) {
            ngx_cost::Scope mirror_cost(ngx_cost::replay_view_mirror);
            materialize_shader_descriptor(s,device,value);
        }
        ngx_cost::Scope store_cost(ngx_cost::replay_view_store);
        if(value.resource && (kind==3 || kind==4))value.write_parts=writable_parts(value);
        s.descriptors.set(handle.ptr,std::make_shared<View>(std::move(value)));
    });
}
void copy_views(ID3D12Device *device,UINT destination_count,const D3D12_CPU_DESCRIPTOR_HANDLE *destinations,
    const UINT *destination_sizes,UINT source_count,const D3D12_CPU_DESCRIPTOR_HANDLE *sources,
    const UINT *source_sizes,D3D12_DESCRIPTOR_HEAP_TYPE type) noexcept {
    if(type==D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER)return;
    ngx_cost::Scope idle_cost(ngx_cost::postfx_idle_metadata,
        !busy && retain_cpu_metadata.load(std::memory_order_relaxed) && !enabled());
    ngx_cost::Scope cost(ngx_cost::replay_copy_views,enabled() && !busy);
    invoke_descriptors([&](State& s) {
        if((!enabled() || s.done.load(std::memory_order_acquire)) && type!=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)return;
        ngx_cost::Scope apply_cost(ngx_cost::replay_copy_apply);
        const UINT increment=device->GetDescriptorHandleIncrementSize(type);
        UINT di=0,si=0,d=0,r=0;unsigned long long slots=0;
        SIZE_T destination_base=0,source_base=0;
        const bool timing=ngx_cost::Enabled();static thread_local unsigned sampled_slot=0;
        if(type==D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) {
            static thread_local DescriptorStore::Versions::CopyScratch copy_scratch;
            DescriptorStore::Versions::CopyResult copied;
            if(destination_count==1 && source_count==1 &&
                (!destination_sizes || destination_sizes[0]==1) && (!source_sizes || source_sizes[0]==1)) {
                copied=s.descriptors.versions.copy_range(s.descriptors.canonical(destinations[0].ptr),
                    s.descriptors.canonical(sources[0].ptr),1,increment,copy_scratch);
                slots=1;
            }else {
                // Keep the native API scope: sparse single-slot source ranges
                // can still feed one destination page in the same request.
                copied=s.descriptors.versions.copy_batch([&](DescriptorStore::Versions::CopyAddress& address) {
                    while(di<destination_count && si<source_count) {
                        if(d>=(destination_sizes?destination_sizes[di]:1)){++di;d=0;continue;}
                        if(r>=(source_sizes?source_sizes[si]:1)){++si;r=0;continue;}
                        if(!d)destination_base=s.descriptors.canonical(destinations[di].ptr);
                        if(!r)source_base=s.descriptors.canonical(sources[si].ptr);
                        address={source_base+SIZE_T(r)*increment,destination_base+SIZE_T(d)*increment};
                        ++d;++r;++slots;return true;
                    }
                    return false;
                },increment,copy_scratch);
            }
            if(copied.source_missing && s.validation &&
                !s.reported_missing_copy_source.exchange(true,std::memory_order_relaxed))
                logging::Checkpoint(logging::Level::info,"{\"event\":\"g3_missing_copy_source\",\"from\":"+
                    std::to_string(copied.source)+",\"to\":"+std::to_string(copied.destination)+
                    ",\"type\":"+std::to_string(type)+",\"aliases\":"+std::to_string(s.descriptors.aliases.size())+"}");
            if(timing)ngx_cost::counters[ngx_cost::replay_copy_slots].calls.fetch_add(slots,std::memory_order_relaxed);
            return;
        }
        while(di<destination_count && si<source_count) {
            if(d>=(destination_sizes?destination_sizes[di]:1)){++di;d=0;continue;}
            if(r>=(source_sizes?source_sizes[si]:1)){++si;r=0;continue;}
            // Each API range belongs to one heap. Its public/native translation
            // is constant over the range, and the shared gate excludes retirement.
            if(!d)destination_base=s.descriptors.canonical(destinations[di].ptr);
            if(!r)source_base=s.descriptors.canonical(sources[si].ptr);
            const auto to=destination_base+SIZE_T(d)*increment,from=source_base+SIZE_T(r)*increment;
            // replay_copy_apply covers shader batches above. The sampled scalar
            // lookup/target scopes below retain the RTV/DSV recovery path.
            const bool measured=timing && (++sampled_slot&63U)==0;
            ngx_cost::Scope lookup_cost(ngx_cost::replay_copy_lookup_sample64,measured);
            auto value=s.descriptors.versions.get(from);lookup_cost.Stop();
            if(!value && (type==D3D12_DESCRIPTOR_HEAP_TYPE_RTV || type==D3D12_DESCRIPTOR_HEAP_TYPE_DSV))
                if(const auto resolve=render_target_resolver.load(std::memory_order_acquire)) {
                    recovered_render_target recovered;
                    if(resolve(native(device).Get(),D3D12_CPU_DESCRIPTOR_HANDLE{from},type,recovered)) {
                        value=std::make_shared<View>();value->kind=recovered.kind;value->description_known=recovered.description_known;
                        value->resource=native(recovered.resource.Get()).Get();value->rtv=recovered.description;
                        value->dsv=recovered.depth_description;value->implicit=recovered.implicit;
                        value->lifetime=s.descriptors.lifetime(value->resource);
                        value->content_signature=descriptor_content_signature(value->kind,value->resource,nullptr,
                            value->implicit?nullptr:value->kind==4?static_cast<const void*>(&value->rtv):static_cast<const void*>(&value->dsv));
                        if(value->resource && value->kind==4)value->write_parts=writable_parts(*value);
                        s.descriptors.versions.set(from,value);
                        static std::array<std::atomic<unsigned>,6> reports{};
                        if(reports[value->kind].fetch_add(1,std::memory_order_relaxed)<2)
                            logging::Checkpoint(logging::Level::info,"{\"event\":\"postfx_existing_target_recovered\",\"descriptor\":"+
                                std::to_string(from)+",\"resource\":"+std::to_string(reinterpret_cast<uintptr_t>(value->resource))+
                                ",\"kind\":"+std::to_string(value->kind)+",\"description_known\":"+(value->description_known?"true":"false")+
                                ",\"format\":"+std::to_string(value->rtv.Format)+",\"dimension\":"+std::to_string(value->rtv.ViewDimension)+"}");
                    }
                }
            if(!value && (s.validation || type==D3D12_DESCRIPTOR_HEAP_TYPE_RTV || type==D3D12_DESCRIPTOR_HEAP_TYPE_DSV) &&
                !s.reported_missing_copy_source.exchange(true,std::memory_order_relaxed))
                logging::Checkpoint(logging::Level::info,"{\"event\":\"g3_missing_copy_source\",\"from\":"+std::to_string(from)+
                    ",\"to\":"+std::to_string(to)+",\"type\":"+std::to_string(type)+",\"aliases\":"+std::to_string(s.descriptors.aliases.size())+"}");
            ngx_cost::Scope store_cost(ngx_cost::replay_copy_target_sample64,measured);
            s.descriptors.versions.set(to,std::move(value));++d;++r;++slots;
        }
        if(timing)ngx_cost::counters[ngx_cost::replay_copy_slots].calls.fetch_add(slots,std::memory_order_relaxed);
    });
}
