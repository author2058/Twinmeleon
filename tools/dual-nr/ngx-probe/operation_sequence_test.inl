void OperationSequenceTest() {
    namespace trace=twinmeleon::downstream_replay::operation_trace;
    const auto previous=twinmeleon::downstream_replay::route_observer.exchange(nullptr);
    const auto now=trace::clock::now();
    trace::request(true);trace::begin_frame(now);
    const ngx_command_tape::RecordedOperation good([](auto*){}, {},12);
    const ngx_command_tape::RecordedOperation bad([](auto*){
        throw twinmeleon::downstream_replay::unsupported_operation("sample missing contract");
    },{},76);
    const ngx_command_tape::RecordedOperation earlier([](auto*){
        throw twinmeleon::downstream_replay::unsupported_operation("earlier frame only");
    },{},74);
    {trace::batch batch;bad(nullptr);earlier(nullptr);batch.commit();}
    trace::publish(10,1);
    trace::present(now);
    trace::begin_frame(now+std::chrono::milliseconds(500));
    {trace::batch batch;good(nullptr);batch.commit();}
    trace::publish(11,2);
    trace::present(now+std::chrono::milliseconds(500));
    trace::begin_frame(now+std::chrono::milliseconds(999));
    {trace::batch batch;bad(nullptr);batch.commit();}
    trace::publish(12,3);
    trace::present(now+std::chrono::milliseconds(999));
    if(trace::read().serial || trace::read().period.frames)
        throw std::runtime_error("Operation statistics published an unfinished period");
    trace::begin_frame(now+std::chrono::seconds(1));
    { trace::batch batch;good(nullptr);bad(nullptr);good(nullptr);batch.commit(); }
    { trace::batch batch;bad(nullptr);batch.commit(); }
    trace::publish(17,5);trace::present(now+std::chrono::seconds(1));const auto first=trace::read();
    if(first.source!=17 || first.serial!=5 || first.operations.size()!=4 || first.failures.size()!=2 ||
        first.operations[0].kind!=12 || first.operations[0].failure ||
        first.operations[1].kind!=76 || first.operations[1].failure!=1 ||
        first.operations[2].kind!=12 || first.operations[2].failure ||
        first.operations[3].kind!=76 || first.operations[3].failure!=2 ||
        first.failures[0]!="sample missing contract" || trace::numbered("outside")!="#0 outside" ||
        first.period.frames!=4 || first.period.missing_frames!=3 || first.period.missing.size()!=2 ||
        first.period.missing[1].kind!=74 || first.period.missing[1].reason!="earlier frame only")
        throw std::runtime_error("Operation sequence lost order, type identity or failure detail");
    trace::begin_frame(now+std::chrono::milliseconds(1999));
    {trace::batch batch;good(nullptr);batch.commit();}
    trace::publish(99,99);
    trace::present(now+std::chrono::milliseconds(1999));
    if(trace::read().serial!=5)throw std::runtime_error("Operation snapshot refreshed more than once per second");
    trace::begin_frame(now+std::chrono::seconds(2));
    {
        trace::batch batch;const ngx_command_tape::RecordedOperation pass([](auto*){}, {},15);
        twinmeleon::downstream_replay::native_only_render_pass=1;pass(nullptr);
        twinmeleon::downstream_replay::native_only_render_pass=0;good(nullptr);batch.commit();
    }
    trace::publish(18,6);trace::present(now+std::chrono::seconds(2));const auto second=trace::read();
    if(second.operations.size()!=2 || !second.operations[0].failure || second.operations[1].failure || first.operations.size()!=4 ||
        second.period.frames!=2 || second.period.missing_frames!=1 || second.period.missing.size()!=1 || second.period.missing[0].kind!=15)
        throw std::runtime_error("Operation sequence failed native-only pass or frame isolation");
    {
        trace::batch batch;trace::begin_frame(now+std::chrono::seconds(3));good(nullptr);batch.commit();
    }
    trace::publish(19,7);
    trace::present(now+std::chrono::seconds(3));
    const auto clean=trace::read();
    if(clean.operations.size()!=1 || !clean.failures.empty() || clean.operations[0].failure ||
        clean.period.frames!=1 || clean.period.missing_frames || !clean.period.missing.empty())
        throw std::runtime_error("Current-frame snapshot retained historical failures or missed in-batch activation");
    trace::request(false);
    { trace::batch batch;good(nullptr);bad(nullptr);batch.commit(); }
    trace::publish(19,7);
    trace::present(now+std::chrono::seconds(4));
    if(!trace::read().operations.empty() || trace::read().period.frames)throw std::runtime_error("Closed panel kept operation capture enabled");
    trace::request(true);
    trace::present(now+std::chrono::seconds(4));
    trace::present(now+std::chrono::milliseconds(4999));
    trace::present(now+std::chrono::seconds(5));
    const auto native_only=trace::read();
    if(native_only.period.frames!=3 || native_only.period.missing_frames || !native_only.operations.empty())
        throw std::runtime_error("Native presentation without private replay never completed its statistics period");
    trace::begin_frame(now+std::chrono::seconds(6));
    trace::publish(1,1);trace::publish(2,2);trace::present(now+std::chrono::seconds(6));
    if(trace::read().period.frames!=1)throw std::runtime_error("Several private stages were counted as several game frames");
    trace::present(now+std::chrono::seconds(7),"recording failed");
    const auto failed=trace::read();
    if(failed.period.frames!=1 || failed.period.missing_frames!=1 || failed.period.missing.size()!=1 || failed.period.missing[0].reason!="recording failed")
        throw std::runtime_error("Failed private replay disappeared from the source presentation period");
    trace::present(now+std::chrono::seconds(8));
    if(trace::read().period.missing_frames || !trace::read().period.missing.empty())
        throw std::runtime_error("Empty native period retained a previous processing failure");
    trace::request(false);
    twinmeleon::downstream_replay::route_observer.store(previous);
    std::cout<<"{\"operationSequence\":true,\"submissionOrder\":true,\"perUseStatus\":true,\"failureDetails\":true,\"nativeOnlyPass\":true,\"frameIsolation\":true,\"oneSecondSampling\":true,\"periodFrameCount\":true,\"missingFramesCountedOnce\":true,\"periodHistoryIncludesUnsampledFrames\":true,\"periodFailuresDeduplicated\":true,\"periodReset\":true,\"inBatchActivation\":true,\"closedPanelCaptureOff\":true}"<<std::endl;
}

