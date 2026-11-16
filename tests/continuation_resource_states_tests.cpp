#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "../tools/dual-nr/ngx-probe/continuation.hpp"
#include <dxgi1_6.h>
#include <cstdlib>
#include <iostream>
#include <atomic>
#include <thread>

namespace {
void check(bool value,const char* message) {
    if(!value){std::cerr<<message<<'\n';std::exit(EXIT_FAILURE);}
}
void states(ID3D12Resource* resource,const std::map<UINT,D3D12_RESOURCE_STATES>& expected) {
    std::map<UINT,D3D12_RESOURCE_STATES> actual;
    for(const auto& row:continuation::States(resource)) {
        check(row.resource.Get()==resource,"State lookup crossed resource identity");
        check(actual.emplace(row.subresource,row.state).second,"Duplicate subresource state");
    }
    check(actual==expected,"Submitted resource states changed their coverage semantics");
}
std::vector<D3D12_VIEWPORT> captured_viewports;
std::vector<D3D12_RECT> captured_rects;
std::vector<UINT> captured_constants;
std::vector<D3D12_VERTEX_BUFFER_VIEW> captured_vertices;
void STDMETHODCALLTYPE capture_viewports(ID3D12GraphicsCommandList*,UINT count,const D3D12_VIEWPORT* values) { captured_viewports.assign(values,values+count); }
void STDMETHODCALLTYPE capture_rects(ID3D12GraphicsCommandList*,UINT count,const D3D12_RECT* values) { captured_rects.assign(values,values+count); }
void STDMETHODCALLTYPE capture_constants(ID3D12GraphicsCommandList*,UINT root,UINT count,const void* values,UINT offset) {
    check(root==2 && offset==3,"Saved root constants lost their binding coordinates");
    const auto* words=static_cast<const UINT*>(values);captured_constants.assign(words,words+count);
}
void STDMETHODCALLTYPE capture_vertices(ID3D12GraphicsCommandList*,UINT slot,UINT count,const D3D12_VERTEX_BUFFER_VIEW* values) {
    check(slot==1,"Saved vertex buffers lost their first slot");captured_vertices.assign(values,values+count);
}
}

