// Included inside downstream_replay's implementation namespace. This runs only
// at an actual missing-root failure; it never guesses a layout or changes work.
void report_missing_root(State& s,const Context& context,bool compute,d3d12_root_signature_layout::status layout_status) {
    if(s.directory.empty())return;
    ComPtr<ID3DBlob> cached;
    const auto status=context.program_source?context.program_source->GetCachedBlob(&cached):E_NOINTERFACE;
    if(SUCCEEDED(status) && cached) {
        std::ofstream file(s.directory/"unknown-pipeline.bin",std::ios::binary);
        file.write(static_cast<const char*>(cached->GetBufferPointer()),cached->GetBufferSize());
    }
    std::string heaps="[";
    for(auto* heap:context.native_heaps) {
        if(heaps.size()>1)heaps+=',';
        const auto desc=heap->GetDesc();unsigned known=0,dependent=0;
        const auto start=heap->GetCPUDescriptorHandleForHeapStart().ptr;
        const auto stride=s.device->GetDescriptorHandleIncrementSize(desc.Type);
        if(desc.Type==D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)for(UINT index=0;index<desc.NumDescriptors;++index) {
            const auto address=start+SIZE_T(index)*stride;
            auto view=s.descriptors.get(address);
            if(!view || view->retired())continue;
            ++known;
            if(auto* resource=view->resource) {
                const auto image=s.branches[s.branch].images.find(resource);
                dependent+=image!=s.branches[s.branch].images.end() && image->second.epoch==s.epoch;
            }
        }
        heaps+="{\"type\":"+std::to_string(desc.Type)+",\"count\":"+std::to_string(desc.NumDescriptors)+
            ",\"known\":"+std::to_string(known)+",\"private_references\":"+std::to_string(dependent)+"}";
    }
    logging::Checkpoint(logging::Level::warn,"{\"event\":\"g3_root_metadata_missing\",\"root\":"+
        std::to_string(reinterpret_cast<uintptr_t>(compute?context.compute_root:context.root))+
        ",\"layout_status\":"+std::to_string(static_cast<unsigned>(layout_status))+
        ",\"cache_status\":"+std::to_string(static_cast<unsigned>(status))+
        ",\"cache_bytes\":"+std::to_string(cached?cached->GetBufferSize():0)+",\"heaps\":"+heaps+"]}");
}
