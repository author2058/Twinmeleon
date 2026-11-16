// A failed dispatch reports its actual global bindings. Local root arguments
// remain in shader tables; this evidence does not assume those tables are empty.
void ray_dispatch(ID3D12GraphicsCommandList *list,const D3D12_DISPATCH_RAYS_DESC *description) noexcept {
    invoke([&](State &s) {
        if(!running(s))return;
        if(s.validation || !s.directory.empty()) {
            const auto &context=s.contexts[list];
            auto *recorder=active_recorder.load(std::memory_order_acquire);
            auto layout=recorder?recorder->diagnostic_root_layout(context.compute_root):
                d3d12_root_signature_layout::with_status(d3d12_root_signature_layout::status::unavailable);
            const auto catalog=recorder?recorder->diagnostic_root_catalog_size():std::pair<std::size_t,std::size_t>{};
            d3d12_root_signature_metadata::Metadata public_metadata;
            const bool public_layout=d3d12_root_signature_metadata::Read(context.compute_root,public_metadata);
            if(layout.state()==d3d12_root_signature_layout::status::unavailable && public_layout)layout=public_metadata.tables;
            std::string bindings="[";
            for(const auto &[parameter,gpu]:context.compute_tables) {
                if(bindings.size()>1)bindings+=',';
                D3D12_CPU_DESCRIPTOR_HANDLE cpu{};UINT remaining=0,increment=0;
                D3D12_DESCRIPTOR_HEAP_TYPE type{};
                const bool resolved=d3d12_bound_descriptor_table::resolve(s.device.Get(),context.native_heaps,gpu,cpu,remaining,increment,type);
                UINT known=0,unknown=0,private_views=0;std::string private_resources="[";
                if(resolved && type!=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER)
                    for(size_t range_index=0;range_index<layout.range_count();++range_index) {
                        const auto &range=layout.ranges()[range_index];
                        if(range.parameter_index!=parameter)continue;
                        const auto end=std::min<UINT64>(remaining,range.count==UINT_MAX?remaining:UINT64(range.start)+range.count);
                        for(UINT64 index=range.start;index<end;++index) {
                            const auto address=cpu.ptr+index*increment;
                            auto found=s.descriptors.get(address);
                            if(!found || found->retired()){++unknown;continue;}
                            ++known;bool dependent=false;
                            for(const auto &branch:s.branches) {
                                const auto image=branch.images.find(found->resource);
                                dependent|=image!=branch.images.end() && image->second.epoch==s.epoch;
                            }
                            if(dependent) {
                                ++private_views;if(private_resources.size()>1)private_resources+=',';
                                private_resources+=std::to_string(reinterpret_cast<uintptr_t>(found->resource));
                            }
                        }
                    }
                bindings+="{\"parameter\":"+std::to_string(parameter)+",\"gpu\":"+std::to_string(gpu.ptr)+
                    ",\"resolved\":"+(resolved?"true":"false")+",\"known\":"+std::to_string(known)+
                    ",\"unknown\":"+std::to_string(unknown)+",\"private_views\":"+std::to_string(private_views)+
                    ",\"private_resources\":"+private_resources+"]}";
            }
            const auto seed=s.seed_points.find(s.source);
            logging::Checkpoint(logging::Level::warn,"{\"event\":\"g3_ray_dispatch_boundary\",\"source\":"+
                std::to_string(s.source)+",\"epoch\":"+std::to_string(s.epoch)+",\"serial\":"+std::to_string(s.serial)+
                ",\"seed_pending\":"+(seed!=s.seed_points.end() && !seed->second.initialized?"true":"false")+
                ",\"list\":"+std::to_string(reinterpret_cast<uintptr_t>(list))+
                ",\"root\":"+std::to_string(reinterpret_cast<uintptr_t>(context.compute_root))+
                ",\"root_status\":"+std::to_string(static_cast<unsigned>(layout.state()))+
                ",\"root_catalog_entries\":"+std::to_string(catalog.first)+",\"root_catalog_capacity\":"+std::to_string(catalog.second)+
                ",\"public_root_metadata\":"+(public_layout?"true":"false")+
                ",\"root_srv_parameters\":"+std::to_string(public_metadata.srv_parameters)+
                ",\"root_uav_parameters\":"+std::to_string(public_metadata.uav_parameters)+
                ",\"root_cbv_parameters\":"+std::to_string(public_metadata.cbv_parameters)+
                ",\"binding_layout_available\":"+(layout.state()==d3d12_root_signature_layout::status::complete?"true":"false")+
                ",\"width\":"+std::to_string(description->Width)+",\"height\":"+std::to_string(description->Height)+
                ",\"raygen_address\":"+std::to_string(description->RayGenerationShaderRecord.StartAddress)+
                ",\"raygen_bytes\":"+std::to_string(description->RayGenerationShaderRecord.SizeInBytes)+
                ",\"miss_bytes\":"+std::to_string(description->MissShaderTable.SizeInBytes)+
                ",\"hit_bytes\":"+std::to_string(description->HitGroupTable.SizeInBytes)+
                ",\"callable_bytes\":"+std::to_string(description->CallableShaderTable.SizeInBytes)+
                ",\"global_bindings\":"+bindings+"]}");
        }
        s.skip("DispatchRays");
    });
}
