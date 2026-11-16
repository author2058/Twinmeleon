namespace capture_failure_test {
using Clear=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,D3D12_CPU_DESCRIPTOR_HANDLE,const FLOAT*,UINT,const D3D12_RECT*);
inline Clear original_clear=nullptr;
inline unsigned native_clears=0,failures=0,attempts=0;
inline D3D12_DESCRIPTOR_HEAP_TYPE fail_type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
void STDMETHODCALLTYPE CountClear(ID3D12GraphicsCommandList* list,D3D12_CPU_DESCRIPTOR_HANDLE view,const FLOAT* values,UINT count,const D3D12_RECT* rects) {
    ++native_clears;original_clear(list,view,values,count,rects);
}
inline void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
}
void CaptureFailureTest(const wchar_t* log_directory) {
    using namespace capture_failure_test;
    namespace replay=twinmeleon::downstream_replay;
    namespace log=twinmeleon::logging;
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"capture failure debug");debug->EnableDebugLayer();
    Require(log::Configure(log_directory,"game"),"capture failure log setup");
    Gpu gpu;ComPtr<ID3D12InfoQueue> messages;Check(gpu.device.As(&messages),"capture failure validation queue");
    Check(gpu.list->Close(),"capture failure initial close");
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;shape.Width=shape.Height=8;
    shape.DepthOrArraySize=shape.MipLevels=1;shape.SampleDesc.Count=1;
    shape.Format=DXGI_FORMAT_R32_FLOAT;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    auto color=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
    shape.Format=DXGI_FORMAT_D32_FLOAT;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    auto depth=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_DEPTH_WRITE);
    D3D12_DESCRIPTOR_HEAP_DESC heap_shape{};heap_shape.NumDescriptors=1;heap_shape.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    ComPtr<ID3D12DescriptorHeap> rtv,dsv;Check(gpu.device->CreateDescriptorHeap(&heap_shape,IID_PPV_ARGS(&rtv)),"capture fixture RTV");
    heap_shape.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;Check(gpu.device->CreateDescriptorHeap(&heap_shape,IID_PPV_ARGS(&dsv)),"capture fixture DSV");
    const auto color_view=rtv->GetCPUDescriptorHandleForHeapStart(),depth_view=dsv->GetCPUDescriptorHandleForHeapStart();
    gpu.device->CreateRenderTargetView(color.Get(),nullptr,color_view);gpu.device->CreateDepthStencilView(depth.Get(),nullptr,depth_view);
    replay::route_callbacks callbacks{};
    callbacks.failure=[](const char*) noexcept{++failures;};
    callbacks.execution_active=[]()noexcept{return !replay::failure_context::stopped.load();};
    callbacks.targets=[](ID3D12GraphicsCommandList*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,BOOL,const D3D12_CPU_DESCRIPTOR_HANDLE*)noexcept{};
    callbacks.clear_target=[](ID3D12GraphicsCommandList*,D3D12_CPU_DESCRIPTOR_HANDLE,const FLOAT*,UINT,const D3D12_RECT*)noexcept{};
    callbacks.clear_depth=[](ID3D12GraphicsCommandList*,D3D12_CPU_DESCRIPTOR_HANDLE,D3D12_CLEAR_FLAGS,FLOAT,UINT8,UINT,const D3D12_RECT*)noexcept{};
    continuation::report=[](const char*,const std::string&){};continuation::enabled=true;
    continuation::original_execute=reinterpret_cast<continuation::Execute>((*reinterpret_cast<void***>(gpu.queue.Get()))[10]);
    struct Restore {
        Gpu& gpu;
        ~Restore(){ngx_command_tape::descriptor_allocation_test=nullptr;replay::route_observer=nullptr;
            replay::deferred_commands_enabled=false;replay::failure_context::stopped=false;
            continuation::Detach(gpu.list.Get());continuation::queues.erase(gpu.queue.Get());continuation::enabled=false;log::Shutdown();}
    } restore{gpu};
    // Exercise real generated routes. Failure must happen before the original
    // call, stop all later captures, and still produce the native GPU pixels.
    for(unsigned variant=0;variant<3;++variant) {
        gpu.Begin();continuation::Attach(gpu.list.Get());auto state=continuation::Find(gpu.list.Get());
        original_clear=reinterpret_cast<Clear>(state->original[48]);state->original[48]=reinterpret_cast<void*>(&CountClear);
        attempts=failures=native_clears=0;replay::failure_context::stopped=false;
        replay::route_observer=&callbacks;replay::deferred_commands_enabled=true;
        fail_type=variant?D3D12_DESCRIPTOR_HEAP_TYPE_DSV:D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        ngx_command_tape::descriptor_allocation_test=[](auto type){++attempts;return type==fail_type?E_OUTOFMEMORY:S_OK;};
        const float value=0.375F;const FLOAT values[]={value,value,value,value};
        const auto live=ngx_command_tape::descriptor_live[D3D12_DESCRIPTOR_HEAP_TYPE_RTV].load();
        if(variant==1)gpu.list->OMSetRenderTargets(1,&color_view,FALSE,&depth_view);
        if(variant==2)gpu.list->ClearDepthStencilView(depth_view,D3D12_CLEAR_FLAG_DEPTH,value,0,0,nullptr);
        gpu.list->ClearRenderTargetView(color_view,values,0,nullptr);
        const auto failed_attempts=attempts;
        gpu.list->ClearRenderTargetView(color_view,values,0,nullptr);
        Require(failures==1 && replay::failure_context::stopped && !ngx_command_tape::Capturing(),"capture failure was not latched once");
        Require(attempts==failed_attempts && native_clears==2,"capture resumed or native call count changed");
        Require(state->tape->operations.empty(),"incomplete capture entered command tape");
        Require(ngx_command_tape::descriptor_live[D3D12_DESCRIPTOR_HEAP_TYPE_RTV].load()==live,"partial RTV snapshot survived failed DSV snapshot");
        Check(gpu.list->Close(),"failed capture native close");
        ID3D12CommandList* lists[]={gpu.list.Get()};
        continuation::SubmitPlainDeferred(gpu.queue.Get(),1,lists);
        Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"capture failure native fence");
        WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
        state->original[48]=reinterpret_cast<void*>(original_clear);continuation::Detach(gpu.list.Get());state.reset();
        replay::route_observer=nullptr;replay::deferred_commands_enabled=false;ngx_command_tape::descriptor_allocation_test=nullptr;
        unsigned bits=0;memcpy(&bits,&value,4);gpu.Verify(color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,bits);
        if(variant==2)gpu.Verify(depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,bits);
    }
    // A failed private preparation discards its unsubmitted replacement and
    // sends the intact original list. It must not submit a partly built list.
    replay::failure_context::stopped=false;gpu.Begin();continuation::Attach(gpu.list.Get());
    const FLOAT native_value[]={0.5F,0.5F,0.5F,0.5F};
    gpu.list->ClearRenderTargetView(color_view,native_value,0,nullptr);
    auto prepared_state=continuation::Find(gpu.list.Get());
    prepared_state->tape->operations.emplace_back([](auto*){throw std::runtime_error("injected private preparation allocation failure");});
    callbacks.begin_commands=[](ID3D12GraphicsCommandList*)noexcept{};
    callbacks.end_commands=[](ID3D12GraphicsCommandList*)noexcept{return false;};
    replay::route_observer=&callbacks;replay::deferred_commands_enabled=true;failures=0;
    Check(gpu.list->Close(),"prepare failure native close");
    ID3D12CommandList* intact[]={gpu.list.Get()};continuation::SubmitPlainDeferred(gpu.queue.Get(),1,intact);
    Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"prepare failure native fence");
    WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    Require(failures==1 && replay::failure_context::stopped,"private preparation failure was not contained");
    replay::route_observer=nullptr;replay::deferred_commands_enabled=false;
    continuation::Detach(gpu.list.Get());prepared_state.reset();
    unsigned half_bits=0;const float half=0.5F;memcpy(&half_bits,&half,4);
    gpu.Verify(color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,half_bits);
    // Known optional allocation failure is contained; programming errors are
    // not rewritten as success. No native call is inside this boundary.
    replay::failure_context::stopped=false;replay::deferred_commands_enabled=true;replay::route_observer=&callbacks;failures=0;
    ngx_command_tape::Capture(48,gpu.list.Get(),[]{throw std::bad_alloc();});
    Require(failures==1 && replay::failure_context::stopped,"optional CPU allocation escaped");
    replay::failure_context::stopped=false;
    bool preserved=false;
    try{ngx_command_tape::Capture(48,gpu.list.Get(),[]{throw std::logic_error("unchanged programming failure");});}
    catch(const std::logic_error& error){preserved=std::string(error.what())=="unchanged programming failure";}
    Require(preserved && !replay::failure_context::stopped,"unexpected exception was swallowed");
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i){SIZE_T bytes=0;Check(messages->GetMessage(i,nullptr,&bytes),"failure test message size");std::vector<BYTE> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes),"failure test message");if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"{\"captureFailureIsolation\":true,\"nativePixelsVerified\":true,\"nativeCallsOnce\":true,\"failedCaptureNotSubmitted\":true,\"prepareFailureNativeGpuVerified\":true,\"noFurtherDescriptorAllocations\":true,\"partialSnapshotReleased\":true,\"unexpectedExceptionPreserved\":true,\"apiErrors\":0}"<<std::endl;
}