void run_continuation_resource_states_tests() {
    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory4> factory;ComPtr<IDXGIAdapter> adapter;ComPtr<ID3D12Device> device;
    check(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"State test factory failed");
    check(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter))),"State test WARP adapter failed");
    check(SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"State test device failed");
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width=64;desc.Height=64;desc.DepthOrArraySize=1;desc.MipLevels=3;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;
    std::array<ComPtr<ID3D12Resource>,3> resources;
    for(auto& resource:resources)check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&resource))),"State test texture failed");
    auto* a=resources[0].Get();auto* b=resources[1].Get();auto* absent=resources[2].Get();
    constexpr auto all=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    continuation::submitted_states.clear();
    continuation::InitialState(a,D3D12_RESOURCE_STATE_COMMON);
    continuation::InitialState(b,D3D12_RESOURCE_STATE_COPY_DEST);
    states(absent,{});
    continuation::CommitStates({{resources[0],2,D3D12_RESOURCE_STATE_COPY_SOURCE},
        {resources[0],all,D3D12_RESOURCE_STATE_COMMON},{resources[0],0,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE}});
    states(a,{{0,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE},{2,D3D12_RESOURCE_STATE_COPY_SOURCE},{all,D3D12_RESOURCE_STATE_COMMON}});
    states(b,{{all,D3D12_RESOURCE_STATE_COPY_DEST}});
    continuation::CommitStates({{resources[0],1,D3D12_RESOURCE_STATE_COPY_DEST}});
    states(a,{{0,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE},{1,D3D12_RESOURCE_STATE_COPY_DEST},{2,D3D12_RESOURCE_STATE_COPY_SOURCE},{all,D3D12_RESOURCE_STATE_COMMON}});
    continuation::InitialState(a,D3D12_RESOURCE_STATE_COPY_SOURCE);
    states(a,{{all,D3D12_RESOURCE_STATE_COPY_SOURCE}});
    continuation::ForgetResource(absent);
    continuation::ForgetResource(a);
    states(a,{});states(b,{{all,D3D12_RESOURCE_STATE_COPY_DEST}});
    continuation::CommitStates({{resources[0],2,D3D12_RESOURCE_STATE_COPY_SOURCE},
        {resources[0],all,D3D12_RESOURCE_STATE_COMMON},{resources[0],all,D3D12_RESOURCE_STATE_COPY_DEST}});
    states(a,{{2,D3D12_RESOURCE_STATE_COPY_SOURCE},{all,D3D12_RESOURCE_STATE_COPY_DEST}});
    continuation::submitted_states.clear();
    // Exercise independent recording objects while another object is attached
    // and detached. A lookup must retain its exact State across registry writes.
    constexpr unsigned readers=6, recordings=4096;
    std::array<ComPtr<ID3D12CommandAllocator>,readers+1> allocators;
    std::array<ComPtr<ID3D12GraphicsCommandList>,readers+1> lists;
    const bool was_enabled=continuation::enabled;continuation::enabled=true;
    for(unsigned i=0;i<lists.size();++i) {
        check(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocators[i]))),"Registry test allocator failed");
        check(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocators[i].Get(),nullptr,IID_PPV_ARGS(&lists[i]))),"Registry test command list failed");
        if(i<readers)continuation::Attach(lists[i].Get());
    }
    std::atomic<unsigned> waiting=0;
    std::atomic<bool> begin=false;
    std::array<std::thread,readers> workers;
    for(unsigned i=0;i<readers;++i)workers[i]=std::thread([&,i] {
        ++waiting;while(!begin.load())std::this_thread::yield();
        for(unsigned n=0;n<recordings;++n)lists[i]->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    });
    while(waiting.load()!=readers)std::this_thread::yield();
    begin=true;
    for(unsigned n=0;n<128;++n){continuation::Attach(lists.back().Get());continuation::Detach(lists.back().Get());}
    for(auto& worker:workers)worker.join();
    for(unsigned i=0;i<readers;++i) {
        const auto state=continuation::Find(lists[i].Get());
        check(state->source.Get()==lists[i].Get() && state->bindings.size()==recordings,"Concurrent registry lookup crossed or lost a recording");
        continuation::Detach(lists[i].Get());
        check(SUCCEEDED(lists[i]->Close()),"Registry test close failed after detach");
    }
    check(continuation::registry.empty(),"Registry test retained a detached list");
    // A live old State cannot make a detached or reattached object look like
    // its former registration. Lookup itself must not retain that State.
    continuation::Attach(lists.back().Get());
    auto old_state=continuation::Find(lists.back().Get());
    std::weak_ptr<continuation::State> old_weak=old_state;
    continuation::Detach(lists.back().Get());
    continuation::Attach(lists.back().Get());
    auto new_state=continuation::Find(lists.back().Get());
    check(new_state!=old_state,"Lookup returned the previous registration at the same list address");
    std::weak_ptr<continuation::State> new_weak=new_state;
    continuation::Detach(lists.back().Get());
    bool missing=false;
    try{(void)continuation::Find(lists.back().Get());}catch(const std::out_of_range&){missing=true;}
    check(missing,"Lookup returned a detached registration still held by another owner");
    new_state.reset();old_state.reset();
    check(old_weak.expired() && new_weak.expired(),"Lookup retained detached recording resources");
    check(continuation::registry.empty(),"Reattachment test retained a registration");
    // The saved callback owns its input after the application mutates its
    // arrays. Copies of the callback remain valid after the recording resets.
    continuation::Attach(lists.back().Get());
    auto captured_state=continuation::Find(lists.back().Get());
    captured_state->original[21]=reinterpret_cast<void*>(&capture_viewports);
    captured_state->original[22]=reinterpret_cast<void*>(&capture_rects);
    captured_state->original[36]=reinterpret_cast<void*>(&capture_constants);
    captured_state->original[44]=reinterpret_cast<void*>(&capture_vertices);
    D3D12_VIEWPORT viewport{4,5,320,180,0,1};D3D12_RECT rectangle{6,7,100,120};
    std::array<UINT,3> constants{11,22,33};D3D12_VERTEX_BUFFER_VIEW vertex{4096,128,16};
    lists.back()->RSSetViewports(1,&viewport);lists.back()->RSSetScissorRects(1,&rectangle);
    lists.back()->SetGraphicsRoot32BitConstants(2,3,constants.data(),3);
    lists.back()->IASetVertexBuffers(1,1,&vertex);
    viewport={};rectangle={};constants={};vertex={};
    auto copied_bindings=captured_state->bindings;captured_state->bindings.clear();
    for(const auto& binding:copied_bindings)binding(lists.front().Get());
    check(captured_viewports.size()==1 && captured_viewports[0].TopLeftX==4 && captured_viewports[0].Width==320,"Saved viewport changed with the application array");
    check(captured_rects.size()==1 && captured_rects[0].left==6 && captured_rects[0].bottom==120,"Saved scissor changed with the application array");
    check(captured_constants==std::vector<UINT>({11,22,33}),"Saved root constants changed with the application array");
    check(captured_vertices.size()==1 && captured_vertices[0].BufferLocation==4096 && captured_vertices[0].StrideInBytes==16,"Saved vertex buffer changed with the application array");
    continuation::Detach(lists.back().Get());captured_state.reset();copied_bindings.clear();
    // The original recording and GPU retirement both retain the storage lease.
    // A queued, unfinished recording must not be reset, even after source Reset.
    continuation::State pooled;
    auto first=continuation::AcquireRecording(pooled,device.Get(),D3D12_COMMAND_LIST_TYPE_DIRECT);
    auto* first_list=first->list.Get();
    check(SUCCEEDED(first->application_list->Close()),"Pool test first close failed");
    D3D12_COMMAND_QUEUE_DESC queue_desc{};
    ComPtr<ID3D12CommandQueue> queue;ComPtr<ID3D12Fence> gate,done;
    check(SUCCEEDED(device->CreateCommandQueue(&queue_desc,IID_PPV_ARGS(&queue))),"Pool test queue failed");
    check(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))),"Pool test gate failed");
    check(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&done))),"Pool test completion fence failed");
    check(SUCCEEDED(queue->Wait(gate.Get(),1)),"Pool test queue wait failed");
    ID3D12CommandList* submitted[]={first_list};queue->ExecuteCommandLists(1,submitted);
    check(SUCCEEDED(queue->Signal(done.Get(),1)),"Pool test queued signal failed");
    continuation::Segment held;held.recording=first;held.allocator=first->allocator;
    held.application_list=first->application_list;held.list=first->list;
    continuation::Retirement retirement;retirement.value=1;retirement.segments.push_back(std::move(held));
    auto& pending=continuation::queues[queue.Get()];pending.queue=queue;pending.fence=done;pending.value=1;
    pending.pending.push_back(std::move(retirement));first.reset();
    const auto previous_report=continuation::report;
    continuation::report=[](const char*,const std::string&){};
    continuation::Retire();
    check(pending.pending.size()==1,"Pool test retired unfinished GPU recording");
    auto second=continuation::AcquireRecording(pooled,device.Get(),D3D12_COMMAND_LIST_TYPE_DIRECT);
    check(second->list.Get()!=first_list && pooled.recordings.size()==2,"Pool reused storage still owned by GPU retirement");
    check(SUCCEEDED(second->application_list->Close()),"Pool test second close failed");
    check(SUCCEEDED(gate->Signal(1)),"Pool test release gate failed");
    const auto event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    check(event && SUCCEEDED(done->SetEventOnCompletion(1,event)),"Pool test completion event failed");
    check(WaitForSingleObject(event,5000)==WAIT_OBJECT_0,"Pool test GPU did not complete");CloseHandle(event);
    continuation::Retire();
    check(pending.pending.empty(),"Pool test completed recording did not retire");
    auto reused=continuation::AcquireRecording(pooled,device.Get(),D3D12_COMMAND_LIST_TYPE_DIRECT);
    check(reused->list.Get()==first_list && pooled.recordings.size()==2,"Pool failed to reuse released recording storage");
    check(SUCCEEDED(reused->application_list->Close()),"Pool test reused close failed");
    // A logical recording and its native tail publish one content version,
    // regardless of which registry association CommitList encounters first.
    ComPtr<ID3D12CommandAllocator> frame_allocator;ComPtr<ID3D12GraphicsCommandList> frame_list;
    check(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&frame_allocator))),"Frame metadata allocator failed");
    check(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,frame_allocator.Get(),nullptr,IID_PPV_ARGS(&frame_list))),"Frame metadata list failed");
    continuation::Attach(frame_list.Get());auto frame_state=continuation::Find(frame_list.Get());
    auto& presentation=ngx_presentation_frame::frames;const auto surface=reinterpret_cast<uint64_t>(a),queue_id=reinterpret_cast<uint64_t>(queue.Get());
    presentation.track(surface);ngx_source::DisplaySettings layout;layout.wipe=.2F;
    presentation.publish(queue_id,{1,100,layout});frame_state->presentation_targets={presentation.target(surface)};
    continuation::PresentationDraw(*frame_state);continuation::Split(frame_list.Get(),2);
    continuation::CommitList(queue.Get(),frame_list.Get());
    layout.wipe=.6F;presentation.publish(queue_id,{2,101,layout});
    {
        continuation::NativeRecording native(frame_state);auto tail=continuation::Find(continuation::Target(*frame_state));
        check(tail->presentation_alias==frame_state->segments.back().recording->presentation,"Native tail lost its shared metadata recording");
        continuation::PresentationDraw(*tail);continuation::CommitList(queue.Get(),continuation::Target(*frame_state));native.Finish();
    }
    layout.wipe=.9F;presentation.publish(queue_id,{3,102,layout});presentation.seal(surface,99);
    const auto shown=presentation.presented_runtime(99);
    check(shown && shown->source==101 && shown->display.wipe==.6F,"Presentation borrowed a newer frame instead of the submitted tail");
    presentation.forget_runtime(99);presentation.forget(surface);presentation.reset();continuation::Detach(frame_list.Get());
    continuation::queues.erase(queue.Get());continuation::report=previous_report;
    continuation::enabled=was_enabled;
}
