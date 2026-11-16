Drawing drawing(State &s) {
    if(s.drawing_pool.empty())return {};
    auto value=std::move(s.drawing_pool.back());s.drawing_pool.pop_back();
    value.shader.Reset();value.render.Reset();value.depth.Reset();value.original_bindings=false;
    value.shader_offset=value.render_offset=value.depth_offset=0;
    value.tables.clear();value.targets.clear();value.dsv={};return value;
}
void ensure_heap(State &s,ComPtr<ID3D12DescriptorHeap>& value,UINT& offset,
    D3D12_DESCRIPTOR_HEAP_TYPE type,UINT count,bool shader=false) {
    d3d12_replay_descriptors::Slice slice;
    const auto completed=s.finished?s.finished->GetCompletedValue():0;
    const auto status=s.descriptor_arena.Allocate(s.device.Get(),type,count,shader,s.serial+1,completed,slice);
    if(FAILED(status))logging::Checkpoint(logging::Level::error,"{\"event\":\"g3_descriptor_allocation_failure\",\"count\":"+std::to_string(count)+",\"type\":"+std::to_string(type)+",\"source\":"+std::to_string(s.source)+",\"pages\":"+std::to_string(s.descriptor_arena.size())+",\"serial\":"+std::to_string(s.serial)+",\"finished_value\":"+std::to_string(completed)+",\"hresult\":"+std::to_string(static_cast<unsigned>(status))+"}");
    Check(status,"Downstream private descriptor page");value=std::move(slice.heap);offset=slice.offset;
    s.descriptor_allocations=s.descriptor_arena.size();
}
D3D12_CPU_DESCRIPTOR_HANDLE descriptor_cpu(State& s,ID3D12DescriptorHeap* heap,UINT offset) {
    auto result=heap->GetCPUDescriptorHandleForHeapStart();result.ptr+=SIZE_T(offset)*s.device->GetDescriptorHandleIncrementSize(heap->GetDesc().Type);return result;
}
D3D12_GPU_DESCRIPTOR_HANDLE descriptor_gpu(State& s,ID3D12DescriptorHeap* heap,UINT offset) {
    auto result=heap->GetGPUDescriptorHandleForHeapStart();result.ptr+=UINT64(offset)*s.device->GetDescriptorHandleIncrementSize(heap->GetDesc().Type);return result;
}
