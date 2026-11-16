#include "root_signature_metadata_test.inl"
#include "partial_replay_test.inl"
#include "downstream_writes_test.inl"
#include "cached_bindings_test.inl"
#include "common_read_promotion_test.inl"
#include "descriptor_copy_observation_test.inl"
void TapeValueContract() {
    struct Probe {
        int *copies,*moves,*calls;
        Probe(int* c,int* m,int* n):copies(c),moves(m),calls(n){}
        Probe(const Probe& other):copies(other.copies),moves(other.moves),calls(other.calls){++*copies;}
        Probe(Probe&& other)noexcept:copies(other.copies),moves(other.moves),calls(other.calls){++*moves;}
        void operator()(ID3D12GraphicsCommandList*)const{++*calls;}
    };
    int copies=0,moves=0,calls=0;
    ngx_command_tape::Operation binding=Probe(&copies,&moves,&calls);copies=moves=0;
    ngx_command_tape::RecordedOperation captured(binding,ngx_command_tape::Operation{},26);
    if(copies!=1 || moves)throw std::runtime_error("A binding acquired redundant type-erased moves");
    ngx_command_tape::RecordedOperation copied(captured);
    if(copied.kind!=26)throw std::runtime_error("Operation copy became a nested replay callback");
    copied.private_commands(nullptr);
    auto tape=std::make_shared<ngx_command_tape::Tape>();tape->operations.reserve(32);
    tape->operations.emplace_back(binding);tape->references.push_back(nullptr);tape->addresses.push_back(1);tape->draw_origin="old";tape->opaque=true;
    const auto* identity=tape.get();ngx_command_tape::ResetTape(tape);
    if(tape.get()!=identity || tape->operations.capacity()<32 || !tape->operations.empty() ||
        !tape->references.empty() || !tape->addresses.empty() || !tape->draw_origin.empty() || tape->opaque)
        throw std::runtime_error("Exclusive tape reset lost storage or retained stale state");
    tape->operations.emplace_back(binding);auto retained=tape;ngx_command_tape::ResetTape(tape);
    if(tape==retained || retained->operations.size()!=1)throw std::runtime_error("Reset modified a retained recording");
    retained->operations[0].private_commands(nullptr);
    if(calls!=2)throw std::runtime_error("Retained operation behavior changed");
}
void BarrierSnapshotContract(Gpu& gpu) {
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;shape.Width=256;
    shape.Height=shape.DepthOrArraySize=shape.MipLevels=1;shape.SampleDesc.Count=1;shape.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    auto first=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_COMMON);
    auto second=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_COMMON);
    std::array<D3D12_RESOURCE_BARRIER,3> values{};
    values[0].Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;values[0].Transition={first.Get(),0,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST};
    values[1].Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;values[1].UAV={second.Get()};
    values[2].Type=D3D12_RESOURCE_BARRIER_TYPE_ALIASING;values[2].Aliasing={first.Get(),second.Get()};
    auto saved=ngx_command_tape::FreezeBarriers(static_cast<UINT>(values.size()),values.data());
    const auto* payload=saved.get();auto observer=saved,original=saved;
    values[0].Transition.StateAfter=D3D12_RESOURCE_STATE_GENERIC_READ;first.Reset();second.Reset();saved.reset();
    if(observer.get()!=payload || original.get()!=payload || observer->barriers[0].Transition.StateAfter!=D3D12_RESOURCE_STATE_COPY_DEST ||
        observer->resources.size()!=4 || observer->resources[0]->GetDesc().Width!=256)
        throw std::runtime_error("Barrier callbacks did not preserve one immutable resource-owning snapshot");
    observer.reset();
    if(original->barriers[1].UAV.pResource!=original->resources[1].Get())
        throw std::runtime_error("One callback released another callback's resources");
    if(!ngx_command_tape::FreezeBarriers(0,nullptr)->barriers.empty())throw std::runtime_error("Empty barrier snapshot changed");
}
void DeferredCommandTapeTest(){
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"deferred test debug layer");debug->EnableDebugLayer();
    Gpu gpu;RootSignatureMetadataTest(gpu.device.Get());Check(gpu.list->Close(),"deferred test unused list close");ComPtr<ID3D12InfoQueue> messages;Check(gpu.device.As(&messages),"deferred test info queue");messages->ClearStoredMessages();
    TapeValueContract();BarrierSnapshotContract(gpu);
    cached_binding_contract::Run(gpu);
    CommonReadPromotionTest(gpu);
    DescriptorCopyObservationTest(gpu);
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;shape.Width=256;shape.Height=shape.DepthOrArraySize=shape.MipLevels=1;
    shape.SampleDesc.Count=1;shape.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    auto original=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_COPY_DEST),shadow=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_UPLOAD;ComPtr<ID3D12Resource> upload;
    Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload)),"deferred test upload");
    ComPtr<ID3D12Resource> terminal;memory.Type=D3D12_HEAP_TYPE_READBACK;
    Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&terminal)),"deferred test CPU sink");
    if(!twinmeleon::d3d12_replay_resource_parts::cpu_readback(terminal.Get()) || twinmeleon::d3d12_replay_resource_parts::cpu_readback(original.Get()))
        throw std::runtime_error("CPU readback sink was confused with a GPU resource");
    void* data=nullptr;const D3D12_RANGE none{0,0};Check(upload->Map(0,&none,&data),"deferred test fill");std::fill_n(static_cast<UINT*>(data),64,37);upload->Unmap(0,nullptr);
    std::array<ComPtr<ID3D12CommandAllocator>,2> allocators;std::array<ComPtr<ID3D12GraphicsCommandList>,2> lists;
    std::vector<UINT> order;
    D3D12_ROOT_SIGNATURE_DESC root_shape{};ComPtr<ID3DBlob> root_blob,root_error;ComPtr<ID3D12RootSignature> root;
    Check(D3D12SerializeRootSignature(&root_shape,D3D_ROOT_SIGNATURE_VERSION_1,&root_blob,&root_error),"deferred test root bytes");
    Check(gpu.device->CreateRootSignature(0,root_blob->GetBufferPointer(),root_blob->GetBufferSize(),IID_PPV_ARGS(&root)),"deferred test root");
    static UINT metadata_roots=0;metadata_roots=0;
    twinmeleon::downstream_replay::route_callbacks callbacks{};
    callbacks.execution_active=[]()noexcept{return true;};callbacks.begin_commands=[](ID3D12GraphicsCommandList*)noexcept{};
    callbacks.end_commands=[](ID3D12GraphicsCommandList*)noexcept{return true;};callbacks.unsupported=[](const char*)noexcept{std::terminate();};
    callbacks.root=[](ID3D12GraphicsCommandList*,ID3D12RootSignature*)noexcept{++metadata_roots;};
    callbacks.heaps=[](ID3D12GraphicsCommandList*,UINT,ID3D12DescriptorHeap*const*)noexcept{};
    struct Restore {
        ID3D12CommandQueue* queue;std::array<ComPtr<ID3D12GraphicsCommandList>,2>& lists;
        ~Restore(){twinmeleon::downstream_replay::route_observer=nullptr;twinmeleon::downstream_replay::deferred_commands_enabled=false;
            for(auto& list:lists)if(list)continuation::Detach(list.Get());continuation::queues.erase(queue);continuation::enabled=false;}
    } restore{gpu.queue.Get(),lists};
    continuation::report=[](const char*,const std::string&){};
    continuation::enabled=true;
    for(UINT i=0;i<2;++i){
        Check(gpu.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocators[i])),"deferred test allocator");
        Check(gpu.device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocators[i].Get(),nullptr,IID_PPV_ARGS(&lists[i])),"deferred test list");
        if(i==0) {
            struct Facade final:IUnknown {
                ID3D12GraphicsCommandList* native;
                explicit Facade(ID3D12GraphicsCommandList* value):native(value){}
                HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** output)override{if(iid!=continuation::unwrapped_object)return E_NOINTERFACE;native->AddRef();*output=native;return S_OK;}
                ULONG STDMETHODCALLTYPE AddRef()override{return 1;}ULONG STDMETHODCALLTYPE Release()override{return 1;}
            } facade(lists[i].Get());
            twinmeleon::downstream_replay::deferred_commands_enabled=true;
            continuation::CaptureReset(reinterpret_cast<ID3D12GraphicsCommandList*>(&facade),nullptr);
            twinmeleon::downstream_replay::deferred_commands_enabled=false;
            if(continuation::registry.contains(reinterpret_cast<ID3D12GraphicsCommandList*>(&facade)) || !continuation::registry.contains(lists[i].Get()))
                throw std::runtime_error("Command capture replaced the facade instead of its native recording");
            auto captured=continuation::Find(lists[i].Get());
            auto old_binding=std::make_shared<int>(1);std::weak_ptr<int> previous=old_binding;
            captured->bindings.emplace_back([old_binding](ID3D12GraphicsCommandList*){});old_binding.reset();
            twinmeleon::downstream_replay::deferred_commands_enabled=true;
            continuation::CaptureReset(reinterpret_cast<ID3D12GraphicsCommandList*>(&facade),nullptr);
            twinmeleon::downstream_replay::deferred_commands_enabled=false;
            if(!captured->bindings.empty() || !previous.expired())
                throw std::runtime_error("Native Reset bypass retained the previous recording's descriptor bindings");
        } else continuation::Attach(lists[i].Get());auto state=continuation::Find(lists[i].Get());
        twinmeleon::downstream_replay::deferred_commands_enabled=true;lists[i]->SetGraphicsRootSignature(root.Get());twinmeleon::downstream_replay::deferred_commands_enabled=false;
        state->tape->operations.emplace_back([&,i](ID3D12GraphicsCommandList* to){order.push_back(i);to->CopyResource(shadow.Get(),upload.Get());},
            [&](ID3D12GraphicsCommandList* to){to->CopyResource(original.Get(),upload.Get());});
        // Native recordings keep their original work and order.
        lists[i]->CopyResource(original.Get(),upload.Get());Check(lists[i]->Close(),"deferred test close");
    }
    twinmeleon::downstream_replay::route_observer=&callbacks;twinmeleon::downstream_replay::deferred_commands_enabled=true;
    ID3D12CommandList* submitted[]={lists[1].Get(),lists[0].Get()};
    continuation::SubmitPlainDeferred(gpu.queue.Get(),2,submitted);
    Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"deferred test signal");WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    if(order!=std::vector<UINT>{1,0})throw std::runtime_error("Deferred commands followed CPU recording order");
    if(metadata_roots!=2)throw std::runtime_error("Deferred bindings did not restore private root metadata");
    twinmeleon::downstream_replay::route_observer=nullptr;twinmeleon::downstream_replay::deferred_commands_enabled=false;
    gpu.Verify(original.Get(),D3D12_RESOURCE_STATE_COPY_DEST,37);gpu.Verify(shadow.Get(),D3D12_RESOURCE_STATE_COPY_DEST,37);
    continuation::Retire();
    // A native-only producer earlier in this same tape must execute before a
    // later private consumer; a whole-private-list prefix would read old bytes.
    Check(upload->Map(0,&none,&data),"interleaved producer fill");std::fill_n(static_cast<UINT*>(data),64,83);upload->Unmap(0,nullptr);
    gpu.Begin();continuation::Attach(gpu.list.Get());auto ordered=continuation::Find(gpu.list.Get());
    ordered->tape->operations.emplace_back([](ID3D12GraphicsCommandList*){},[&](ID3D12GraphicsCommandList* to){to->CopyResource(original.Get(),upload.Get());});
    ordered->tape->operations.emplace_back([&](ID3D12GraphicsCommandList* to){
        auto barrier=ngx_pixels::Change(original.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_SOURCE);
        to->ResourceBarrier(1,&barrier);to->CopyResource(shadow.Get(),original.Get());std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);to->ResourceBarrier(1,&barrier);
    });
    Check(gpu.list->Close(),"interleaved producer close");twinmeleon::downstream_replay::route_observer=&callbacks;twinmeleon::downstream_replay::deferred_commands_enabled=true;
    ID3D12CommandList* ordered_commands[]={gpu.list.Get()};continuation::SubmitPlainDeferred(gpu.queue.Get(),1,ordered_commands);
    Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"interleaved producer signal");WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    twinmeleon::downstream_replay::route_observer=nullptr;twinmeleon::downstream_replay::deferred_commands_enabled=false;
    gpu.Verify(original.Get(),D3D12_RESOURCE_STATE_COPY_DEST,83);gpu.Verify(shadow.Get(),D3D12_RESOURCE_STATE_COPY_DEST,83);continuation::Detach(gpu.list.Get());continuation::Retire();
    // A native-only UAV clear survives replacement of the original list, with
    // values captured at recording time rather than borrowed stack memory.
    D3D12_RESOURCE_DESC clear_shape{};clear_shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    clear_shape.Width=clear_shape.Height=8;clear_shape.DepthOrArraySize=clear_shape.MipLevels=clear_shape.SampleDesc.Count=1;
    clear_shape.Format=DXGI_FORMAT_R32_UINT;clear_shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto cleared=Texture(gpu.device.Get(),clear_shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    D3D12_DESCRIPTOR_HEAP_DESC clear_heap_desc{};clear_heap_desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;clear_heap_desc.NumDescriptors=1;
    ComPtr<ID3D12DescriptorHeap> clear_cpu;Check(gpu.device->CreateDescriptorHeap(&clear_heap_desc,IID_PPV_ARGS(&clear_cpu)),"native clear CPU heap");
    D3D12_UNORDERED_ACCESS_VIEW_DESC clear_view{};clear_view.Format=clear_shape.Format;clear_view.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
    gpu.device->CreateUnorderedAccessView(cleared.Get(),nullptr,&clear_view,clear_cpu->GetCPUDescriptorHandleForHeapStart());
    gpu.device->CreateUnorderedAccessView(cleared.Get(),nullptr,&clear_view,gpu.descriptors->GetCPUDescriptorHandleForHeapStart());
    gpu.Begin();continuation::Attach(gpu.list.Get());twinmeleon::downstream_replay::deferred_commands_enabled=true;
    auto clear_gpu_heap=gpu.descriptors.Get();gpu.list->SetDescriptorHeaps(1,&clear_gpu_heap);
    UINT clear_values[]{91,91,91,91};
    gpu.list->ClearUnorderedAccessViewUint(gpu.descriptors->GetGPUDescriptorHandleForHeapStart(),clear_cpu->GetCPUDescriptorHandleForHeapStart(),cleared.Get(),clear_values,0,nullptr);
    auto other_clear=Texture(gpu.device.Get(),clear_shape,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    gpu.device->CreateUnorderedAccessView(other_clear.Get(),nullptr,&clear_view,clear_cpu->GetCPUDescriptorHandleForHeapStart());
    std::fill_n(clear_values,4,13);Check(gpu.list->Close(),"native clear close");
    callbacks.dependent_resource=[](ID3D12Resource*)noexcept{return false;};twinmeleon::downstream_replay::route_observer=&callbacks;
    ID3D12CommandList* clear_lists[]={gpu.list.Get()};continuation::SubmitPlainDeferred(gpu.queue.Get(),1,clear_lists);
    Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"native clear signal");WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    twinmeleon::downstream_replay::route_observer=nullptr;twinmeleon::downstream_replay::deferred_commands_enabled=false;
    gpu.Verify(cleared.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,91);continuation::Detach(gpu.list.Get());continuation::Retire();
    std::cout<<"{\"nativeOnlyUnorderedClear\":true,\"capturedClearValues\":true,\"gpuBytesVerified\":true}"<<std::endl;
    // Capture a binding while its continuation target is itself routed, then
    // apply that binding to an unregistered native recording.
    gpu.Begin();ComPtr<ID3D12CommandAllocator> nested_allocator;ComPtr<ID3D12GraphicsCommandList> nested;
    Check(gpu.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&nested_allocator)),"nested binding allocator");
    Check(gpu.device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,nested_allocator.Get(),nullptr,IID_PPV_ARGS(&nested)),"nested binding list");
    continuation::Attach(gpu.list.Get());continuation::Attach(nested.Get());auto parent=continuation::Find(gpu.list.Get());
    continuation::Segment segment;segment.list=nested;parent->segments.push_back(std::move(segment));gpu.list->SetGraphicsRootSignature(root.Get());
    auto inherited=parent->bindings.back();parent->segments.clear();continuation::Detach(gpu.list.Get());continuation::Detach(nested.Get());
    inherited(nested.Get());Check(nested->Close(),"nested binding close");Check(gpu.list->Close(),"nested parent close");
    D3D12_COMMAND_QUEUE_DESC copy_shape{};copy_shape.Type=D3D12_COMMAND_LIST_TYPE_COPY;ComPtr<ID3D12CommandQueue> copy_queue;
    ComPtr<ID3D12CommandAllocator> copy_allocator;ComPtr<ID3D12GraphicsCommandList> copy_list;
    Check(gpu.device->CreateCommandQueue(&copy_shape,IID_PPV_ARGS(&copy_queue)),"deferred copy queue");
    Check(gpu.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COPY,IID_PPV_ARGS(&copy_allocator)),"deferred copy allocator");
    Check(gpu.device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_COPY,copy_allocator.Get(),nullptr,IID_PPV_ARGS(&copy_list)),"deferred copy list");
    Check(upload->Map(0,&none,&data),"deferred copy fill");std::fill_n(static_cast<UINT*>(data),64,61);upload->Unmap(0,nullptr);
    continuation::Attach(copy_list.Get());twinmeleon::downstream_replay::deferred_commands_enabled=true;
    copy_list->CopyResource(original.Get(),upload.Get());Check(copy_list->Close(),"deferred copy close");
    callbacks.dependent_resource=[](ID3D12Resource*)noexcept{return false;};twinmeleon::downstream_replay::route_observer=&callbacks;
    ID3D12CommandList* copy_commands[]={copy_list.Get()};continuation::SubmitPlainDeferred(copy_queue.Get(),1,copy_commands);
    Check(copy_queue->Signal(gpu.fence.Get(),++gpu.sequence),"deferred copy signal");WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    static bool cross_queue_rejected=false;cross_queue_rejected=false;callbacks.dependent_resource=[](ID3D12Resource*)noexcept{return true;};
    callbacks.unsupported=[](const char*)noexcept{cross_queue_rejected=true;};
    if(continuation::CompileDeferred(copy_queue.Get(),copy_list.Get()) || !cross_queue_rejected)throw std::runtime_error("Dependent Copy queue work was silently accepted");
    callbacks.dependent_resource=[](ID3D12Resource*)noexcept{return false;};cross_queue_rejected=false;
    const auto previous_address=twinmeleon::downstream_replay::address_dependency.exchange([](D3D12_GPU_VIRTUAL_ADDRESS value){return value==0x1000;});
    continuation::FindDeferred(copy_list.Get()).tape->addresses.push_back(0x1000);
    const bool address_prepared=bool(continuation::CompileDeferred(copy_queue.Get(),copy_list.Get()));
    twinmeleon::downstream_replay::address_dependency=previous_address;
    if(address_prepared || !cross_queue_rejected)throw std::runtime_error("Address-only Copy queue dependency was silently omitted");
    twinmeleon::downstream_replay::route_observer=nullptr;twinmeleon::downstream_replay::deferred_commands_enabled=false;
    continuation::Detach(copy_list.Get());gpu.Verify(original.Get(),D3D12_RESOURCE_STATE_COMMON,61);
    D3D12_QUERY_HEAP_DESC query_shape{};query_shape.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP;query_shape.Count=1;ComPtr<ID3D12QueryHeap> query;
    Check(gpu.device->CreateQueryHeap(&query_shape,IID_PPV_ARGS(&query)),"deferred timestamp heap");
    if(ngx_command_tape::CpuQuerySink(query.Get(),D3D12_QUERY_TYPE_TIMESTAMP))throw std::runtime_error("Unobserved query was assumed to be a CPU sink");
    gpu.Begin();continuation::Attach(gpu.list.Get());twinmeleon::downstream_replay::deferred_commands_enabled=true;
    gpu.list->EndQuery(query.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0);gpu.list->ResolveQueryData(query.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,1,terminal.Get(),0);
    Check(gpu.list->Close(),"deferred query close");cross_queue_rejected=false;twinmeleon::downstream_replay::route_observer=&callbacks;
    ID3D12CommandList* query_commands[]={gpu.list.Get()};continuation::SubmitPlainDeferred(gpu.queue.Get(),1,query_commands);
    Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"deferred query signal");WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    if(cross_queue_rejected || !ngx_command_tape::CpuQuerySink(query.Get(),D3D12_QUERY_TYPE_TIMESTAMP))throw std::runtime_error("Observed CPU query was not preserved");
    Check(terminal->Map(0,&none,&data),"deferred query result");const auto timestamp=*static_cast<const UINT64*>(data);terminal->Unmap(0,&none);
    if(!timestamp)throw std::runtime_error("Native timestamp query did not execute");
    twinmeleon::downstream_replay::route_observer=nullptr;twinmeleon::downstream_replay::deferred_commands_enabled=false;continuation::Detach(gpu.list.Get());continuation::Retire();
    gpu.Begin();continuation::Attach(gpu.list.Get());twinmeleon::downstream_replay::deferred_commands_enabled=true;
    gpu.list->EndQuery(query.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0);gpu.list->ResolveQueryData(query.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,1,original.Get(),0);
    gpu.Submit();twinmeleon::downstream_replay::deferred_commands_enabled=false;continuation::Detach(gpu.list.Get());
    if(ngx_command_tape::CpuQuerySink(query.Get(),D3D12_QUERY_TYPE_TIMESTAMP))throw std::runtime_error("GPU-consumed query was still treated as CPU-only");
    gpu.Begin();continuation::Attach(gpu.list.Get());twinmeleon::downstream_replay::deferred_commands_enabled=true;
    gpu.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);continuation::Split(gpu.list.Get(),91);
    auto chain=continuation::Find(gpu.list.Get());auto tail=chain->segments.back().list;continuation::Attach(tail.Get());
    const auto canonical=continuation::FindDeferred(tail.Get());
    if(canonical.owner!=chain || canonical.tape!=chain->tape || canonical.tape->operations.empty())throw std::runtime_error("Continuation sidecar shadowed inherited parent bindings");
    Check(gpu.list->Close(),"canonical continuation close");twinmeleon::downstream_replay::route_observer=&callbacks;
    auto private_tail=continuation::CompileDeferred(gpu.queue.Get(),tail.Get());
    if(!private_tail || ngx_command_tape::applied_topology!=D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST || ngx_command_tape::topology_bindings!=1)
        throw std::runtime_error("Canonical tail did not replay its inherited topology");
    ID3D12CommandList* inherited_commands[]={private_tail->list.Get()};gpu.queue->ExecuteCommandLists(1,inherited_commands);
    Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"canonical continuation signal");WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    twinmeleon::downstream_replay::route_observer=nullptr;twinmeleon::downstream_replay::deferred_commands_enabled=false;continuation::Detach(tail.Get());continuation::Detach(gpu.list.Get());
    shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;shape.Width=shape.Height=4;shape.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
    shape.Format=DXGI_FORMAT_R8G8B8A8_UNORM;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    auto a=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_RENDER_TARGET),b=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
    D3D12_DESCRIPTOR_HEAP_DESC heap_shape{};heap_shape.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;heap_shape.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> heap;
    Check(gpu.device->CreateDescriptorHeap(&heap_shape,IID_PPV_ARGS(&heap)),"deferred test RTV heap");const auto handle=heap->GetCPUDescriptorHandleForHeapStart();
    static UINT descriptor_copies=0;descriptor_copies=0;
    callbacks.copy_views=[](ID3D12Device*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,const UINT*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,const UINT*,D3D12_DESCRIPTOR_HEAP_TYPE)noexcept{++descriptor_copies;};
    twinmeleon::downstream_replay::route_observer=&callbacks;
    gpu.device->CreateRenderTargetView(a.Get(),nullptr,handle);auto frozen=ngx_command_tape::Freeze(gpu.list.Get(),D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1,&handle);
    twinmeleon::downstream_replay::route_observer=nullptr;if(descriptor_copies!=1)throw std::runtime_error("Frozen descriptor metadata was not retained");
    gpu.device->CreateRenderTargetView(b.Get(),nullptr,handle);
    const auto pool_heaps=twinmeleon::downstream_replay::failure_context::capture_pool_created[D3D12_DESCRIPTOR_HEAP_TYPE_RTV].load();
    SIZE_T reusable_slot=0;
    for(unsigned i=0;i<10000;++i) {
        auto scratch=ngx_command_tape::Freeze(gpu.list.Get(),D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1,&handle);
        if(scratch->values[0].ptr==frozen->values[0].ptr)throw std::runtime_error("Live snapshot slot was reused");
        if(i && scratch->values[0].ptr!=reusable_slot)throw std::runtime_error("Retired snapshot slot was not reused");
        reusable_slot=scratch->values[0].ptr;
    }
    if(twinmeleon::downstream_replay::failure_context::capture_pool_created[D3D12_DESCRIPTOR_HEAP_TYPE_RTV].load()!=pool_heaps)
        throw std::runtime_error("Sequential snapshots created more native descriptor heaps");
    gpu.Begin();const FLOAT red[]={1,0,0,1},green[]={0,1,0,1};gpu.list->ClearRenderTargetView(frozen->values[0],red,0,nullptr);gpu.list->ClearRenderTargetView(handle,green,0,nullptr);gpu.Submit();
    gpu.Verify(a.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,0xff0000ff);gpu.Verify(b.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,0xff00ff00);
    std::cout<<"{\"pooledSnapshotReuse\":true,\"sequentialSnapshots\":10000,\"extraNativeHeaps\":0,\"liveSnapshotGpuBytesVerified\":true}"<<std::endl;
    #include "render_pass_tape_test.inl"
    {
        std::array<ComPtr<ID3D12CommandAllocator>,2> cleanup_allocators;
        std::array<ComPtr<ID3D12GraphicsCommandList>,2> cleanup_lists;
        for(unsigned i=0;i<2;++i) {
            Check(gpu.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&cleanup_allocators[i])),"detach callback allocator");
            Check(gpu.device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,cleanup_allocators[i].Get(),nullptr,IID_PPV_ARGS(&cleanup_lists[i])),"detach callback list");
            Check(cleanup_lists[i]->Close(),"detach callback close");continuation::Attach(cleanup_lists[i].Get());
        }
        bool called=false;
        struct ReentrantRelease {
            ID3D12GraphicsCommandList* child=nullptr;bool* called=nullptr;
            ~ReentrantRelease(){continuation::Detach(child);*called=true;}
        };
        auto on_release=std::make_shared<ReentrantRelease>();on_release->child=cleanup_lists[1].Get();on_release->called=&called;
        auto cleanup_parent=continuation::Find(cleanup_lists[0].Get());
        cleanup_parent->tape->operations.emplace_back([hold=on_release](ID3D12GraphicsCommandList*){});
        cleanup_parent.reset();on_release.reset();
        continuation::Detach(cleanup_lists[0].Get());
        {std::scoped_lock lock(continuation::registry_mutex);
            if(!called || continuation::registry.contains(cleanup_lists[0].Get()) || continuation::registry.contains(cleanup_lists[1].Get()))
                throw std::runtime_error("Detach did not release its child callback outside the registry lock");}
        std::cout<<"{\"detachReentrantRelease\":true}"<<std::endl;
    }
    PartialReplayTest(gpu,callbacks);
    DownstreamWritesTest(gpu,callbacks);
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i){SIZE_T bytes=0;Check(messages->GetMessage(i,nullptr,&bytes),"deferred message size");std::vector<BYTE> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes),"deferred message");if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"{\"deferredCommandTape\":true,\"reverseSubmissionOrder\":true,\"nativeAndPrivateGpuBytesVerified\":true,\"nativeProducerBeforePrivateConsumerVerified\":true,\"overwrittenRtvSnapshot\":true,\"apiErrors\":0}"<<std::endl;
}
