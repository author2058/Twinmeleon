#include "../../../src/discovery/d3d12_replay_table_updates.hpp"
#include "../../../src/discovery/d3d12_bound_descriptor_table.hpp"
#include "../../../src/discovery/d3d12_replay_descriptor_arena.hpp"
namespace cached_binding_contract {
using Microsoft::WRL::ComPtr;
namespace d3d12_bound_descriptor_table=twinmeleon::d3d12_bound_descriptor_table;
struct View {ID3D12Resource* resource=nullptr;ID3D12Resource* counter=nullptr;bool retired()const{return false;}};
struct Backing {ComPtr<ID3D12DescriptorHeap> original;std::unordered_map<ID3D12Resource*,std::set<UINT>> resources;std::vector<std::pair<UINT,UINT>> ranges;};
struct Table {UINT parameter=0,offset=0;twinmeleon::d3d12_replay_table_updates::Values<std::shared_ptr<View>> views;twinmeleon::d3d12_replay_table_updates::Values<bool> declared;std::shared_ptr<Backing> backing;};
struct CachedTable {};
struct Prepared {std::vector<UINT64> key;std::vector<std::shared_ptr<CachedTable>> entries;};
struct Context {Prepared graphics_prepared,compute_prepared;std::vector<ID3D12DescriptorHeap*> heaps,native_heaps;std::map<UINT,D3D12_GPU_DESCRIPTOR_HANDLE> graphics_tables,compute_tables;};
struct Drawing {ComPtr<ID3D12DescriptorHeap> shader;bool original_bindings=false;UINT shader_offset=0;std::vector<Table> tables;};
struct PrivateDescriptorBinding {UINT table=0,slot=0;ID3D12Resource *resource=nullptr,*counter=nullptr;bool operator==(const PrivateDescriptorBinding&)const=default;};
struct PrivateDescriptors {ComPtr<ID3D12DescriptorHeap> heap;UINT offset=0;UINT64 frame=0;std::vector<const void*> versions;std::vector<PrivateDescriptorBinding> bindings;std::vector<Table> snapshots;};
struct BindingSet {UINT64 last_serial=0;std::array<PrivateDescriptors,2> sides;};
struct Image {UINT64 epoch=0;ComPtr<ID3D12Resource> shadow;};
struct Work {std::map<ID3D12Resource*,Image> images;};
struct State {
    ComPtr<ID3D12Device> device;UINT64 serial=0,epoch=1,private_descriptor_reuses=0,private_descriptor_versions=0;unsigned branch=0;bool new_table_cache_entries=false;
    std::array<Work,2> branches;Work& work(){return branches[branch];}
    std::map<std::vector<UINT64>,BindingSet> binding_cache;
    std::vector<PrivateDescriptorBinding> descriptor_binding_scratch;std::vector<UINT> descriptor_slot_scratch;
    ComPtr<ID3D12Fence> finished;twinmeleon::d3d12_replay_descriptors::Arena descriptor_arena;UINT64 descriptor_allocations=0;
};

void ensure_heap(State& s,ComPtr<ID3D12DescriptorHeap>& value,UINT& offset,D3D12_DESCRIPTOR_HEAP_TYPE type,UINT count,bool shader=false) {
    twinmeleon::d3d12_replay_descriptors::Slice slice;
    Check(s.descriptor_arena.Allocate(s.device.Get(),type,count,shader,s.serial+1,s.finished?s.finished->GetCompletedValue():0,slice),"cached binding arena allocation");
    value=std::move(slice.heap);offset=slice.offset;s.descriptor_allocations=s.descriptor_arena.size();
}
template<class T> ComPtr<T> native(T* object){return object;}
D3D12_GPU_DESCRIPTOR_HANDLE descriptor_gpu(State& s,ID3D12DescriptorHeap* heap,UINT offset) {
    auto result=heap->GetGPUDescriptorHandleForHeapStart();result.ptr+=UINT64(offset)*s.device->GetDescriptorHandleIncrementSize(heap->GetDesc().Type);return result;
}
ID3D12Resource* mapped_read(State& s,ID3D12Resource* resource) {
    const auto found=s.work().images.find(resource);
    return found!=s.work().images.end() && found->second.epoch==s.epoch?found->second.shadow.Get():resource;
}
void create(State& s,const View& view,D3D12_CPU_DESCRIPTOR_HANDLE to,D3D12_CPU_DESCRIPTOR_HANDLE) {
    D3D12_UNORDERED_ACCESS_VIEW_DESC shape{};shape.Format=DXGI_FORMAT_R32_UINT;shape.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
    s.device->CreateUnorderedAccessView(mapped_read(s,view.resource),nullptr,&shape,to);
}
#include "../../../src/discovery/d3d12_downstream_replay_bindings.inl"
void SharedInputDrawTest(Gpu&,State&,ID3D12Resource*,ID3D12Resource*);
void Run(Gpu& gpu) {
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;shape.Width=shape.Height=4;
    shape.DepthOrArraySize=shape.MipLevels=1;shape.SampleDesc.Count=1;shape.Format=DXGI_FORMAT_R32_UINT;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto first=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    auto second=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    auto lane_a=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    auto lane_b=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    State state;state.device=gpu.device;
    state.branches[0].images[first.Get()]={1,lane_a};state.branches[1].images[first.Get()]={1,lane_b};
    Context context;context.graphics_prepared.key={1};context.graphics_prepared.entries.push_back(std::make_shared<CachedTable>());
    Table table;table.views.resize(2);table.declared.resize(2);table.declared.set(0,true);table.declared.set(1,true);table.views.set(0,std::make_shared<View>(View{first.Get()}));table.views.set(1,std::make_shared<View>(View{second.Get()}));
    table.backing=std::make_shared<Backing>();table.backing->resources[first.Get()].insert(0);table.backing->resources[second.Get()].insert(1);table.backing->ranges={{0,2}};
    D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;heap.NumDescriptors=2;
    Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&table.backing->original)),"cached binding source table");
    const auto start=table.backing->original->GetCPUDescriptorHandleForHeapStart();const auto stride=gpu.device->GetDescriptorHandleIncrementSize(heap.Type);
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};uav.Format=shape.Format;uav.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
    gpu.device->CreateUnorderedAccessView(first.Get(),nullptr,&uav,start);gpu.device->CreateUnorderedAccessView(second.Get(),nullptr,&uav,{start.ptr+stride});
    Drawing old_a;old_a.tables.push_back(table);prepare_private_descriptors(state,context,old_a,false);
    Drawing repeated;repeated.tables.push_back(table);prepare_private_descriptors(state,context,repeated,false);
    if(old_a.shader.Get()!=repeated.shader.Get() || old_a.shader_offset!=repeated.shader_offset || state.private_descriptor_reuses!=1 || state.private_descriptor_versions!=1)
        throw std::runtime_error("Unchanged bindings allocated a new descriptor heap");
    Context other_program;other_program.graphics_prepared.key={1};other_program.graphics_prepared.entries.push_back(std::make_shared<CachedTable>());
    Drawing shared_source;shared_source.tables.push_back(table);prepare_private_descriptors(state,other_program,shared_source,false);
    if(shared_source.shader.Get()!=old_a.shader.Get() || shared_source.shader_offset!=old_a.shader_offset || state.private_descriptor_reuses!=2)
        throw std::runtime_error("Identical source tables duplicated GPU storage for another shader");
    state.branch=1;Drawing old_b;old_b.tables.push_back(table);prepare_private_descriptors(state,context,old_b,false);
    if(descriptor_gpu(state,old_b.shader.Get(),old_b.shader_offset).ptr==descriptor_gpu(state,old_a.shader.Get(),old_a.shader_offset).ptr)
        throw std::runtime_error("Lane-private descriptor slices were coupled");
    const auto old_snapshot=table.views;table.views.set(0,std::make_shared<View>(View{second.Get()}));
    table.backing->resources.erase(first.Get());table.backing->resources[second.Get()].insert(0);
    gpu.device->CreateUnorderedAccessView(second.Get(),nullptr,&uav,start);
    state.branch=0;Drawing updated;updated.tables.push_back(table);prepare_private_descriptors(state,context,updated,false);
    if(!updated.original_bindings || updated.shader || old_snapshot[0]->resource!=first.Get())
        throw std::runtime_error("Native-only descriptor change retained private bindings or overwrote the recorded version");
    ComPtr<ID3D12DescriptorHeap> clear_cpu;heap.NumDescriptors=1;
    Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&clear_cpu)),"cached binding clear CPU descriptor");
    ComPtr<ID3D12DescriptorHeap> native_inputs;heap.NumDescriptors=2;heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&native_inputs)),"cached binding native GPU table");
    gpu.device->CopyDescriptorsSimple(2,native_inputs->GetCPUDescriptorHandleForHeapStart(),table.backing->original->GetCPUDescriptorHandleForHeapStart(),heap.Type);
    const auto clear=[&](const Drawing& draw,ID3D12Resource* resource,UINT value) {
        auto* descriptors=draw.original_bindings?native_inputs.Get():draw.shader.Get();gpu.list->SetDescriptorHeaps(1,&descriptors);
        const UINT values[]={value,value,value,value};
        const auto cpu=clear_cpu->GetCPUDescriptorHandleForHeapStart();gpu.device->CreateUnorderedAccessView(resource,nullptr,&uav,cpu);
        const auto handle=draw.original_bindings?descriptors->GetGPUDescriptorHandleForHeapStart():descriptor_gpu(state,descriptors,draw.shader_offset);
        gpu.list->ClearUnorderedAccessViewUint(handle,cpu,resource,values,0,nullptr);
    };
    gpu.Begin();clear(old_a,lane_a.Get(),11);clear(old_b,lane_b.Get(),33);clear(updated,second.Get(),22);gpu.Submit();
    gpu.Verify(lane_a.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,11);
    gpu.Verify(lane_b.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,33);
    gpu.Verify(second.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,22);
    // Restore the actual source descriptor and its reverse index together;
    // old immutable views alone are not the current CPU backing contents.
    table.backing->resources[second.Get()].erase(0);table.backing->resources[first.Get()].insert(0);
    gpu.device->CreateUnorderedAccessView(first.Get(),nullptr,&uav,start);
    // Completed pages may now recycle, but an old cache record must not refer
    // to its earlier contents. Rebuild each frame while keeping native heaps flat.
    state.finished=gpu.fence;const auto initial_pages=state.descriptor_allocations;
    const auto initial_versions=state.private_descriptor_versions;
    for(UINT64 frame=1;frame<=8;++frame) {
        state.serial=frame;
        state.branch=0;Drawing a;a.tables=old_a.tables;prepare_private_descriptors(state,context,a,false);
        state.branch=1;Drawing b;b.tables=old_b.tables;prepare_private_descriptors(state,context,b,false);
        if(state.descriptor_allocations!=initial_pages || a.shader_offset==b.shader_offset)
            throw std::runtime_error("Completed binding pages grew or lane slices overlapped frame="+std::to_string(frame)+
                " pages="+std::to_string(state.descriptor_allocations)+" baseline="+std::to_string(initial_pages)+
                " a="+std::to_string(a.shader_offset)+" b="+std::to_string(b.shader_offset)+
                " completed="+std::to_string(state.finished->GetCompletedValue()));
        gpu.Begin();clear(a,lane_a.Get(),11);clear(b,lane_b.Get(),33);gpu.Submit();
    }
    if(state.private_descriptor_versions-initial_versions!=16)
        throw std::runtime_error("Binding cache retained a stale completed-frame slice");
    gpu.Verify(lane_a.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,11);
    gpu.Verify(lane_b.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,33);
    state.branch=0;
    state.branches[0].images[first.Get()].epoch=0;Drawing no_private;no_private.tables.push_back(old_a.tables.front());
    prepare_private_descriptors(state,context,no_private,false);
    if(no_private.shader || !no_private.original_bindings)throw std::runtime_error("Private mapping expiry did not retain native shader inputs");
    state.branches[0].images[first.Get()].epoch=1;SharedInputDrawTest(gpu,state,first.Get(),second.Get());
    std::cout<<"{\"cachedBindings\":true,\"unchangedHeapReused\":true,\"sharedShaderSource\":true,\"lanesIndependent\":true,\"oldRecordedVersion\":true,\"changedSlotGpuResult\":true,\"mappingExpiry\":true,\"completedPagesReused\":true,\"eightFramesWithoutNewHeaps\":true,\"staleFrameCacheRejected\":true}"<<std::endl;
}
#include "shared_input_draw_test.inl"
}
