#include "operation_sequence_test.inl"
void PartialReplayTest(Gpu& gpu,twinmeleon::downstream_replay::route_callbacks callbacks) {
    OperationSequenceTest();
    OperationSequenceSubmissionTest(gpu,callbacks);
    using twinmeleon::downstream_replay::unsupported_operation;
    static std::string diagnostic_order;
    diagnostic_order.clear();
    callbacks.diagnostic_after_original=[](auto*)noexcept{diagnostic_order+='A';};
    twinmeleon::downstream_replay::route_observer=&callbacks;
    ngx_command_tape::RecordedOperation ordered([](auto*){diagnostic_order+='P';},[](auto*){diagnostic_order+='O';});
    ordered(gpu.list.Get());
    if(diagnostic_order!="POA")throw std::runtime_error("Pixel diagnostic reference preceded the original operation");
    callbacks.diagnostic_after_original=nullptr;
    twinmeleon::downstream_replay::compatibility_record compatibility;
    if(!compatibility.skip("DispatchRays") || compatibility.skip("DispatchRays") || compatibility.skipped!=2 ||
        compatibility.snapshot().operations.size()!=1)throw std::runtime_error("Partial replay warnings are not deduplicated");
    static UINT warnings=0,supported=0,originals=0;warnings=supported=originals=0;
    callbacks.unsupported=[](const char*)noexcept{++warnings;};
    twinmeleon::downstream_replay::route_observer=&callbacks;
    ngx_command_tape::RecordedOperation missing([](auto*){throw unsupported_operation("test missing contract");},[](auto*){++originals;});
    ngx_command_tape::RecordedOperation next([](auto*){++supported;},[](auto*){++originals;});
    missing(gpu.list.Get());next(gpu.list.Get());
    if(warnings!=1 || supported!=1 || originals!=2)throw std::runtime_error("Unsupported work stopped a supported neighbour or changed native call count");
    bool real_error=false;
    try {
        ngx_command_tape::RecordedOperation broken([](auto*){throw std::runtime_error("actual GPU preparation failure");},[](auto*){++originals;});
        broken(gpu.list.Get());
    }catch(const std::runtime_error& error){real_error=std::string(error.what())=="actual GPU preparation failure";}
    if(!real_error || warnings!=1 || originals!=2)throw std::runtime_error("Unexpected failure was hidden as partial output");
    twinmeleon::downstream_replay::route_observer=nullptr;

    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;shape.Width=256;shape.Height=shape.DepthOrArraySize=shape.MipLevels=1;
    shape.SampleDesc.Count=1;shape.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_DEFAULT;
    ComPtr<ID3D12Resource> target;Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&target)),"partial test target");
    memory.Type=D3D12_HEAP_TYPE_UPLOAD;ComPtr<ID3D12Resource> upload;
    Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload)),"partial test upload");
    void* bytes=nullptr;const D3D12_RANGE empty{0,0};Check(upload->Map(0,&empty,&bytes),"partial test upload map");std::fill_n(static_cast<UINT*>(bytes),64,37);upload->Unmap(0,nullptr);
    gpu.Begin();continuation::Attach(gpu.list.Get());twinmeleon::downstream_replay::deferred_commands_enabled=true;
    gpu.list->CopyBufferRegion(target.Get(),0,upload.Get(),0,256);
    ComPtr<ID3D12GraphicsCommandList2> immediate;Check(gpu.list.As(&immediate),"partial native-only interface");
    // MARKER_OUT orders this write after the preceding copy has completed.
    D3D12_WRITEBUFFERIMMEDIATE_PARAMETER write{target->GetGPUVirtualAddress(),61};auto mode=D3D12_WRITEBUFFERIMMEDIATE_MODE_MARKER_OUT;
    immediate->WriteBufferImmediate(1,&write,&mode);write.Value=99;
    gpu.list->CopyBufferRegion(target.Get(),4,upload.Get(),4,252);
    Check(gpu.list->Close(),"partial test close");
    callbacks.copy_buffer=[](auto*,auto*,auto,auto*,auto,auto)noexcept{++supported;};
    callbacks.before_copy=[](auto*,auto*,auto*)noexcept{};
    twinmeleon::downstream_replay::route_observer=&callbacks;
    auto prepared=continuation::CompileDeferred(gpu.queue.Get(),gpu.list.Get());
    if(!prepared || warnings!=2 || supported!=3)throw std::runtime_error("Native-only command cancelled adjacent supported GPU work");
    ID3D12CommandList* submit[]={prepared->list.Get()};gpu.queue->ExecuteCommandLists(1,submit);
    Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"partial test signal");WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    twinmeleon::downstream_replay::route_observer=nullptr;twinmeleon::downstream_replay::deferred_commands_enabled=false;
    continuation::Detach(gpu.list.Get());
    // Verify the first word separately: the captured value was 61, not 99.
    memory.Type=D3D12_HEAP_TYPE_READBACK;ComPtr<ID3D12Resource> readback;
    Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)),"partial test readback");
    gpu.Begin();auto before=Transition(target.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_SOURCE);gpu.list->ResourceBarrier(1,&before);
    gpu.list->CopyResource(readback.Get(),target.Get());gpu.Submit();const D3D12_RANGE read{0,256};Check(readback->Map(0,&read,&bytes),"partial test readback map");
    const auto* values=static_cast<UINT*>(bytes);const auto first=values[0],second=values[1],last=values[63];
    const bool correct=first==61 && std::all_of(values+1,values+64,[](UINT value){return value==37;});readback->Unmap(0,nullptr);
    if(!correct)throw std::runtime_error("Partial replay native data differed first="+std::to_string(first)+", second="+std::to_string(second)+", last="+std::to_string(last));
    // Suspended/resumed passes have no private normalization. Keep the
    // original paired passes, then resume supported neighbours.
    D3D12_RESOURCE_DESC texture_shape{};texture_shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;texture_shape.Width=texture_shape.Height=8;
    texture_shape.DepthOrArraySize=texture_shape.MipLevels=1;texture_shape.SampleDesc.Count=1;texture_shape.Format=DXGI_FORMAT_R8G8B8A8_UNORM;texture_shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    auto color=Texture(gpu.device.Get(),texture_shape,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
    D3D12_DESCRIPTOR_HEAP_DESC heap_shape{};heap_shape.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;heap_shape.NumDescriptors=1;
    ComPtr<ID3D12DescriptorHeap> heap;Check(gpu.device->CreateDescriptorHeap(&heap_shape,IID_PPV_ARGS(&heap)),"native-only pass heap");
    D3D12_RENDER_PASS_RENDER_TARGET_DESC pass{};pass.cpuDescriptor=heap->GetCPUDescriptorHandleForHeapStart();gpu.device->CreateRenderTargetView(color.Get(),nullptr,pass.cpuDescriptor);
    pass.BeginningAccess.Type=D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_PRESERVE;pass.EndingAccess.Type=D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE;
    ComPtr<ID3D12GraphicsCommandList4> pass_list;Check(gpu.list.As(&pass_list),"native-only pass interface");
    gpu.Begin();for(const auto flags:{D3D12_RENDER_PASS_FLAG_SUSPENDING_PASS,D3D12_RENDER_PASS_FLAG_RESUMING_PASS}){pass_list->BeginRenderPass(1,&pass,nullptr,flags);pass_list->EndRenderPass();}gpu.Submit();
    ComPtr<ID3D12InfoQueue> native_messages;Check(gpu.device.As(&native_messages),"native pass control info queue");
    for(UINT64 i=0;i<native_messages->GetNumStoredMessages();++i){SIZE_T count=0;Check(native_messages->GetMessage(i,nullptr,&count),"native pass message size");std::vector<BYTE> storage(count);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(native_messages->GetMessage(i,message,&count),"native pass message");if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(std::string("Native pass control: ")+message->pDescription);}
    gpu.Begin();continuation::Attach(gpu.list.Get());twinmeleon::downstream_replay::deferred_commands_enabled=true;
    for(const auto flags:{D3D12_RENDER_PASS_FLAG_SUSPENDING_PASS,D3D12_RENDER_PASS_FLAG_RESUMING_PASS}){pass_list->BeginRenderPass(1,&pass,nullptr,flags);pass_list->EndRenderPass();}
    continuation::Find(gpu.list.Get())->tape->operations.emplace_back([](auto*){++supported;});
    Check(gpu.list->Close(),"native-only pass close");twinmeleon::downstream_replay::route_observer=&callbacks;
    prepared=continuation::CompileDeferred(gpu.queue.Get(),gpu.list.Get());
    if(!prepared || warnings!=4 || supported!=4 || twinmeleon::downstream_replay::native_only_render_pass)
        throw std::runtime_error("Native-only render pass did not resume supported work");
    submit[0]=prepared->list.Get();gpu.queue->ExecuteCommandLists(1,submit);Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"native-only pass signal");
    WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    twinmeleon::downstream_replay::route_observer=nullptr;twinmeleon::downstream_replay::deferred_commands_enabled=false;continuation::Detach(gpu.list.Get());
    std::cout<<"{\"partialReplay\":true,\"supportedNeighboursContinue\":true,\"nativeCallsOnce\":true,\"nativeOnlyArgumentsFrozen\":true,\"nativeOnlyRenderPass\":true,\"unexpectedFailurePreserved\":true}"<<std::endl;
}
