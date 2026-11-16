struct DeferredBinding {std::shared_ptr<State> owner;std::shared_ptr<ngx_command_tape::Tape> tape;};
inline DeferredBinding FindDeferred(ID3D12CommandList* command) {
    std::scoped_lock lock(registry_mutex);
    for(const auto& [root,owner]:registry) {
        for(std::size_t i=0;i<owner->segments.size();++i)if(command==owner->segments[i].list.Get())
            return {owner,i+1<owner->segments.size()?owner->segments[i+1].prefix_tape:owner->tape};
    }
    // ReShade also observes a continuation's construction and can register
    // that physical list independently. Its partial sidecar does not own the
    // inherited bindings; prefer the parent continuation chain above.
    const auto own=registry.find(reinterpret_cast<ID3D12GraphicsCommandList*>(command));
    if(own!=registry.end())return {own->second,own->second->segments.empty()?own->second->tape:own->second->segments.front().prefix_tape};
    return {};
}
inline std::shared_ptr<RecordingObjects> CompileDeferred(ID3D12CommandQueue* queue,ID3D12CommandList* command) {
    const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(!ngx_command_tape::Enabled() || twinmeleon::downstream_replay::failure_context::stopped.load(std::memory_order_acquire) ||
        !tap || !tap->execution_active || !tap->execution_active())return {};
    const auto binding=FindDeferred(command);
    if(binding.tape && binding.tape->opaque) {
        static std::atomic<bool> reported=false;
        if(binding.owner && binding.owner->segments.empty() && !binding.tape->operations.empty() && !reported.exchange(true))
            twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::info,
                "{\"event\":\"postfx_opaque_native_recording_preserved\",\"command_list\":"+
                std::to_string(reinterpret_cast<uintptr_t>(command))+",\"captured_operations\":"+
                std::to_string(binding.tape->operations.size())+",\"action\":\"submit_original_list\"}");
        return {};
    }
    if(!binding.owner || !binding.tape){
        // Every miss still enters the existing period counters; retain one
        // detailed origin without synchronous disk IO on the render path.
        static std::atomic<bool> reported=false;
        if(!reported.exchange(true,std::memory_order_relaxed)) {
            std::string details="{\"event\":\"g3_uncaptured_submission\",\"list\":"+std::to_string(reinterpret_cast<uintptr_t>(command))+
                ",\"queue\":"+std::to_string(reinterpret_cast<uintptr_t>(queue))+",\"queue_type\":"+std::to_string(queue->GetDesc().Type)+
                ",\"list_type\":"+std::to_string(command->GetType())+",\"thread\":"+std::to_string(GetCurrentThreadId())+",\"stack\":[";
            void* frames[16]{};const auto count=CaptureStackBackTrace(0,16,frames,nullptr);
            for(USHORT i=0;i<count;++i){if(i)details+=',';details+=std::to_string(reinterpret_cast<uintptr_t>(frames[i]));}
            details+=']';if(ngx_command_tape::failure_origin)details+=ngx_command_tape::failure_origin();
            twinmeleon::logging::Write(twinmeleon::logging::Level::error,details+'}');
        }
        tap->unsupported("uncaptured downstream command list");return {};
    }
    if(queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT) {
        bool dependent=false;
        if(tap->dependent_resource)for(auto* resource:binding.tape->references)if(resource)dependent|=tap->dependent_resource(resource);
        if(const auto address=twinmeleon::downstream_replay::address_dependency.load(std::memory_order_acquire))
            for(const auto value:binding.tape->addresses)dependent|=address(value);
        if(!dependent && queue->GetDesc().Type==D3D12_COMMAND_LIST_TYPE_COPY)return {};
        const auto reason=std::string("non-Direct queue downstream dependency requires synchronization mapping type=")+std::to_string(queue->GetDesc().Type);
        tap->unsupported(reason.c_str());return {};
    }
    twinmeleon::downstream_replay::command_replay_scope replay;
    twinmeleon::downstream_replay::interleaved_commands_scope interleaved;
    ngx_command_tape::DiagnosticOrigin origin(binding.tape->draw_origin,command);
    twinmeleon::downstream_replay::operation_trace::batch operation_batch;
    const twinmeleon::downstream_replay::failure_context::Scope fault("prepare",0,
        reinterpret_cast<ID3D12GraphicsCommandList*>(command),queue);
    try {
        ComPtr<ID3D12Device> device;Check(queue->GetDevice(IID_PPV_ARGS(&device)),"deferred replay device");
        auto recording=AcquireRecording(*binding.owner,device.Get(),D3D12_COMMAND_LIST_TYPE_DIRECT);
        recording->captured=binding.tape;ngx_command_tape::BeginDiagnostics();tap->begin_commands(recording->list.Get());
        for(const auto& operation:binding.tape->operations) {
            if(twinmeleon::downstream_replay::failure_context::stopped.load(std::memory_order_acquire))break;
            operation(recording->list.Get());
            if(!tap->execution_active()) {
                static std::atomic<bool> reported=false;
                if(!reported.exchange(true))twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::error,
                    "{\"event\":\"g3_recording_stopped\""+ngx_command_tape::Diagnostics()+"}");
                break;
            }
        }
        const bool work=tap->end_commands(recording->list.Get());
        Check(recording->list->Close(),"deferred replay Close");
        if(twinmeleon::downstream_replay::failure_context::stopped.load(std::memory_order_acquire) || !tap->execution_active())return {};
        // The caller still submits the original list when private work is
        // empty. Its unsupported operations must remain visible in the UI.
        if(!work){operation_batch.commit();return {};}
        ID3D12CommandList* submitted[]={recording->list.Get()};
        if(tap->submitted)tap->submitted(queue,1,submitted);
        if(twinmeleon::downstream_replay::failure_context::stopped.load(std::memory_order_acquire) || !tap->execution_active())return {};
        operation_batch.commit();
        return recording;
    } catch(const std::runtime_error& error) {
        const auto message=std::string("execution-ordered command preparation: ")+error.what();
        twinmeleon::downstream_replay::failure_context::stopped.store(true,std::memory_order_release);
        if(tap->failure){tap->failure(message.c_str());return {};}
        throw;
    } catch(const std::bad_alloc& error) {
        twinmeleon::downstream_replay::failure_context::stopped.store(true,std::memory_order_release);
        if(tap->failure){tap->failure(error.what());return {};}
        throw;
    }
}
inline void RetainDeferred(ID3D12CommandQueue* queue,std::vector<std::shared_ptr<RecordingObjects>> recordings) {
    if(recordings.empty())return;
    QueueState* entry;
    {std::scoped_lock lock(retirement_mutex);entry=&queues[queue];entry->queue=queue;}
    std::scoped_lock lock(entry->mutex);
    if(!entry->fence) {
        ComPtr<ID3D12Device> device;Check(queue->GetDevice(IID_PPV_ARGS(&device)),"deferred retirement device");
        Check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&entry->fence)),"deferred retirement fence");
    }
    Retirement item{};item.value=++entry->value;item.private_commands=std::move(recordings);
    Check(queue->Signal(entry->fence.Get(),item.value),"deferred retirement signal");entry->pending.push_back(std::move(item));
}
inline void CommitList(ID3D12CommandQueue*,ID3D12CommandList*);
inline void SubmitPlainDeferred(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList*const* lists) {
    std::vector<ID3D12CommandList*> expanded;
    std::vector<std::shared_ptr<RecordingObjects>> retained;
    for(UINT i=0;i<count;++i) {
        auto prepared=CompileDeferred(queue,lists[i]);
        CommitList(queue,lists[i]);
        if(prepared){expanded.push_back(prepared->list.Get());retained.push_back(std::move(prepared));}
        else expanded.push_back(lists[i]);
    }
    SubmitObserved(queue,static_cast<UINT>(expanded.size()),expanded.data());RetainDeferred(queue,std::move(retained));
}