void OperationSequenceSubmissionTest(Gpu& gpu,twinmeleon::downstream_replay::route_callbacks callbacks) {
    namespace trace=twinmeleon::downstream_replay::operation_trace;
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;shape.Width=256;
    shape.Height=shape.DepthOrArraySize=shape.MipLevels=1;shape.SampleDesc.Count=1;shape.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_DEFAULT;ComPtr<ID3D12Resource> target;
    Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&target)),"sequence native-only target");
    gpu.Begin();continuation::Attach(gpu.list.Get());twinmeleon::downstream_replay::deferred_commands_enabled=true;
    ComPtr<ID3D12GraphicsCommandList2> immediate;Check(gpu.list.As(&immediate),"sequence native-only interface");
    D3D12_WRITEBUFFERIMMEDIATE_PARAMETER write{target->GetGPUVirtualAddress(),61};
    immediate->WriteBufferImmediate(1,&write,nullptr);Check(gpu.list->Close(),"sequence native-only close");
    const auto previous=twinmeleon::downstream_replay::route_observer.exchange(&callbacks);
    callbacks.end_commands=[](auto*)noexcept{return false;};callbacks.unsupported=[](const char*)noexcept{};
    const auto now=trace::clock::now();trace::request(true);trace::begin_frame(now);trace::begin_frame(now+std::chrono::seconds(1));
    const auto prepared=continuation::CompileDeferred(gpu.queue.Get(),gpu.list.Get());
    trace::publish(20,8);trace::present(now+std::chrono::seconds(1));const auto frame=trace::read();
    if(prepared || frame.operations.size()!=1 || frame.operations[0].kind!=66 || !frame.operations[0].failure || frame.failures[0]!="WriteBufferImmediate has no replay observer" ||
        frame.period.frames!=1 || frame.period.missing_frames!=1)
        throw std::runtime_error("Native-only command list lost its skipped operation in the UI sequence");
    ID3D12CommandList* lists[]={gpu.list.Get()};gpu.queue->ExecuteCommandLists(1,lists);
    Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"sequence native-only signal");WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    trace::request(false);twinmeleon::downstream_replay::route_observer.store(previous);
    twinmeleon::downstream_replay::deferred_commands_enabled=false;continuation::Detach(gpu.list.Get());
    std::cout<<"{\"operationSequenceNativeOnlySubmission\":true,\"skippedOperationRetained\":true}"<<std::endl;
}
