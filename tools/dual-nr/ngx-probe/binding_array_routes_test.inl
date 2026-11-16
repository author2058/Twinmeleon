namespace binding_array_routes_test {
struct Sink {
    void** table=nullptr;
    std::array<D3D12_VERTEX_BUFFER_VIEW,32> slots{};
    unsigned calls=0;
    bool null_views=false;
};
inline void STDMETHODCALLTYPE Vertex(ID3D12GraphicsCommandList* object,UINT start,UINT count,const D3D12_VERTEX_BUFFER_VIEW* views){
    auto& sink=*reinterpret_cast<Sink*>(object);++sink.calls;sink.null_views=views==nullptr;
    for(UINT i=0;i<count;++i)sink.slots.at(start+i)=views?views[i]:D3D12_VERTEX_BUFFER_VIEW{};
}
inline void Require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
}
void BindingArrayRoutesTest(){
    using namespace binding_array_routes_test;
    Gpu gpu;
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;shape.Width=1024;
    shape.Height=shape.DepthOrArraySize=shape.MipLevels=shape.SampleDesc.Count=1;shape.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> resource;
    Check(gpu.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&resource)),"binding vertex resource");
    const auto previous_enabled=continuation::enabled;
    const auto previous_capture=twinmeleon::downstream_replay::deferred_commands_enabled.exchange(true);
    const auto previous_report=continuation::report;
    continuation::enabled=true;continuation::report=[](const char*,const std::string&){};
    struct Cleanup {
        ID3D12GraphicsCommandList* list;bool enabled,capture;continuation::Report report;
        ~Cleanup(){continuation::Detach(list);continuation::enabled=enabled;continuation::report=report;
            twinmeleon::downstream_replay::deferred_commands_enabled.store(capture);}
    } cleanup{gpu.list.Get(),previous_enabled,previous_capture,previous_report};
    continuation::Attach(gpu.list.Get());
    auto state=continuation::Find(gpu.list.Get());
    const D3D12_VERTEX_BUFFER_VIEW expected[]={
        {resource->GetGPUVirtualAddress(),256,16},{resource->GetGPUVirtualAddress()+256,256,32}};
    D3D12_VERTEX_BUFFER_VIEW caller[]={expected[0],expected[1]};
    gpu.list->IASetVertexBuffers(3,2,caller);
    Require(state->bindings.size()==1 && state->tape->operations.size()==1,"actual route did not record binding and tape");
    auto saved=state->bindings.back();auto tape=state->tape;
    Require(tape->operations.front().kind==44,"actual tape operation kind");
    caller[0].BufferLocation=0;caller[1].StrideInBytes=999;
    continuation::ResetRecording(*state,nullptr);
    const D3D12_VERTEX_BUFFER_VIEW replacement{resource->GetGPUVirtualAddress()+512,128,8};
    gpu.list->IASetVertexBuffers(4,1,&replacement);
    auto partial=state->bindings.back();
    std::array<void*,45> table{};table[44]=reinterpret_cast<void*>(&Vertex);Sink sink{table.data()};
    auto* target=reinterpret_cast<ID3D12GraphicsCommandList*>(&sink);
    saved(target);partial(target);
    Require(sink.calls==2 && sink.slots[3].BufferLocation==expected[0].BufferLocation &&
        sink.slots[4].BufferLocation==replacement.BufferLocation,"saved caller data or partial binding order changed");
    tape->operations.front()(target);
    Require(sink.slots[4].StrideInBytes==expected[1].StrideInBytes,"Reset corrupted old tape values");
    gpu.list->IASetVertexBuffers(3,2,nullptr);
    auto unbind=state->bindings.back();unbind(target);
    Require(sink.null_views && !sink.slots[3].BufferLocation && !sink.slots[4].BufferLocation,"null unbind changed");
    gpu.list->IASetVertexBuffers(0,0,nullptr);
    state->bindings.back()(target);
    Require(sink.null_views,"zero view count changed");
    continuation::Detach(gpu.list.Get());state.reset();
    saved(target);tape->operations.front()(target);
    Require(sink.slots[3].BufferLocation==expected[0].BufferLocation && sink.slots[4].StrideInBytes==32,"detached route snapshot lifetime");
    gpu.Submit();
    std::cout<<"{\"bindingArrayRoutes\":true,\"realApiForwarded\":true,\"immutableTape\":true,\"partialRanges\":true,\"nullUnbind\":true,\"resetAndDetach\":true}\n";
}
