// Opt-in, first captured frame only. Readback stays in the existing explicit
// pixel diagnostic; ordinary publishing records no extra GPU operations.
void record_stage_pixels(State& s,ID3D12GraphicsCommandList* list,ID3D12Resource* resource,const char* operation) {
    if(!s.capture_stages || s.directory.empty() || s.capture_count || s.branch || !owns(s,resource))return;
    const auto shape=resource->GetDesc();
    if(shape.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || shape.MipLevels!=1 || shape.DepthOrArraySize!=1 || shape.SampleDesc.Count!=1)return;
    State::StagePixels sample{s.source,operation,reinterpret_cast<uintptr_t>(resource),shape,resource,{},{}};
    const public_observation_scope observation;
    const auto& image=s.work().images.at(resource);
    const auto surface=image.publish();
    sample.shadow.Record(s.device.Get(),list,surface.resource().Get(),surface.state());
    s.stage_pixels.push_back(std::move(sample));
}
void record_stage_references(State& s,ID3D12GraphicsCommandList* list) {
    if(!s.capture_stages || s.directory.empty() || s.capture_count)return;
    const public_observation_scope observation;
    for(auto& sample:s.stage_pixels)if(!sample.original.data)
        sample.original.Record(s.device.Get(),list,sample.reference.Get(),native_state(s,sample.reference.Get(),0));
}
void write_stage_pixels(State& s) {
    std::ofstream log(s.directory/"stages.jsonl",std::ios::binary);
    log.exceptions(std::ios::badbit|std::ios::failbit);
    bool saved_difference=false;
    for(size_t i=0;i<s.stage_pixels.size();++i) {
        auto& sample=s.stage_pixels[i];
        if(!sample.original.data)throw std::runtime_error("Intermediate pixel reference was not recorded after its native operation");
        const auto original=sample.original.Read(),shadow=sample.shadow.Read();
        const auto metrics=ngx_pixels::Compare(original,shadow,sample.shape.Format,static_cast<UINT>(sample.original.row_bytes/sample.shape.Width));
        log<<"{\"index\":"<<i<<",\"source\":"<<sample.source<<",\"operation\":\""<<sample.operation
            <<"\",\"resource\":"<<sample.resource<<",\"width\":"<<sample.shape.Width<<",\"height\":"<<sample.shape.Height
            <<",\"format\":"<<sample.shape.Format<<",\"unequal_bytes\":"<<metrics.unequal_bytes<<",\"unequal_pixels\":"<<metrics.unequal_pixels
            <<",\"native_rgb_squared\":"<<metrics.native_rgb_squared<<"}\n";
        if(!i) {
            std::ofstream output(s.directory/"stage-seed-native.bin",std::ios::binary);
            output.exceptions(std::ios::badbit|std::ios::failbit);
            output.write(reinterpret_cast<const char*>(original.data()),original.size());
        }
        if(metrics.unequal_bytes && !saved_difference) {
            for(const auto& [name,bytes]:{std::pair{"stage-native.bin",&original},std::pair{"stage-private.bin",&shadow}}) {
                std::ofstream output(s.directory/name,std::ios::binary);
                output.exceptions(std::ios::badbit|std::ios::failbit);
                output.write(reinterpret_cast<const char*>(bytes->data()),bytes->size());
            }
            saved_difference=true;
        }
    }
    s.stage_pixels.clear();
}
