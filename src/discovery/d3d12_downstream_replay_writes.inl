void write_immediate(ID3D12GraphicsCommandList* list,UINT count,
    const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER* parameters,const D3D12_WRITEBUFFERIMMEDIATE_MODE* modes) noexcept {
    invoke_branches([&](State& s) {
        if(!running(s))return;
        s.operation="WriteBufferImmediate";
        // Apply preceding transitions before writing an existing private
        // buffer. Unrelated marker/control buffers are never written twice.
        bool flushed=false;
        const auto map=[&](D3D12_GPU_VIRTUAL_ADDRESS address) {
            for(const auto& [resource,image]:s.work().images) {
                (void)resource;
                if(image.epoch!=s.epoch || image.forgotten)continue;
                const auto destination=image.immediate_range.map(address);
                if(!destination)continue;
                (void)image.writable();
                if(!flushed){flush_private_barriers(s,list);flushed=true;}
                return destination;
            }
            return D3D12_GPU_VIRTUAL_ADDRESS{};
        };
        if(d3d12_replay_writes::Immediate(list,count,parameters,modes,map))touch(s,list);
    });
}

void clear_float(ID3D12GraphicsCommandList* list,D3D12_CPU_DESCRIPTOR_HANDLE target,
    ID3D12Resource* resource,const FLOAT* values,UINT count,const D3D12_RECT* rects) noexcept {
    invoke_branches([&](State& s) {
        if(!running(s))return;
        const auto original=native(resource);
        if(!owns(s,original.Get()))return;
        s.operation="ClearUnorderedAccessViewFloat";
        const auto& v=lookup(s,target);
        if(v.kind!=3 || v.resource!=original.Get())
            throw std::runtime_error("ClearUnorderedAccessViewFloat resource and UAV descriptor differ");
        flush_private_barriers(s,list);
        clone(s,list,v.resource,private_entry_state(s,v.resource),&v.writes());
        Drawing draw=drawing(s);
        ensure_heap(s,draw.shader,draw.shader_offset,D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,1,true);
        ensure_heap(s,draw.render,draw.render_offset,D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,1);
        d3d12_replay_writes::FloatClear(native(s.device.Get()).Get(),native(list).Get(),
            native(mapped_write(s,v.resource)).Get(),native(mapped_write(s,v.counter)).Get(),v.implicit?nullptr:&v.uav,
            native(draw.shader.Get()).Get(),draw.shader_offset,native(draw.render.Get()).Get(),draw.render_offset,
            values,count,rects);
        restore(list,s.contexts[list]);
        s.work().drawings.push_back(std::move(draw));++s.work().clears;touch(s,list);
    });
}
