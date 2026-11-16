#define TWINMELEON_CAPTURE_FAILURE_TEST 1
#include "resource_transport.hpp"
#include "native_ui_color.hpp"
#include "output_observation.hpp"
#include "continuation.hpp"
#include "source_initial_resource_state.hpp"
#include "host_resource_callbacks.hpp"
#include "descriptor_heap_proxy_test.hpp"
#include "audience_selection_test.hpp"
#include "native_ui_draw_layer_test.hpp"
#include "../../../src/discovery/d3d12_resource_lifetime.hpp"
#include "../../../src/discovery/d3d12_shader_usage.hpp"
#include "../../../src/discovery/d3d12_bound_descriptor_table.hpp"
#include "../../../src/discovery/d3d12_replay_resource_parts.hpp"
#include "../../../src/discovery/d3d12_replay_descriptor_arena.hpp"
#include "../../../src/discovery/d3d12_enhanced_layouts.hpp"
#include "source_existing_render_targets.hpp"
#include <d3d12sdklayers.h>
#include <iostream>
using namespace ngx_host;
Shared* child_shared=nullptr;
unsigned child_lane=0;
struct OwnedParameters:ngx_abi::Parameters {
    std::map<std::string,ngx_parameters::Value> values;
    template<class T> ngx_abi::Result Read(const char* name,T* value) const {
        const auto i=values.find(name); if(i==values.end() || i->second.kind!=ngx_parameters::Type<T>::value) return ngx_abi::invalid_parameter;
        if constexpr(std::is_pointer_v<T>) *value=reinterpret_cast<T>(i->second.bits); else memcpy(value,&i->second.bits,sizeof(T)); return ngx_abi::success;
    }
#define METHOD(T) void Set(const char* name,T value) override {values[name]={name,ngx_parameters::Type<T>::value,ngx_parameters::Bits(value),0};} ngx_abi::Result Get(const char* name,T* value) const override {return Read(name,value);}
    METHOD(unsigned long long) METHOD(float) METHOD(double) METHOD(unsigned) METHOD(int) METHOD(ID3D11Resource*) METHOD(ID3D12Resource*) METHOD(void*)
#undef METHOD
    void Reset() override {values.clear();}
};
struct Gpu {
    ComPtr<IDXGIAdapter> adapter; ComPtr<ID3D12Device> device; ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator; ComPtr<ID3D12GraphicsCommandList> list; ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12DescriptorHeap> descriptors,cpu_descriptors; HANDLE event=nullptr; UINT64 sequence=0;
    Gpu(const LUID* luid=nullptr) {
        ComPtr<IDXGIFactory4> factory; Check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"test factory");
        if(luid) Check(factory->EnumAdapterByLuid(*luid,IID_PPV_ARGS(&adapter)),"test adapter LUID"); else Check(factory->EnumAdapters(0,&adapter),"test adapter");
        Check(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&device)),"test device");
        D3D12_COMMAND_QUEUE_DESC q{}; Check(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)),"test queue");
        Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"test allocator");
        Check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"test list");
        Check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"test fence"); event=CreateEventW(nullptr,FALSE,FALSE,nullptr); if(!event) throw std::runtime_error("test fence event");
        D3D12_DESCRIPTOR_HEAP_DESC heap{}; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; heap.NumDescriptors=3; heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        Check(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&descriptors)),"test descriptors");
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        Check(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&cpu_descriptors)),"test CPU descriptors");
    }
    ~Gpu(){if(event)CloseHandle(event);}
    void Submit(){Check(list->Close(),"test close"); ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists); Check(queue->Signal(fence.Get(),++sequence),"test signal"); WaitFence(fence.Get(),sequence,event,GetTickCount64()+30000);}
    void Begin(){Check(allocator->Reset(),"test allocator reset"); Check(list->Reset(allocator.Get(),nullptr),"test list reset");}
    void Stamp(ID3D12Resource* resource,unsigned index,unsigned value){
        auto cpu=cpu_descriptors->GetCPUDescriptorHandleForHeapStart();auto visible=descriptors->GetCPUDescriptorHandleForHeapStart(); auto gpu=descriptors->GetGPUDescriptorHandleForHeapStart(); const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); cpu.ptr+=index*stride;visible.ptr+=index*stride; gpu.ptr+=index*stride;
        D3D12_UNORDERED_ACCESS_VIEW_DESC u{}; const auto d=resource->GetDesc();
        if(d.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER){u.Format=DXGI_FORMAT_R32_TYPELESS; u.ViewDimension=D3D12_UAV_DIMENSION_BUFFER; u.Buffer.NumElements=static_cast<UINT>(d.Width/4); u.Buffer.Flags=D3D12_BUFFER_UAV_FLAG_RAW;}else{u.Format=d.Format; u.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;}
        device->CreateUnorderedAccessView(resource,nullptr,&u,cpu);device->CopyDescriptorsSimple(1,visible,cpu,D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const UINT values[]={value,value,value,value}; auto heap=descriptors.Get(); list->SetDescriptorHeaps(1,&heap); list->ClearUnorderedAccessViewUint(gpu,cpu,resource,values,0,nullptr);
    }
    void Verify(ID3D12Resource* resource,D3D12_RESOURCE_STATES state,unsigned expected,UINT part=0){
        const auto d=resource->GetDesc(); D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT rows=0; UINT64 row_bytes=0,bytes=d.Width;
        if(d.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER) device->GetCopyableFootprints(&d,part,1,0,&footprint,&rows,&row_bytes,&bytes);
        D3D12_HEAP_PROPERTIES h{}; h.Type=D3D12_HEAP_TYPE_READBACK; D3D12_RESOURCE_DESC b{}; b.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; b.Width=bytes; b.Height=b.DepthOrArraySize=b.MipLevels=1; b.SampleDesc.Count=1; b.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ComPtr<ID3D12Resource> readback; Check(device->CreateCommittedResource(&h,D3D12_HEAP_FLAG_NONE,&b,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)),"test owned-data readback");
        Begin(); twinmeleon::d3d12_replay_resource_parts::transition(list.Get(),resource,part,state,D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(d.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER) list->CopyResource(readback.Get(),resource);
        else{D3D12_TEXTURE_COPY_LOCATION from{},to{}; from.pResource=resource; from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;from.SubresourceIndex=part; to.pResource=readback.Get(); to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint=footprint; list->CopyTextureRegion(&to,0,0,0,&from,nullptr);}
        twinmeleon::d3d12_replay_resource_parts::transition(list.Get(),resource,part,D3D12_RESOURCE_STATE_COPY_SOURCE,state); Submit();
        void* data=nullptr; const D3D12_RANGE range{0,static_cast<SIZE_T>(bytes)}; Check(readback->Map(0,&range,&data),"test map owned data");
        bool passed=true; const auto* raw=static_cast<const unsigned char*>(data);
        if(d.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER){for(UINT64 p=0;p<d.Width;p+=4){unsigned v; memcpy(&v,raw+p,4); passed&=v==expected;}}
        else for(UINT y=0;y<footprint.Footprint.Height;++y) for(UINT x=0;x<footprint.Footprint.Width;++x){unsigned v; memcpy(&v,raw+footprint.Offset+static_cast<size_t>(y)*footprint.Footprint.RowPitch+x*4,4); passed&=v==expected;}
        const D3D12_RANGE none{0,0}; readback->Unmap(0,&none); if(!passed) throw std::runtime_error("test GPU returned data mismatch expected="+std::to_string(expected));
    }
};
#include "registered_parameter_resource_test.inl"
#include "feature_scratch_test.inl"
std::vector<ID3D12CommandList*> observed_submissions;
void SegmentReleaseOrderTest(){
    // These COM-prefix mocks exercise only AddRef/Release through ComPtr.
    // A proxy owns one native reference for each of its public references.
    struct Native final:IUnknown {
        ULONG references=1;
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void**) override{return E_NOINTERFACE;}
        ULONG STDMETHODCALLTYPE AddRef() override{return ++references;}
        ULONG STDMETHODCALLTYPE Release() override{return --references;}
    } native;
    struct Proxy final:IUnknown {
        Native& native;ULONG references=1;unsigned inconsistent=0;
        explicit Proxy(Native& value):native(value){}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void**) override{return E_NOINTERFACE;}
        ULONG STDMETHODCALLTYPE AddRef() override{native.AddRef();return ++references;}
        ULONG STDMETHODCALLTYPE Release() override{
            const auto remaining=--references;
            const auto underlying=native.Release();
            if(!remaining && underlying)++inconsistent;
            return remaining;
        }
    } proxy(native);
    std::vector<continuation::Segment> retired;
    {
        continuation::Segment active;
        active.application_list.Attach(reinterpret_cast<ID3D12GraphicsCommandList*>(&proxy));
        native.AddRef();active.list.Attach(reinterpret_cast<ID3D12GraphicsCommandList*>(&native));
        retired.push_back(active); // The real queue also retains a segment copy.
    }
    if(proxy.references!=1 || native.references!=2 || proxy.inconsistent)
        throw std::runtime_error("Segment copy did not preserve both COM owners");
    retired.clear();
    if(proxy.references || native.references || proxy.inconsistent)
        throw std::runtime_error("Segment releases its proxy before the separately retained native interface");
    std::cout<<"{\"segmentProxyReleaseOrder\":true,\"retirementCopy\":true,\"nativeReferences\":0}"<<std::endl;
}
void STDMETHODCALLTYPE ObserveContinuationSubmission(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList*const* lists){
    if(!continuation::internal_submission)throw std::runtime_error("Test observer saw an unexpected outer submission");
    observed_submissions.insert(observed_submissions.end(),lists,lists+count);
    continuation::ExecuteSplit(queue,count,lists);
}
void ContinuationRecordingTest(){
    Gpu gpu;
    auto source=gpu.list;
    auto native_table=*reinterpret_cast<void***>(gpu.queue.Get());
    std::vector<void*> observer_table(native_table,native_table+19);
    struct Restore {
        ID3D12CommandQueue* queue;void** table;ID3D12GraphicsCommandList* source;
        ~Restore(){InterlockedExchangePointer(reinterpret_cast<void**>(queue),table);continuation::Detach(source);continuation::enabled=false;continuation::queues.erase(queue);}
    } restore{gpu.queue.Get(),native_table,source.Get()};
    continuation::enabled=true;
    continuation::separate_submit=false;
    continuation::report=[](const char*,const std::string&){};
    continuation::original_execute=reinterpret_cast<continuation::Execute>(native_table[10]);
    continuation::Attach(source.Get());
    D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};heap_desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heap_desc.NumDescriptors=1;heap_desc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    ComPtr<ID3D12DescriptorHeap> native_heap;
    Check(gpu.device->CreateDescriptorHeap(&heap_desc,IID_PPV_ARGS(&native_heap)),"test proxy descriptor heap");
    TestHeapProxy proxy_heap(native_heap.Get());ID3D12DescriptorHeap* wrapped_heap=&proxy_heap;
    const auto normalized=continuation::NativeDescriptorHeaps(1,&wrapped_heap);
    if(normalized.size()!=1 || normalized[0].Get()!=native_heap.Get())throw std::runtime_error("Wrapped descriptor heap reached native receiver");
    source->SetDescriptorHeaps(1,&wrapped_heap);
    continuation::Split(source.Get(),1); // Replays the normalized heap into a new native list.
    auto state=continuation::Find(source.Get());
    auto target=state->segments.back().list;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=256;desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
    desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto buffer=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    {
        continuation::NativeRecording recording(state);
        if(recording.Get()!=target.Get() || recording.Get()==source.Get())throw std::runtime_error("Native recording identity is not the submitted segment");
        const GUID identity={0x48404659,0xdbe5,0x4c37,{0x93,0x27,0xa7,0x5c,0x02,0x9c,0xe4,0xc2}};const UINT marker=42;
        Check(recording.Get()->SetPrivateData(identity,sizeof(marker),&marker),"test native identity metadata");
        gpu.list=recording.Get();gpu.Stamp(buffer.Get(),0,marker);
        ngx_resources::Change(recording.Get(),buffer.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
        gpu.list=source;recording.Finish();
        UINT observed=0,size=sizeof(observed);Check(target->GetPrivateData(identity,&size,&observed),"test submitted object metadata");
        if(observed!=marker || state->resources.at({buffer.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES}).state!=D3D12_RESOURCE_STATE_COPY_SOURCE)
            throw std::runtime_error("Native recording identity or resource state was lost");
    }
    Check(source->Close(),"test continuation close");
    observer_table[10]=reinterpret_cast<void*>(&ObserveContinuationSubmission);
    InterlockedExchangePointer(reinterpret_cast<void**>(gpu.queue.Get()),observer_table.data());
    observed_submissions.clear();ID3D12CommandList* commands[]={source.Get()};continuation::ExecuteSplit(gpu.queue.Get(),1,commands);
    Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"test continuation signal");WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    if(observed_submissions!=std::vector<ID3D12CommandList*>{source.Get(),target.Get()})throw std::runtime_error("Later GPU submission observer did not see the actual lists exactly once");
    InterlockedExchangePointer(reinterpret_cast<void**>(gpu.queue.Get()),native_table);continuation::Retire();continuation::Detach(source.Get());continuation::enabled=false;
    gpu.Verify(buffer.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,42);
    std::cout<<"{\"continuationNativeIdentity\":true,\"laterSubmissionObserver\":true,\"resourceStateAndGpuBytes\":true}"<<std::endl;
}
inline void Wait(HANDLE event,HANDLE failure,const Shared& shared){const HANDLE events[]={failure,event};const auto r=WaitForMultipleObjects(2,events,FALSE,Remaining(shared.deadline));if(r==WAIT_OBJECT_0 && shared.failed)throw std::runtime_error(shared.lanes[shared.failed-1].error);if(r!=WAIT_OBJECT_0+1)throw std::runtime_error("resource test wait="+std::to_string(r));}
int Child(unsigned pid,unsigned lane){
    auto mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,Name(pid,L"metadata").c_str()); if(!mapping)throw std::runtime_error("test child metadata");
    auto* shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared))); if(!shared || shared->version!=protocol)throw std::runtime_error("test child protocol");
    child_shared=shared; child_lane=lane;
    const auto failure=Event(pid,L"failed",false),input=Event(pid,LaneSuffix(lane,L"input").c_str(),false),output=Event(pid,LaneSuffix(lane,L"output").c_str(),false),ack=Event(pid,LaneSuffix(lane,L"ack").c_str(),false);
    Gpu gpu(&shared->adapter); ngx_resources::Host host; ParameterBuffer parameters;
    for(unsigned sequence=1;sequence<=8;++sequence){
        Wait(input,failure,*shared); if(shared->sequence!=sequence)throw std::runtime_error("test child sequence");
        const auto frame=parameters.Read(*shared); if(sequence>1)gpu.Begin(); std::vector<ID3D12Resource*> local(4);
        host.CopyInputs(gpu.device.Get(),gpu.adapter.Get(),gpu.list.Get(),gpu.list.Get(),pid,lane,frame,local);
        OwnedParameters object; ngx_parameters::Apply(frame.evaluation,&object,local);
        if(!frame.resources.empty()){
            ID3D12Resource* typed=nullptr; void* alias=nullptr; NgxCheck(object.Get("unknown.buffer",&typed),"test typed binding"); NgxCheck(object.Get("unknown.alias",&alias),"test opaque alias"); if(typed!=alias || typed!=local[4])throw std::runtime_error("test object alias lost");
        }
        if(!frame.resources.empty()) {
            const auto& observation=frame.resources.back();auto& entry=host.entries.at(observation.id);
            if(!observation.observation || local.size()!=6 || entry.output || entry.handle)throw std::runtime_error("Observation acquired a parameter binding or return allocation");
            gpu.Submit();gpu.Verify(entry.local.Get(),D3D12_RESOURCE_STATE_COMMON,sequence);gpu.Begin();
            for(const auto& r:frame.resources)if(r.desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER)ngx_resources::Change(gpu.list.Get(),host.entries.at(r.id).local.Get(),D3D12_RESOURCE_STATE_COMMON,r.state);
        }
        for(unsigned i=0;i<frame.resources.size();++i){auto resource=host.entries.at(frame.resources[i].id).local.Get();gpu.Stamp(resource,i,100*(lane+1)+sequence); if(i==1)ngx_resources::Change(gpu.list.Get(),resource,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);}
        host.FinishEvaluation(gpu.device.Get(),gpu.queue.Get(),gpu.list.Get(),gpu.allocator.Get(),frame,shared->deadline); gpu.Submit(); host.Retire(frame); shared->lanes[lane].additional_return_sequence=sequence; shared->lanes[lane].completed=sequence; if(!SetEvent(output))throw std::runtime_error("test child notify");
        Wait(ack,failure,*shared);
    }
    child_shared=nullptr; UnmapViewOfFile(shared); CloseHandle(mapping); return 0;
}
void UiColorTest() {
    Gpu gpu; Kernel conversion; conversion.Init(gpu.device.Get(),native_ui_color_shader);
    D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
    desc.SampleDesc.Count=1; desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    auto input=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto output=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    D3D12_DESCRIPTOR_HEAP_DESC heap{}; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; heap.NumDescriptors=1;
    ComPtr<ID3D12DescriptorHeap> rtv; Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&rtv)),"test GUI RTV");
    gpu.device->CreateRenderTargetView(input.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT64 bytes=0; gpu.device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
    D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=bytes; buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES memory{}; memory.Type=D3D12_HEAP_TYPE_READBACK;
    ComPtr<ID3D12Resource> readback; Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)),"test GUI readback");
    const std::array<std::array<float,3>,4> colors={{{0.117647F,0.117647F,0.117647F},{0.392157F,0.588235F,0.941176F},{1,1,1},{0.9F,0.15F,0.05F}}};
    unsigned cases=0;
    for(unsigned space:{1U,2U,3U,4U}) for(float brightness:{80.0F,203.0F}) for(float alpha:{0.0F,0.35F,1.0F}) for(const auto& color:colors) {
        if(cases)gpu.Begin();
        // Forward encoding follows ReShade 6.8's imgui_hdr.hlsl; expected pixels
        // remain the original theme colors, rather than another inverse formula.
        std::array<float,3> encoded=color;
        if(space!=1) {
            for(auto& c:encoded)c=std::pow(c,2.2F);
            if(space==2)for(auto& c:encoded)c*=brightness/80.0F;
            else {
                const auto linear=encoded;
                encoded={0.6274039F*linear[0]+0.3292830F*linear[1]+0.0433131F*linear[2],
                         0.0690973F*linear[0]+0.9195404F*linear[1]+0.0113623F*linear[2],
                         0.0163914F*linear[0]+0.0880133F*linear[1]+0.8955953F*linear[2]};
                for(auto& c:encoded) {
                    c*=brightness/(space==3?10000.0F:1000.0F);
                    if(space==3){const auto p=std::pow(c,0.1593017578125F);c=std::pow((0.8359375F+18.8515625F*p)/(1.0F+18.6875F*p),78.84375F);}
                    else c=c<=1.0F/12.0F?std::sqrt(3*c):0.17883277F*std::log(12*c-0.28466892F)+0.5599107146F;
                }
            }
        }
        const float pixel[]={encoded[0]*alpha,encoded[1]*alpha,encoded[2]*alpha,alpha};
        gpu.list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),pixel,0,nullptr);
        auto change=Transition(input.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE); gpu.list->ResourceBarrier(1,&change);
        NativeUiColor settings; settings.space=space; settings.brightness=brightness; const auto constants=settings.Constants(1,1);
        conversion.Draw(gpu.device.Get(),gpu.list.Get(),input.Get(),DXGI_FORMAT_R16G16B16A16_FLOAT,output.Get(),1,1,1,1,constants.data());
        change=Transition(input.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET); gpu.list->ResourceBarrier(1,&change);
        change=Transition(output.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE); gpu.list->ResourceBarrier(1,&change);
        D3D12_TEXTURE_COPY_LOCATION from{},to{}; from.pResource=output.Get(); from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; to.pResource=readback.Get(); to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint=footprint;
        gpu.list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        change=Transition(output.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS); gpu.list->ResourceBarrier(1,&change); gpu.Submit();
        void* mapped=nullptr; const D3D12_RANGE range{0,4}; Check(readback->Map(0,&range,&mapped),"test GUI pixels");
        std::array<unsigned char,4> actual{}; memcpy(actual.data(),mapped,4); const D3D12_RANGE written{0,0}; readback->Unmap(0,&written);
        for(unsigned channel=0;channel<4;++channel) {
            const int expected=static_cast<int>(std::lround((channel==3?alpha:color[channel]*alpha)*255));
            if(std::abs(static_cast<int>(actual[channel])-expected)>2)throw std::runtime_error("GUI color round trip space="+std::to_string(space)+" channel="+std::to_string(channel)+" expected="+std::to_string(expected)+" actual="+std::to_string(actual[channel]));
        }
        ++cases;
    }
    std::cout<<"{\"nativeGuiColorRoundTrip\":true,\"cases\":"<<cases<<",\"alphaPreserved\":true,\"hdrWhiteNotClipped\":true,\"maxErrorBytes\":2}"<<std::endl;
}
void OutputObservationTest() {
    Gpu gpu;ngx_output::InstallNativeDevice(gpu.device.Get());ngx_output::InstallNativeList(gpu.list.Get());ngx_output::InstallNativeQueue(gpu.queue.Get());
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=8;desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    auto target=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_RENDER_TARGET),other=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
    D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;heap.NumDescriptors=3;
    ComPtr<ID3D12DescriptorHeap> views;Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&views)),"output test RTV heap");
    const auto target_view=views->GetCPUDescriptorHandleForHeapStart();auto other_view=target_view,copy_view=target_view;other_view.ptr+=ngx_output::stride;copy_view.ptr+=2*ngx_output::stride;
    gpu.device->CreateRenderTargetView(target.Get(),nullptr,target_view);gpu.device->CreateRenderTargetView(other.Get(),nullptr,other_view);
    gpu.device->CopyDescriptorsSimple(1,copy_view,target_view,D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    const float color[]={0.1F,0.3F,0.8F,1};
    gpu.list->ClearRenderTargetView(target_view,color,0,nullptr); // Seed outside plugin observation.
    ngx_output::Begin(target.Get());if(ngx_output::CloseRecording())throw std::runtime_error("Return selection counted scene seed");gpu.Submit();if(ngx_output::Completed())throw std::runtime_error("Output observer counted scene seed");
    gpu.Begin();ngx_output::Begin(target.Get());gpu.list->ClearRenderTargetView(other_view,color,0,nullptr);if(ngx_output::CloseRecording())throw std::runtime_error("Return selection counted another target");gpu.Submit();if(ngx_output::Completed())throw std::runtime_error("Output observer counted another target");
    gpu.Begin();ngx_output::Begin(target.Get());gpu.list->ClearRenderTargetView(copy_view,color,0,nullptr);
    if(ngx_output::Completed())throw std::runtime_error("Output observer counted unsubmitted recording");
    if(ngx_output::CloseRecording()!=4)throw std::runtime_error("Return selection missed a recorded clear before runtime flush");gpu.Submit();if(ngx_output::Completed()!=4)throw std::runtime_error("Output observer missed submitted target clear");
    gpu.Begin();ngx_output::Begin(target.Get());ngx_output::CloseRecording();gpu.list->ClearRenderTargetView(target_view,color,0,nullptr);gpu.Submit();if(ngx_output::Completed())throw std::runtime_error("Output observer counted GUI-window clear");
    gpu.Begin();ngx_output::Begin(target.Get());
    auto before=Transition(target.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST);gpu.list->ResourceBarrier(1,&before);before=Transition(other.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);gpu.list->ResourceBarrier(1,&before);
    gpu.list->CopyResource(target.Get(),other.Get());if(ngx_output::CloseRecording()!=2)throw std::runtime_error("Return selection missed a recorded copy before runtime flush");gpu.Submit();if(ngx_output::Completed()!=2)throw std::runtime_error("Output observer missed submitted target copy");
    gpu.Begin();ngx_output::Begin(target.Get());if(ngx_output::CloseRecording())throw std::runtime_error("Return selection retained previous-frame writes");gpu.Submit();
    // The driver's opaque kernel API may receive the explicitly bound proxy,
    // whereas ExecuteCommandLists receives its native list. Test both forms
    // and prove that unrelated/failed/empty/out-of-window calls stay excluded.
    const auto previous_chain=ngx_output::driver12::chain;
    static ID3D12GraphicsCommandList* expected_list=nullptr;
    static const void* expected_kernels=nullptr;
    static unsigned expected_count=0,forwarded=0;
    static int driver_result=0;
    ngx_output::driver12::chain=+[](ID3D12GraphicsCommandList* list,const void* kernels,unsigned count) {
        if(list!=expected_list || kernels!=expected_kernels || count!=expected_count)throw std::runtime_error("Driver observation changed launch arguments");
        ++forwarded;SetLastError(1234);return driver_result;
    };
    auto* proxy=reinterpret_cast<ID3D12GraphicsCommandList*>(0x12340);
    auto* unrelated=reinterpret_cast<ID3D12GraphicsCommandList*>(0x56780);
    expected_kernels=reinterpret_cast<const void*>(0x98760);
    struct LaunchCase {ID3D12GraphicsCommandList* list;int result;unsigned count;bool ngx,closed;unsigned writes;};
    const std::array<LaunchCase,7> launches{{
        {proxy,0,1,true,false,64},{gpu.list.Get(),0,1,true,false,64},
        {unrelated,0,1,true,false,0},{proxy,-5,1,true,false,0},
        {proxy,0,0,true,false,0},{proxy,0,1,true,true,0},
        {proxy,0,1,false,false,0}}};
    for(const auto& launch:launches) {
        gpu.Begin();ngx_output::Begin(target.Get(),launch.ngx?gpu.list.Get():nullptr,proxy);
        if(launch.closed)ngx_output::CloseRecording();
        expected_list=launch.list;expected_count=launch.count;driver_result=launch.result;
        const auto result=ngx_output::driver12::LaunchChain(launch.list,expected_kernels,launch.count);
        if(result!=launch.result || GetLastError()!=1234)throw std::runtime_error("Driver observation changed launch result");
        if(ngx_output::Completed())throw std::runtime_error("Driver observation accepted an unsubmitted list");
        if(ngx_output::CloseRecording()!=launch.writes)throw std::runtime_error("Driver observation lost its explicit list/window contract");
        gpu.Submit();
        if(ngx_output::Completed()!=launch.writes)throw std::runtime_error("Driver observation lost canonical native submission");
        if(ngx_host::LaneInputContract::Combined().UsesReturnedOutput(ngx_host::ngx_stage,ngx_output::Completed())!=(launch.writes!=0))throw std::runtime_error("Automatic lane return lost driver work provenance");
    }
    ngx_output::driver12::chain=previous_chain;
    if(forwarded!=launches.size())throw std::runtime_error("Driver observer added or skipped launches");
    std::cout<<"{\"driver12OutputObservationTest\":true,\"cases\":"<<launches.size()<<",\"explicitProxyNativePair\":true,\"submissionRequired\":true,\"argumentsAndResultPreserved\":true}"<<std::endl;
    ComPtr<ID3D11Device> device11;ComPtr<ID3D11DeviceContext> context11;
    Check(D3D11CreateDevice(gpu.adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device11,nullptr,&context11),"output test D3D11 device");
    D3D11_TEXTURE2D_DESC image11{};image11.Width=image11.Height=8;image11.MipLevels=image11.ArraySize=image11.SampleDesc.Count=1;
    image11.Format=DXGI_FORMAT_R8G8B8A8_UNORM;image11.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target11;ComPtr<ID3D11RenderTargetView> rtv11;
    Check(device11->CreateTexture2D(&image11,nullptr,&target11),"output test D3D11 image");Check(device11->CreateRenderTargetView(target11.Get(),nullptr,&rtv11),"output test D3D11 RTV");
    ngx_output::d3d11::Begin(target11.Get(),context11.Get());context11->ClearRenderTargetView(rtv11.Get(),color);
    if(ngx_output::CloseRecording()!=4 || ngx_output::Completed()!=4)throw std::runtime_error("Return selection missed D3D11 immediate target writes");
    context11->Flush();
    std::cout<<"{\"outputObservationTest\":true,\"sceneSeedExcluded\":true,\"otherTargetsExcluded\":true,\"unsubmittedExcluded\":true,\"recordedClearAndCopyBeforeFlush\":true,\"d3d11ImmediateWrite\":true,\"previousFrameWritesCleared\":true,\"guiExcluded\":true,\"submittedClear\":true,\"submittedCopy\":true,\"copiedRtvRecognized\":true,\"pixelReadback\":false}"<<std::endl;
}
void ColorNormalizationTest() {
    Gpu gpu;Kernel normalize;normalize.Init(gpu.device.Get(),color_copy_shader);
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=6;desc.Height=4;
    desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto output=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes=0;gpu.device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
    D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_READBACK;
    ComPtr<ID3D12Resource> readback;Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)),"normalization readback");
    D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;heap.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> rtv;
    Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&rtv)),"normalization RTV");
    for(const auto format:{DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R16G16B16A16_FLOAT}) {
        if(format==DXGI_FORMAT_R16G16B16A16_FLOAT)gpu.Begin();
        desc.Width=3;desc.Height=2;desc.Format=format;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        auto input=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
        gpu.device->CreateRenderTargetView(input.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
        const bool hdr=format==DXGI_FORMAT_R16G16B16A16_FLOAT;
        const float value[]={hdr?2.0F:0.2F,0.4F,0.6F,1};gpu.list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),value,0,nullptr);
        auto barrier=Transition(input.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);gpu.list->ResourceBarrier(1,&barrier);
        normalize.Draw(gpu.device.Get(),gpu.list.Get(),input.Get(),format,output.Get(),3,2,6,4);
        barrier=Transition(output.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);gpu.list->ResourceBarrier(1,&barrier);
        D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=output.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;to.pResource=readback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;
        gpu.list->CopyTextureRegion(&to,0,0,0,&from,nullptr);barrier=Transition(output.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);gpu.list->ResourceBarrier(1,&barrier);gpu.Submit();
        void* data=nullptr;Check(readback->Map(0,nullptr,&data),"normalization map");
        // IEEE half encodings for known constants; HDR 2.0 must not clamp to 1.
        const unsigned short expected[]={static_cast<unsigned short>(hdr?0x4000:0x3266),0x3666,0x38cd,0x3c00};
        bool passed=true;for(unsigned y=0;y<4;++y)for(unsigned x=0;x<6;++x){const auto* p=reinterpret_cast<const unsigned short*>(static_cast<const char*>(data)+footprint.Offset+y*footprint.Footprint.RowPitch+x*8);for(unsigned c=0;c<4;++c)passed&=std::abs(static_cast<int>(p[c])-expected[c])<=1;}
        readback->Unmap(0,nullptr);if(!passed)throw std::runtime_error("Normalization changed known UNORM/HDR pixels or dimensions");
    }
    std::cout<<"{\"colorNormalizationTest\":true,\"unequalExtents\":true,\"unormToFloat\":true,\"hdrAboveOne\":true}"<<std::endl;
}
void ObservationCopySourceTest() {
    Gpu gpu;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=8;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto original=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_COMMON);
    auto* identity=original.Get();ngx_observation_copy::Created(identity);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
    desc.Flags=D3D12_RESOURCE_FLAG_NONE;ComPtr<ID3D12Resource> upload;
    Check(gpu.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload)),"observation test upload");
    std::vector<ngx_observation_copy::Reference> held;
    for(unsigned value=1;value<=3;++value) {
        if(value>1)gpu.Begin();
        unsigned* data=nullptr;Check(upload->Map(0,nullptr,reinterpret_cast<void**>(&data)),"observation test seed");data[0]=data[1]=value;upload->Unmap(0,nullptr);
        // Two partial writes exercise byte offsets without a whole-resource recopy.
        held.clear();
        for(UINT64 offset:{0ULL,4ULL}) {
            gpu.list->CopyBufferRegion(original.Get(),offset,upload.Get(),offset,4);
            held.push_back(ngx_observation_copy::Copied(original.Get(),offset,upload.Get(),offset,4,
                [&](auto destination,auto to,auto source,auto from,auto bytes){gpu.list->CopyBufferRegion(destination,to,source,from,bytes);}));
        }
        if(value==1 && !ngx_observation_copy::Snapshot(gpu.queue.Get()).empty())throw std::runtime_error("Unsubmitted copies became visible");
        gpu.Submit();ngx_observation_copy::Submitted(gpu.queue.Get(),held);
        const auto snapshots=ngx_observation_copy::Snapshot(gpu.queue.Get());
        if(snapshots.size()!=1 || ngx_observation_copy::Description(snapshots[0].Get()).Flags!=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)throw std::runtime_error("Observation description lost");
        gpu.Verify(snapshots[0].Get(),D3D12_RESOURCE_STATE_COMMON,value);
        gpu.Verify(original.Get(),D3D12_RESOURCE_STATE_COMMON,value);
    }
    // A GPU write followed by the game's read (not a write into the watched
    // buffer) is the direction present in the native QUBE evidence.
    gpu.Begin();ngx_resources::Change(gpu.list.Get(),original.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    gpu.Stamp(original.Get(),0,4);
    ngx_resources::Change(gpu.list.Get(),original.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
    auto sink=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_COMMON);
    gpu.list->CopyBufferRegion(sink.Get(),0,original.Get(),0,8);
    held={ngx_observation_copy::Copied(original.Get(),0,original.Get(),0,8,
        [&](auto destination,auto to,auto source,auto from,auto bytes){gpu.list->CopyBufferRegion(destination,to,source,from,bytes);})};
    gpu.Submit();ngx_observation_copy::Submitted(gpu.queue.Get(),held);
    const auto read_snapshot=ngx_observation_copy::Snapshot(gpu.queue.Get());
    gpu.Verify(read_snapshot.at(0).Get(),D3D12_RESOURCE_STATE_COMMON,4);
    original.Reset();
    if(ngx_observation_copy::Find(identity))throw std::runtime_error("Observation pinned the game's source object");
    const auto final=ngx_observation_copy::Snapshot(gpu.queue.Get());
    if(final.size()!=1 || !ngx_observation_copy::Snapshot(gpu.queue.Get()).empty())throw std::runtime_error("Observation final update retirement failed");
    gpu.Verify(final[0].Get(),D3D12_RESOURCE_STATE_COMMON,4);held.clear();
    desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto abandoned=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_COMMON);
    ngx_observation_copy::Created(abandoned.Get());
    auto unused=ngx_observation_copy::Copied(abandoned.Get(),0,upload.Get(),0,8,[](auto,auto,auto,auto,auto){});
    abandoned.Reset();
    if(!ngx_observation_copy::registry.retired.empty())throw std::runtime_error("Unsubmitted recording retained a retired GPU snapshot");
    std::cout<<"{\"observationCopySourceTest\":true,\"partialWrites\":true,\"gameReadsGpuWrite\":true,\"unsubmittedExcluded\":true,\"sourceNotPinned\":true,\"finalUpdateRetired\":true}"<<std::endl;
}
void ObservationOnlyTest() {
    Gpu gpu; ngx_resources::Source source; ngx_resources::Host host;
    source.scope=host.scope=L"observation-only-";
    D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width=8;desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto original=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    std::vector<ComPtr<ID3D12Resource>> observations{original};
    ID3D12Resource* previous=nullptr;
    for(unsigned value=1;value<=3;++value) {
        if(value>1)gpu.Begin();
        if(value>1)ngx_resources::Change(gpu.list.Get(),original.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        gpu.Stamp(original.Get(),0,value);gpu.Submit();gpu.Begin();
        ngx_parameters::Frame frame;
        source.CopyInputs(gpu.device.Get(),gpu.list.Get(),GetCurrentProcessId(),{},frame,
            [](auto){return D3D12_RESOURCE_STATE_COMMON;},observations);
        gpu.Submit();gpu.Begin();
        std::vector<ID3D12Resource*> parameters(4);
        host.CopyInputs(gpu.device.Get(),gpu.adapter.Get(),gpu.list.Get(),gpu.list.Get(),GetCurrentProcessId(),0,frame,parameters);
        auto& entry=host.entries.at(frame.resources.front().id);
        if(parameters.size()!=4 || entry.output || entry.handle)throw std::runtime_error("Read-only observation acquired a return path");
        if(previous && previous!=entry.local.Get())throw std::runtime_error("Observation local buffer was recreated per frame");
        previous=entry.local.Get();
        host.FinishEvaluation(gpu.device.Get(),gpu.queue.Get(),gpu.list.Get(),gpu.allocator.Get(),frame,GetTickCount64()+30000);
        if(host.evaluated || host.evaluated_event || host.evaluations)throw std::runtime_error("Read-only observations introduced an extra submission/fence");
        gpu.Submit();gpu.Verify(entry.local.Get(),D3D12_RESOURCE_STATE_COMMON,value);
        gpu.Begin();ngx_resources::Change(gpu.list.Get(),entry.local.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        gpu.Stamp(entry.local.Get(),1,99);gpu.Submit();
        gpu.Verify(original.Get(),D3D12_RESOURCE_STATE_COMMON,value);
    }
    std::cout<<"{\"observationOnlyTest\":true,\"frames\":3,\"sameFrameValues\":true,\"localReused\":true,\"extraSubmissions\":0,\"extraCpuWaits\":0,\"gameUnchanged\":true}"<<std::endl;
}
void ObservationLifetimeTest() {
    Gpu gpu; ngx_resources::Source source; ngx_resources::Host host;
    source.scope=host.scope=L"observation-lifetime-";
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=8;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto create=[&]{auto resource=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_COMMON);
        ngx_observation_copy::Created(resource.Get());return resource;};
    auto first=create(),second=create();auto* original_first=first.Get();
    auto sample=[&](ID3D12Resource* resource,unsigned value){
        ngx_resources::Change(gpu.list.Get(),resource,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        gpu.Stamp(resource,0,value);
        ngx_resources::Change(gpu.list.Get(),resource,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
        auto reference=ngx_observation_copy::Copied(resource,0,resource,0,8,
            [&](auto destination,auto to,auto input,auto from,auto bytes){gpu.list->CopyBufferRegion(destination,to,input,from,bytes);});
        return reference;
    };
    // Recording order deliberately differs from creation order.
    std::vector<ngx_observation_copy::Reference> recorded{sample(second.Get(),22),sample(first.Get(),11)};
    gpu.Submit();ngx_observation_copy::Submitted(gpu.queue.Get(),recorded);recorded.clear();
    auto transfer=[&]{
        auto observations=ngx_observation_copy::Snapshot(gpu.queue.Get());
        gpu.Begin();ngx_parameters::Frame frame;
        source.CopyInputs(gpu.device.Get(),gpu.list.Get(),GetCurrentProcessId(),{},frame,
            [](auto){return D3D12_RESOURCE_STATE_COMMON;},observations);
        gpu.Submit();gpu.Begin();std::vector<ID3D12Resource*> parameters(4);
        host.CopyInputs(gpu.device.Get(),gpu.adapter.Get(),gpu.list.Get(),gpu.list.Get(),GetCurrentProcessId(),0,frame,parameters);
        host.FinishEvaluation(gpu.device.Get(),gpu.queue.Get(),gpu.list.Get(),gpu.allocator.Get(),frame,GetTickCount64()+30000);
        gpu.Submit();source.Retire(frame);host.Retire(frame);return frame;
    };
    auto frame=transfer();
    if(frame.resources.size()!=2)throw std::runtime_error("Observation creation-order fixture has unexpected objects");
    const auto first_id=frame.resources[0].id,second_id=frame.resources[1].id;
    gpu.Verify(host.entries.at(first_id).local.Get(),D3D12_RESOURCE_STATE_COMMON,11);
    gpu.Verify(host.entries.at(second_id).local.Get(),D3D12_RESOURCE_STATE_COMMON,22);
    // Model a plugin's public AddRef, without any plugin implementation.
    ComPtr<ID3D12Resource> retained=host.entries.at(first_id).local;
    first.Reset();
    if(ngx_observation_copy::Find(original_first))throw std::runtime_error("Host observation retained the game resource");
    frame=transfer();
    if(frame.resources.size()!=2 || frame.resources[0].id!=first_id
        || host.entries.at(first_id).local.Get()!=retained.Get())throw std::runtime_error("Final observation update changed identity");
    frame=transfer();
    if(frame.resources.size()!=1 || frame.resources[0].id!=second_id || host.entries.contains(first_id))
        throw std::runtime_error("Retired observation remained in active transport");
    gpu.Verify(retained.Get(),D3D12_RESOURCE_STATE_COMMON,11);
    auto third=create();gpu.Begin();recorded={sample(third.Get(),33)};
    gpu.Submit();ngx_observation_copy::Submitted(gpu.queue.Get(),recorded);recorded.clear();
    frame=transfer();
    if(frame.resources.size()!=2 || frame.resources[0].id!=second_id || frame.resources[1].id<=second_id)
        throw std::runtime_error("New observation reused a retired transport identity");
    gpu.Verify(host.entries.at(frame.resources[1].id).local.Get(),D3D12_RESOURCE_STATE_COMMON,33);
    gpu.Verify(retained.Get(),D3D12_RESOURCE_STATE_COMMON,11);
    if(host.evaluated || host.evaluations)throw std::runtime_error("Observation lifecycle introduced an evaluation wait");
    second.Reset();third.Reset();ngx_observation_copy::Snapshot(gpu.queue.Get());
    std::cout<<"{\"observationLifetimeTest\":true,\"creationOrder\":true,\"sourceNotPinned\":true,\"finalValueRetained\":true,\"newIdentity\":true,\"extraEvaluationWaits\":0}"<<std::endl;
}
#include "resource_bank_rebind_test.hpp"
#include "audience_producer_fence_test.hpp"
#include "depth_snapshot_test.hpp"
int Parent(){
    AudienceSelectionTest();
    AudienceProducerFenceTest();
    SegmentReleaseOrderTest();
    ContinuationRecordingTest();
    ResourceBankRebindTest();
    InputBatchTest();
    ObservationCopySourceTest();
    ObservationOnlyTest();
    ObservationLifetimeTest();
    OutputObservationTest();
    ColorNormalizationTest();
    UiColorTest();
    Gpu gpu; const auto pid=GetCurrentProcessId(); const auto mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),Name(pid,L"metadata").c_str()); if(!mapping || GetLastError()==ERROR_ALREADY_EXISTS)throw std::runtime_error("test source metadata");
    auto* shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared))); if(!shared)throw std::runtime_error("test source view"); new(shared)Shared{}; shared->producer_pid=pid; shared->adapter=gpu.device->GetAdapterLuid(); shared->lane_count=2; shared->deadline=GetTickCount64()+60000;
    const auto failure=Event(pid,L"failed",true,true); HANDLE inputs[2],outputs[2],acks[2]; PROCESS_INFORMATION children[2]{};
    wchar_t executable[32768]; if(!GetModuleFileNameW(nullptr,executable,32768))throw std::runtime_error("test executable path");
    for(unsigned lane=0;lane<2;++lane){
        inputs[lane]=Event(pid,LaneSuffix(lane,L"input").c_str(),true); outputs[lane]=Event(pid,LaneSuffix(lane,L"output").c_str(),true); acks[lane]=Event(pid,LaneSuffix(lane,L"ack").c_str(),true);
        std::wstring command=L"\""+std::wstring(executable)+L"\" --child "+std::to_wstring(pid)+L" "+std::to_wstring(lane); STARTUPINFOW start{}; start.cb=sizeof(start); Sleep(500);
        if(!CreateProcessW(executable,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&start,&children[lane]))throw std::runtime_error("test child launch"); Sleep(500); CloseHandle(children[lane].hThread);
    }
    ngx_resources::Source source; ParameterBuffer parameters; std::vector<ComPtr<ID3D12Resource>> objects,observations;
    std::array<unsigned long long,3> previous_ids{};
    for(unsigned sequence=1;sequence<=8;++sequence){
        if(sequence>1)gpu.Begin();
        if(sequence==1 || sequence==5){
            objects.clear(); D3D12_RESOURCE_DESC d{}; d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; d.Width=sequence==1?256:512; d.Height=d.DepthOrArraySize=d.MipLevels=1; d.SampleDesc.Count=1; d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; d.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS; objects.push_back(Texture(gpu.device.Get(),d,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
            observations.clear();auto observed_desc=d;observed_desc.Width=8;observations.push_back(Texture(gpu.device.Get(),observed_desc,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
            d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width=8; d.Height=8; d.Format=DXGI_FORMAT_R32_UINT; d.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN; objects.push_back(Texture(gpu.device.Get(),d,false,D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
        }
        ngx_parameters::Snapshot snapshot; snapshot.id=1; snapshot.from_factory=true; const bool empty=sequence==6;
        if(!empty){snapshot.values.push_back({"unknown.buffer",ngx_parameters::Kind::d3d12,ngx_parameters::Bits(objects[0].Get()),1}); snapshot.values.push_back({"unknown.texture",ngx_parameters::Kind::d3d12,ngx_parameters::Bits(objects[1].Get()),2}); snapshot.values.push_back({"unknown.alias",ngx_parameters::Kind::pointer,ngx_parameters::Bits(objects[0].Get()),3});}
        std::array<ID3D12Resource*,4> primary{}; const auto collected=ngx_parameters::CollectResources(snapshot,snapshot,primary); ngx_parameters::Frame frame; frame.creation=frame.evaluation=ngx_parameters::Prepare(snapshot,collected);
        std::vector<ComPtr<ID3D12Resource>> active=empty?std::vector<ComPtr<ID3D12Resource>>{}:objects;
        for(unsigned i=0;i<active.size();++i)gpu.Stamp(active[i].Get(),i,sequence);
        if(!empty)gpu.Stamp(observations[0].Get(),2,sequence);
        if(sequence==2)ngx_resources::Change(gpu.list.Get(),active[0].Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON);
        source.CopyInputs(gpu.device.Get(),gpu.list.Get(),pid,active,frame,[&](auto resource){return sequence==2 && resource==active[0].Get()?D3D12_RESOURCE_STATE_COMMON:D3D12_RESOURCE_STATE_UNORDERED_ACCESS;},empty?std::span<const ComPtr<ID3D12Resource>>{}:std::span<const ComPtr<ID3D12Resource>>(observations)); gpu.Submit();
        if(!empty){
            if(frame.resources.size()!=previous_ids.size())throw std::runtime_error("test additional resource count");
            for(unsigned i=0;i<previous_ids.size();++i){
                const auto id=frame.resources[i].id;
                if(sequence==2 || sequence==3 || sequence==4 || sequence==8){if(id!=previous_ids[i])throw std::runtime_error("Scene packet recreated an unchanged NGX resource");}
                if(sequence==5 || sequence==7){if(id==previous_ids[i])throw std::runtime_error("Changed or reloaded NGX resource reused a retired identity");}
                previous_ids[i]=id;
            }
        }
        for(const auto& [key,entry]:source.entries)if(key.second && entry.original)throw std::runtime_error("Observation source was pinned by persistent mirror");
        // No child has received this packet: no named return resource exists.
        // Suppressed processing must preserve the native values without opening it.
        LaneOutput suppressed{};
        gpu.Begin();source.CopyReturns(gpu.device.Get(),gpu.list.Get(),pid,1,frame,sequence,suppressed);gpu.Submit();
        for(unsigned i=0;i<active.size();++i)gpu.Verify(active[i].Get(),frame.resources[i].state,sequence);
        parameters.Publish(*shared,frame); shared->sequence=sequence; for(auto input:inputs)if(!SetEvent(input))throw std::runtime_error("test notify input");
        for(unsigned lane=0;lane<2;++lane){Wait(outputs[lane],failure,*shared); if(shared->lanes[lane].completed!=sequence)throw std::runtime_error("test returned sequence");}
        if(!empty){
            for(unsigned lane=0;lane<2;++lane) for(const auto& r:frame.resources){if(r.observation)continue;auto returned=Open<ID3D12Resource>(gpu.device.Get(),pid,LaneSuffix(lane,ngx_resources::Suffix(r.id,L"return").c_str()).c_str()); gpu.Verify(returned.Get(),D3D12_RESOURCE_STATE_COMMON,100*(lane+1)+sequence);}
            // Exports now exist, but an older completion still cannot authorize a copy.
            suppressed.additional_return_sequence=sequence-1;
            gpu.Begin();source.CopyReturns(gpu.device.Get(),gpu.list.Get(),pid,1,frame,sequence,suppressed);gpu.Submit();
            for(unsigned i=0;i<active.size();++i)gpu.Verify(active[i].Get(),frame.resources[i].state,sequence);
            gpu.Begin(); source.CopyReturns(gpu.device.Get(),gpu.list.Get(),pid,1,frame,sequence,shared->lanes[1]); gpu.Submit(); for(unsigned i=0;i<active.size();++i)gpu.Verify(active[i].Get(),frame.resources[i].state,200+sequence);
            gpu.Verify(observations[0].Get(),D3D12_RESOURCE_STATE_COMMON,sequence); // Neither lane's intentional edit may reach the game object.
        }
        source.Retire(frame); if(empty && !source.entries.empty())throw std::runtime_error("test source retirement failed");
        if(!empty) {
            source.Retire({},false); // A scene packet cannot retire any NGX-stage resource.
            if(source.entries.size()!=frame.resources.size())throw std::runtime_error("Scene packet retired a live NGX resource mirror");
            for(const auto& r:frame.resources){const auto found=std::find_if(source.entries.begin(),source.entries.end(),[&](const auto& e){return e.second.id==r.id;});if(found==source.entries.end() || (!r.observation && !found->second.returns[1]))throw std::runtime_error("Scene packet lost a resource or its opened return");}
        }
        std::cout<<"{\"frame\":"<<sequence<<",\"resources\":"<<frame.resources.size()<<",\"verified\":true}"<<std::endl;
        for(auto ack:acks) if(!SetEvent(ack))throw std::runtime_error("test source ack");
    }
    for(auto child:children){Sleep(500); if(WaitForSingleObject(child.hProcess,10000)!=WAIT_OBJECT_0)throw std::runtime_error("test child did not exit"); Sleep(500); DWORD code=0; if(!GetExitCodeProcess(child.hProcess,&code) || code)throw std::runtime_error("test child exit error"); CloseHandle(child.hProcess);}
    UnmapViewOfFile(shared); CloseHandle(mapping);
    std::cout<<"{\"passed\":true,\"processes\":3,\"frames\":8,\"gpuBufferAndTexture\":true,\"aliases\":true,\"laneIsolation\":true,\"stateChange\":true,\"bWriteback\":true,\"retirementAndReload\":true,\"cacheReuseAcrossScenePackets\":true}\n"; return 0;
}
int CancelBeforeFirstInput(const wchar_t* helper) {
    const auto pid=GetCurrentProcessId();
    const auto mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),Name(pid,L"metadata").c_str());
    if(!mapping || GetLastError()==ERROR_ALREADY_EXISTS)throw std::runtime_error("Cancellation test metadata create failed");
    auto* shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
    if(!shared)throw std::runtime_error("Cancellation test metadata map failed");
    new(shared) Shared{};shared->producer_pid=pid;
    std::vector<HANDLE> events{Event(pid,L"failed",true,true)};
    for(const auto* suffix:{L"input",L"output",L"closing",L"ack",L"registered"})events.push_back(Event(pid,LaneSuffix(0,suffix).c_str(),true));
    std::wstring command=L"\""+std::wstring(helper)+L"\" "+std::to_wstring(pid)+L" 0 --copy";
    STARTUPINFOW start{};start.cb=sizeof(start);PROCESS_INFORMATION child{};
    Sleep(500);
    if(!CreateProcessW(helper,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&start,&child))throw std::runtime_error("Cancellation test helper launch failed");
    Sleep(500);CloseHandle(child.hThread);
    if(WaitForSingleObject(events[5],5000)!=WAIT_OBJECT_0)throw std::runtime_error("Cancellation test helper did not register");
    if(!SetEvent(events[3]))throw std::runtime_error("Cancellation test close notification failed");
    Sleep(500);
    if(WaitForSingleObject(child.hProcess,5000)!=WAIT_OBJECT_0)throw std::runtime_error("Cancellation test helper did not exit");
    Sleep(500);DWORD code=STILL_ACTIVE;
    if(!GetExitCodeProcess(child.hProcess,&code))throw std::runtime_error("Cancellation test helper exit query failed");
    const bool passed=code==0 && !shared->failed;
    CloseHandle(child.hProcess);for(auto handle:events)CloseHandle(handle);UnmapViewOfFile(shared);CloseHandle(mapping);
    if(!passed)throw std::runtime_error("Normal cancellation before first input was reported as a host failure; exit="+std::to_string(code));
    std::cout<<"{\"cancelBeforeFirstInput\":true,\"realHelperProcess\":true,\"pluginExecution\":false}"<<std::endl;return 0;
}
void RenderPassObservationContract() {
    Gpu gpu;ngx_output::InstallNativeDevice(gpu.device.Get());ngx_output::InstallNativeList(gpu.list.Get());ngx_output::InstallNativeQueue(gpu.queue.Get());
    ComPtr<ID3D12GraphicsCommandList4> pass;Check(gpu.list.As(&pass),"render pass test interface");
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=4;
    desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    auto output=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
    auto other=Texture(gpu.device.Get(),desc,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
    D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=2;
    ComPtr<ID3D12DescriptorHeap> heap;Check(gpu.device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)),"render pass test RTVs");
    const auto first=heap->GetCPUDescriptorHandleForHeapStart();auto second=first;second.ptr+=ngx_output::stride;
    gpu.device->CreateRenderTargetView(output.Get(),nullptr,first);gpu.device->CreateRenderTargetView(other.Get(),nullptr,second);
    D3D12_RENDER_PASS_RENDER_TARGET_DESC targets[2]{};
    targets[0].cpuDescriptor=first;targets[0].BeginningAccess.Type=D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_PRESERVE;
    targets[1].cpuDescriptor=second;targets[1].BeginningAccess.Type=D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR;
    for(auto& t:targets){t.EndingAccess.Type=D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE;t.BeginningAccess.Clear.ClearValue.Format=desc.Format;for(float& c:t.BeginningAccess.Clear.ClearValue.Color)c=1;}
    ngx_output::Begin(output.Get());pass->BeginRenderPass(2,targets,nullptr,D3D12_RENDER_PASS_FLAG_NONE);
    if(!ngx_output::RenderTarget(gpu.list.Get()) || ngx_output::CloseRecording()!=0)throw std::runtime_error("Unrelated MRT clear was counted as output");
    pass->EndRenderPass();if(ngx_output::RenderTarget(gpu.list.Get()))throw std::runtime_error("Render pass targets outlived the pass");gpu.Submit();
    gpu.Begin();targets[0].BeginningAccess.Type=D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR;
    ngx_output::Begin(output.Get());pass->BeginRenderPass(1,targets,nullptr,D3D12_RENDER_PASS_FLAG_NONE);pass->EndRenderPass();
    if(ngx_output::CloseRecording()!=4)throw std::runtime_error("Render pass output clear was not observed");gpu.Submit();
    if(ngx_output::Completed()!=4)throw std::runtime_error("Render pass output was not submitted");
    gpu.Verify(output.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,0xffffffffu);
    std::cout<<"{\"renderPassObservation\":true,\"realGpuClear\":true,\"unrelatedMrtExcluded\":true,\"endUnbindsTargets\":true}"<<std::endl;
}
int CallbackContract() {
    RenderPassObservationContract();
    Gpu gpu;ComPtr<ID3D11Device> d11;
    const auto previous_capture=twinmeleon::downstream_replay::deferred_commands_enabled.exchange(true);
    const auto previous_enabled=continuation::enabled;continuation::enabled=false;
    if(!ngx_command_tape::Capturing())throw std::runtime_error("Inactive reset test did not enable metadata capture");
    continuation::CaptureReset(gpu.list.Get(),nullptr);
    if(continuation::registry.contains(gpu.list.Get()))throw std::runtime_error("Inactive capture attached a command list");
    continuation::enabled=previous_enabled;twinmeleon::downstream_replay::deferred_commands_enabled=previous_capture;
    std::cout<<"{\"inactiveCaptureReset\":true,\"metadataEnabled\":true,\"noRegistrationRequired\":true}"<<std::endl;
    Check(D3D11CreateDevice(gpu.adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d11,nullptr,nullptr),"callback test D3D11 device");
    ngx_callbacks::Initialize(gpu.device.Get(),d11.Get());
    D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=256;
    buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;ID3D12Resource* resource12=nullptr;
    ngx_callbacks::Allocate12(&buffer,D3D12_RESOURCE_STATE_COMMON,&heap,&resource12);ngx_callbacks::Check();
    if(!resource12 || resource12->GetDesc().Width!=buffer.Width)throw std::runtime_error("D3D12 callback allocation shape mismatch");
    ngx_callbacks::Release(resource12);
    D3D11_BUFFER_DESC description{};description.ByteWidth=256;ID3D11Buffer* resource11=nullptr;
    ngx_callbacks::AllocateBuffer11(&description,&resource11);ngx_callbacks::Check();
    D3D11_BUFFER_DESC actual{};if(resource11)resource11->GetDesc(&actual);
    if(!resource11 || actual.ByteWidth!=description.ByteWidth)throw std::runtime_error("D3D11 buffer callback allocation shape mismatch");
    ngx_callbacks::Release(resource11);
    D3D11_TEXTURE2D_DESC texture{};texture.Width=texture.Height=2;texture.MipLevels=texture.ArraySize=1;
    texture.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;texture.SampleDesc.Count=1;ID3D11Texture2D* resourceTexture=nullptr;
    ngx_callbacks::AllocateTexture11(&texture,&resourceTexture);ngx_callbacks::Check();
    D3D11_TEXTURE2D_DESC textureActual{};if(resourceTexture)resourceTexture->GetDesc(&textureActual);
    if(!resourceTexture || textureActual.Format!=texture.Format || textureActual.Width!=2)throw std::runtime_error("D3D11 texture callback allocation shape mismatch");
    ngx_callbacks::Release(resourceTexture);
    if(ngx_callbacks::allocations!=3 || ngx_callbacks::releases!=3)throw std::runtime_error("Callback allocation/release counts differ");
    std::cout<<"{\"localCallbacks\":true,\"d3d12Allocation\":true,\"d3d11Buffer\":true,\"d3d11Texture\":true,\"releases\":3}"<<std::endl;
    return 0;
}
void NativeResourceLifetimeTest() {
    Gpu gpu;
    D3D12_RESOURCE_DESC description{};description.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;description.Width=256;
    description.Height=description.DepthOrArraySize=description.MipLevels=description.SampleDesc.Count=1;
    description.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    auto resource=Texture(gpu.device.Get(),description,false,D3D12_RESOURCE_STATE_COMMON);
    auto lifetime=std::make_shared<twinmeleon::d3d12_resource_lifetime::state>();
    Check(twinmeleon::d3d12_resource_lifetime::attach(resource.Get(),lifetime),"native lifetime test attach");
    auto retained=resource;resource.Reset();
    if(lifetime->retired.load())throw std::runtime_error("Native lifetime retired before last resource reference");
    retained.Reset();
    if(!lifetime->retired.load())throw std::runtime_error("Native lifetime missed destruction outside ReShade");
    std::cout<<"{\"nativeResourceLifetime\":true,\"doesNotRetainResource\":true,\"lastReleaseObserved\":true}"<<std::endl;
}
void ShaderUavUsageTest(){
    static constexpr char shader[]="Texture2D<float4> input:register(t0); Texture2D<float4> unusedInput:register(t3); RWTexture2D<float4> output:register(u0); RWTexture2D<float4> unused:register(u3); [numthreads(1,1,1)] void main(uint3 id:SV_DispatchThreadID){output[id.xy]=input.Load(int3(id.xy,0));}";
    ComPtr<ID3DBlob> code,error;Check(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"main","cs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error),"shader usage fixture compile");
    Gpu gpu;D3D12_DESCRIPTOR_RANGE ranges[]={{D3D12_DESCRIPTOR_RANGE_TYPE_UAV,4,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,0,0,4}};
    D3D12_ROOT_PARAMETER parameter{};parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;parameter.DescriptorTable={2,ranges};
    D3D12_ROOT_SIGNATURE_DESC root_description{1,&parameter,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ComPtr<ID3DBlob> root_code;Check(D3D12SerializeRootSignature(&root_description,D3D_ROOT_SIGNATURE_VERSION_1,&root_code,&error),"shader usage fixture root serialize");
    ComPtr<ID3D12RootSignature> root;Check(gpu.device->CreateRootSignature(0,root_code->GetBufferPointer(),root_code->GetBufferSize(),IID_PPV_ARGS(&root)),"shader usage fixture root");
    D3D12_COMPUTE_PIPELINE_STATE_DESC description{};description.pRootSignature=root.Get();description.CS={code->GetBufferPointer(),code->GetBufferSize()};
    ComPtr<ID3D12PipelineState> pipeline;Check(gpu.device->CreateComputePipelineState(&description,IID_PPV_ARGS(&pipeline)),"shader usage fixture PSO");
    twinmeleon::d3d12_shader_usage::Created(pipeline.Get(),description);
    auto usage=twinmeleon::d3d12_shader_usage::Get(pipeline.Get());
    if(!usage || FAILED(usage->status) || !usage->Uses(0,0,D3D12_SHADER_VISIBILITY_ALL) || usage->Uses(3,0,D3D12_SHADER_VISIBILITY_ALL) || usage->Uses(0,1,D3D12_SHADER_VISIBILITY_ALL) ||
        !usage->Uses(0,0,D3D12_SHADER_VISIBILITY_ALL,2) || usage->Uses(3,0,D3D12_SHADER_VISIBILITY_ALL,2))
        throw std::runtime_error("Shader UAV declarations did not distinguish used, unused and other-space bindings");
    pipeline.Reset();if(!usage->Uses(0,0,D3D12_SHADER_VISIBILITY_ALL))throw std::runtime_error("Shader usage metadata did not outlive PSO retirement");
    std::cout<<"{\"shaderUavUsage\":true,\"unusedRootSlotExcluded\":true,\"registerSpaceChecked\":true,\"metadataLease\":true}"<<std::endl;
}
void DebugLayerRoutingTest(){
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"test debug layer");debug->EnableDebugLayer();
    Gpu gpu;continuation::enabled=true;continuation::Attach(gpu.list.Get());
    Check(gpu.list->Close(),"test routed debug close");gpu.Begin();gpu.Submit();
    continuation::Detach(gpu.list.Get());continuation::enabled=false;
    std::cout<<"{\"debugLayerRouting\":true,\"resetAndSubmission\":true}"<<std::endl;
}
void BoundDescriptorTableTest(){
    Gpu gpu;D3D12_DESCRIPTOR_HEAP_DESC description{};description.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    description.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;description.NumDescriptors=32;
    ComPtr<ID3D12DescriptorHeap> unrelated,current;
    Check(gpu.device->CreateDescriptorHeap(&description,IID_PPV_ARGS(&unrelated)),"bound table unrelated heap");
    description.NumDescriptors=80;Check(gpu.device->CreateDescriptorHeap(&description,IID_PPV_ARGS(&current)),"bound table current heap");
    const auto stride=gpu.device->GetDescriptorHandleIncrementSize(description.Type);
    const std::array<ID3D12DescriptorHeap*,1> bound{current.Get()};
    auto table=current->GetGPUDescriptorHandleForHeapStart();table.ptr+=17*stride;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu{};UINT remaining=0,increment=0;D3D12_DESCRIPTOR_HEAP_TYPE type{};
    if(!twinmeleon::d3d12_bound_descriptor_table::resolve(gpu.device.Get(),bound,table,cpu,remaining,increment,type) ||
        cpu.ptr!=current->GetCPUDescriptorHandleForHeapStart().ptr+17*stride || remaining!=63 || increment!=stride || type!=description.Type)
        throw std::runtime_error("Bound descriptor table did not use the current heap identity");
    if(twinmeleon::d3d12_bound_descriptor_table::resolve(gpu.device.Get(),bound,unrelated->GetGPUDescriptorHandleForHeapStart(),cpu,remaining,increment,type))
        throw std::runtime_error("Unbound descriptor heap was accepted");
    std::cout<<"{\"boundDescriptorTable\":true,\"currentHeapIdentity\":true,\"unboundHeapRejected\":true,\"offset\":17,\"remaining\":63}"<<std::endl;
}
inline ID3D12Resource* pending_seed_shadow=nullptr;
inline bool pending_seed_resolved=false;
void PendingSeedSubmissionTest(){
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"seed submission debug layer");debug->EnableDebugLayer();
    Gpu gpu;ComPtr<ID3D12InfoQueue> messages;Check(gpu.device.As(&messages),"seed submission messages");messages->ClearStoredMessages();
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;shape.Width=256;shape.Height=shape.DepthOrArraySize=shape.MipLevels=1;
    shape.SampleDesc.Count=1;shape.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto original=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_COPY_DEST),shadow=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_UPLOAD;shape.Flags=D3D12_RESOURCE_FLAG_NONE;ComPtr<ID3D12Resource> upload,readback;
    Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload)),"seed submission upload");
    memory.Type=D3D12_HEAP_TYPE_READBACK;Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)),"seed submission readback");
    void* mapped=nullptr;const D3D12_RANGE none{0,0};Check(upload->Map(0,&none,&mapped),"seed submission fill");std::fill_n(static_cast<UINT*>(mapped),64,73);upload->Unmap(0,nullptr);
    auto source=gpu.list;auto native_table=*reinterpret_cast<void***>(gpu.queue.Get());
    struct Restore {ID3D12GraphicsCommandList* source;ID3D12CommandQueue* queue;~Restore(){twinmeleon::downstream_replay::route_observer=nullptr;continuation::boundary=nullptr;continuation::Detach(source);continuation::enabled=false;continuation::queues.erase(queue);pending_seed_shadow=nullptr;}} restore{source.Get(),gpu.queue.Get()};
    continuation::enabled=true;continuation::separate_submit=true;continuation::report=[](const char*,const std::string&){};
    continuation::original_execute=reinterpret_cast<continuation::Execute>(native_table[10]);continuation::Attach(source.Get());
    continuation::InitialState(original.Get(),D3D12_RESOURCE_STATE_COPY_DEST);
    source->CopyResource(original.Get(),upload.Get());ngx_resources::Change(source.Get(),original.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    continuation::Split(source.Get(),77);auto state=continuation::Find(source.Get());state->segments.back().inputs[3]=original;
    ngx_resources::Change(source.Get(),shadow.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
    source->CopyResource(readback.Get(),shadow.Get());Check(source->Close(),"seed submission tail close");
    twinmeleon::downstream_replay::route_callbacks replay{};pending_seed_shadow=shadow.Get();pending_seed_resolved=false;
    replay.seed_pending=[](unsigned long long value)noexcept{return value==77 && !pending_seed_resolved;};
    replay.resolve_seed=[](ID3D12GraphicsCommandList* list,ID3D12Resource* input,unsigned long long value,D3D12_RESOURCE_STATES before)noexcept{
        if(value!=77 || before!=D3D12_RESOURCE_STATE_UNORDERED_ACCESS)std::terminate();
        twinmeleon::d3d12_replay_resource_parts::States parts;
        twinmeleon::d3d12_replay_resource_parts::copy(list,input,pending_seed_shadow,D3D12_RESOURCE_STATE_COPY_DEST,parts,{{0,before}});pending_seed_resolved=true;
    };
    // The ordinary boundary intentionally has no live host return.
    continuation::boundary=[](ID3D12CommandQueue*,ID3D12Fence*,UINT64,const continuation::Segment&){};
    twinmeleon::downstream_replay::route_observer=&replay;ID3D12CommandList* lists[]={source.Get()};continuation::ExecuteSplit(gpu.queue.Get(),1,lists);
    if(!pending_seed_resolved || continuation::queues.at(gpu.queue.Get()).pending.back().seed_initializers.size()!=1)throw std::runtime_error("Seed initialization was skipped or its recording was not retained");
    Check(gpu.queue->Signal(gpu.fence.Get(),++gpu.sequence),"seed submission signal");WaitFence(gpu.fence.Get(),gpu.sequence,gpu.event,GetTickCount64()+30000);
    const D3D12_RANGE data{0,256};Check(readback->Map(0,&data,&mapped),"seed submission verify");bool same=true;for(UINT i=0;i<64;++i)same&=static_cast<UINT*>(mapped)[i]==73;readback->Unmap(0,&none);
    if(!same)throw std::runtime_error("Recorded tail ran before its native seed copy");
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i){SIZE_T bytes=0;Check(messages->GetMessage(i,nullptr,&bytes),"seed message size");std::vector<BYTE> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&bytes),"seed message");if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    continuation::Retire();continuation::ForgetResource(original.Get());
    std::cout<<"{\"pendingSeedSubmission\":true,\"hostReturnAbsent\":true,\"gpuBytesVerified\":true,\"recordingRetained\":true,\"apiErrors\":0}"<<std::endl;
}
void DepthKernelLayoutTest(bool simultaneous=true){
    ComPtr<ID3D12Debug1> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"depth layout debug layer");debug->EnableDebugLayer();debug->SetEnableGPUBasedValidation(TRUE);
    Gpu gpu;ComPtr<ID3D12InfoQueue> messages;Check(gpu.device.As(&messages),"depth layout info queue");messages->ClearStoredMessages();
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;shape.Width=shape.Height=16;
    shape.DepthOrArraySize=shape.MipLevels=1;shape.SampleDesc.Count=1;shape.Format=DXGI_FORMAT_R32G8X24_TYPELESS;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_DEFAULT;ComPtr<ID3D12Resource> input;
    Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,nullptr,IID_PPV_ARGS(&input)),"depth layout source");
    shape.Format=DXGI_FORMAT_R32_FLOAT;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    if(simultaneous)shape.Flags|=D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
    auto output=Texture(gpu.device.Get(),shape,true,D3D12_RESOURCE_STATE_COMMON);Kernel depth;depth.Init(gpu.device.Get(),depth_copy_shader);
    ngx_resources::Change(gpu.list.Get(),output.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    depth.Draw(gpu.device.Get(),gpu.list.Get(),input.Get(),DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS,output.Get(),16,16,16,16);
    ngx_resources::Change(gpu.list.Get(),output.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON);gpu.Submit();
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T bytes=0;Check(messages->GetMessage(i,nullptr,&bytes),"depth layout message size");std::vector<BYTE> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        Check(messages->GetMessage(i,message,&bytes),"depth layout message");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);
    }
    std::cout<<"{\"depthKernelLayout\":true,\"simultaneousAccess\":"<<(simultaneous?"true":"false")<<",\"explicitUavTransition\":true,\"gpuValidationErrors\":0}"<<std::endl;
}
void PartialSubresourceCopyTest(){
    using namespace twinmeleon::d3d12_replay_resource_parts;
    D3D12_RESOURCE_DESC range{};range.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    range.DepthOrArraySize=6;range.MipLevels=3;
    const auto selected=writable_range(range,1,2,3,0,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    if(selected.size()!=3 || !selected.contains(7) || !selected.contains(10) || !selected.contains(13))
        throw std::runtime_error("Writable array range did not preserve mip/slice selection");
    const auto remaining=writable_range(range,1,2,UINT_MAX,0,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    if(remaining.size()!=4 || !remaining.contains(7) || !remaining.contains(16))
        throw std::runtime_error("All-remaining writable range was not resolved against the resource");
    for(const auto count:{UINT_MAX-1,7u}) {
        bool rejected=false;
        try{writable_range(range,0,0,count,0,D3D12_RESOURCE_STATE_RENDER_TARGET);}
        catch(const std::runtime_error& error){rejected=std::string(error.what()).find("count="+std::to_string(count))!=std::string::npos;}
        if(!rejected)throw std::runtime_error("Oversized writable range was expanded or lost its diagnostic");
    }
    range.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    if(writable_range(range,UINT_MAX,UINT_MAX,UINT_MAX,UINT_MAX,D3D12_RESOURCE_STATE_UNORDERED_ACCESS).size()!=1)
        throw std::runtime_error("Buffer writable footprint was interpreted as texture slices");
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"partial copy debug layer");debug->EnableDebugLayer();
    Gpu gpu;ComPtr<ID3D12InfoQueue> messages;Check(gpu.device.As(&messages),"partial copy info queue");messages->ClearStoredMessages();
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;shape.Width=shape.Height=8;
    shape.DepthOrArraySize=1;shape.MipLevels=2;shape.Format=DXGI_FORMAT_R32_UINT;shape.SampleDesc.Count=1;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_DEFAULT;ComPtr<ID3D12Resource> original,shadow;
    Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&original)),"partial copy original");
    Check(gpu.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&shape,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&shadow)),"partial copy private");
    auto heap=gpu.descriptors.Get();gpu.list->SetDescriptorHeaps(1,&heap);const auto stride=gpu.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    auto heap_shape=heap->GetDesc();heap_shape.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;ComPtr<ID3D12DescriptorHeap> readable;
    Check(gpu.device->CreateDescriptorHeap(&heap_shape,IID_PPV_ARGS(&readable)),"partial copy readable descriptors");
    for(UINT part=0;part<2;++part) {
        auto cpu=heap->GetCPUDescriptorHandleForHeapStart();cpu.ptr+=part*stride;auto handle=heap->GetGPUDescriptorHandleForHeapStart();handle.ptr+=part*stride;
        D3D12_UNORDERED_ACCESS_VIEW_DESC view{};view.Format=shape.Format;view.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;view.Texture2D.MipSlice=part;
        gpu.device->CreateUnorderedAccessView(original.Get(),nullptr,&view,cpu);auto readable_cpu=readable->GetCPUDescriptorHandleForHeapStart();readable_cpu.ptr+=part*stride;
        gpu.device->CreateUnorderedAccessView(original.Get(),nullptr,&view,readable_cpu);const UINT value[]={17+part,17+part,17+part,17+part};
        gpu.list->ClearUnorderedAccessViewUint(handle,readable_cpu,original.Get(),value,0,nullptr);
    }
    D3D12_RESOURCE_BARRIER ordered{};ordered.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;ordered.UAV.pResource=original.Get();gpu.list->ResourceBarrier(1,&ordered);
    States parts;copy(gpu.list.Get(),original.Get(),shadow.Get(),D3D12_RESOURCE_STATE_COPY_DEST,parts,{{0,D3D12_RESOURCE_STATE_UNORDERED_ACCESS}});
    ComPtr<ID3D12DebugCommandList> validation;Check(gpu.list.As(&validation),"partial copy command validation");
    if(!validation->AssertResourceState(original.Get(),1,D3D12_RESOURCE_STATE_UNORDERED_ACCESS) ||
        !validation->AssertResourceState(shadow.Get(),1,D3D12_RESOURCE_STATE_COPY_DEST) || parts.size()!=1 || !parts.contains(0))
        throw std::runtime_error("Copying mip 0 changed unrelated mip 1");
    gpu.Submit();gpu.Verify(original.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,18,1);gpu.Verify(shadow.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,17);
    gpu.Begin();copy(gpu.list.Get(),original.Get(),shadow.Get(),D3D12_RESOURCE_STATE_COPY_DEST,parts,{{1,D3D12_RESOURCE_STATE_UNORDERED_ACCESS}});gpu.Submit();
    gpu.Verify(shadow.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,18,1);gpu.Verify(shadow.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,17);
    D3D12_SHADER_RESOURCE_VIEW_DESC read{};read.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;read.Texture2D.MostDetailedMip=1;read.Texture2D.MipLevels=1;
    if(reads(shape,&read,2)!=std::vector<UINT>{1})throw std::runtime_error("SRV mip footprint differs");
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i) {
        SIZE_T bytes=0;Check(messages->GetMessage(i,nullptr,&bytes),"partial copy message size");std::vector<BYTE> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        Check(messages->GetMessage(i,message,&bytes),"partial copy message");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);
    }
    std::cout<<"{\"partialSubresourceCopy\":true,\"unrelatedNativeMipPreserved\":true,\"lazyMipCopy\":true,\"gpuBytesVerified\":true,\"apiErrors\":0}"<<std::endl;
}
void StrippedShaderReflectionProbe(){
    static constexpr char source[]="Texture2D<float4> input:register(t0); RWTexture2D<float4> output:register(u0); [numthreads(1,1,1)] void main(uint3 id:SV_DispatchThreadID){output[id.xy]=input.Load(int3(id.xy,0));}";
    ComPtr<ID3DBlob> code,error,stripped,assembly;
    Check(D3DCompile(source,sizeof(source)-1,nullptr,nullptr,nullptr,"main","cs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error),"stripped shader compile");
    Check(D3DStripShader(code->GetBufferPointer(),code->GetBufferSize(),D3DCOMPILER_STRIP_REFLECTION_DATA,&stripped),"strip shader reflection");
    ComPtr<ID3D12ShaderReflection> reflection;
    const auto status=D3DReflect(stripped->GetBufferPointer(),stripped->GetBufferSize(),IID_PPV_ARGS(&reflection));
    D3D12_SHADER_DESC description{};const auto described=SUCCEEDED(status)?reflection->GetDesc(&description):status;
    Check(D3DDisassemble(stripped->GetBufferPointer(),stripped->GetBufferSize(),0,nullptr,&assembly),"stripped shader disassemble");
    const std::string text(static_cast<const char*>(assembly->GetBufferPointer()),assembly->GetBufferSize());
    std::cout<<"{\"strippedShaderProbe\":true,\"reflectionStatus\":"<<static_cast<unsigned>(status)
        <<",\"descriptionStatus\":"<<static_cast<unsigned>(described)<<",\"boundResources\":"<<description.BoundResources
        <<",\"declarationsInCode\":"<<(text.find("dcl_resource_texture2d")!=std::string::npos && text.find("dcl_uav_typed")!=std::string::npos?"true":"false")<<"}"<<std::endl;
    twinmeleon::d3d12_shader_usage::Usage recovered;
    twinmeleon::d3d12_shader_usage::Reflect(recovered,{stripped->GetBufferPointer(),stripped->GetBufferSize()},D3D12_SHADER_VISIBILITY_ALL);
    if(FAILED(recovered.status) || !recovered.Uses(0,0,D3D12_SHADER_VISIBILITY_ALL,2) || !recovered.Uses(0,0,D3D12_SHADER_VISIBILITY_ALL,3))
        throw std::runtime_error("Stripped shader declarations were not recovered");
    if(recovered.RequiredDescriptors(0,64,0,D3D12_SHADER_VISIBILITY_ALL,2)!=1)
        throw std::runtime_error("Unused declared range tail was required by the shader");
    static constexpr char array_source[]="Texture2D<float4> input[3]:register(t5,space2); RWTexture2D<float4> output:register(u3,space1); [numthreads(1,1,1)] void main(uint3 id:SV_DispatchThreadID){output[id.xy]=input[id.z%3].Load(int3(id.xy,0));}";
    Check(D3DCompile(array_source,sizeof(array_source)-1,nullptr,nullptr,nullptr,"main","cs_5_1",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error),"array shader compile");
    Check(D3DStripShader(code->GetBufferPointer(),code->GetBufferSize(),D3DCOMPILER_STRIP_REFLECTION_DATA,&stripped),"strip array shader reflection");
    twinmeleon::d3d12_shader_usage::Usage array_usage;
    twinmeleon::d3d12_shader_usage::Reflect(array_usage,{stripped->GetBufferPointer(),stripped->GetBufferSize()},D3D12_SHADER_VISIBILITY_ALL);
    if(FAILED(array_usage.status) || !array_usage.Uses(5,2,D3D12_SHADER_VISIBILITY_ALL,2) || !array_usage.Uses(7,2,D3D12_SHADER_VISIBILITY_ALL,2) ||
        array_usage.Uses(8,2,D3D12_SHADER_VISIBILITY_ALL,2) || array_usage.Uses(5,0,D3D12_SHADER_VISIBILITY_ALL,2) || !array_usage.Uses(3,1,D3D12_SHADER_VISIBILITY_ALL,3)) {
        Check(D3DDisassemble(stripped->GetBufferPointer(),stripped->GetBufferSize(),0,nullptr,&assembly),"array shader disassemble");
        std::cerr.write(static_cast<const char*>(assembly->GetBufferPointer()),(std::min)(assembly->GetBufferSize(),size_t(3000)));
        throw std::runtime_error("Stripped shader array register/space declarations differ");
    }
    if(array_usage.RequiredDescriptors(0,64,2,D3D12_SHADER_VISIBILITY_ALL,2)!=8 ||
        array_usage.RequiredDescriptors(5,3,2,D3D12_SHADER_VISIBILITY_ALL,2,4)!=7)
        throw std::runtime_error("Actually required array range was truncated");
    if(recovered.RequiredDescriptors(0,UINT_MAX,0,D3D12_SHADER_VISIBILITY_ALL,2)!=1 ||
        array_usage.RequiredDescriptors(0,UINT_MAX,2,D3D12_SHADER_VISIBILITY_ALL,2)!=8 ||
        array_usage.RequiredDescriptors(0,UINT_MAX,9,D3D12_SHADER_VISIBILITY_ALL,2)!=0)
        throw std::runtime_error("Unbounded root ranges did not retain the shader's actual extent");
    twinmeleon::d3d12_shader_usage::Usage unbounded;
    unbounded.bindings.push_back({3,UINT_MAX,0,D3D12_SHADER_VISIBILITY_PIXEL,2});
    if(unbounded.RequiredDescriptors(0,UINT_MAX,0,D3D12_SHADER_VISIBILITY_PIXEL,2)!=UINT64(UINT_MAX)+1 ||
        unbounded.RequiredDescriptors(0,64,0,D3D12_SHADER_VISIBILITY_PIXEL,2)!=64 ||
        unbounded.RequiredDescriptors(0,64,0,D3D12_SHADER_VISIBILITY_VERTEX,2)!=0)
        throw std::runtime_error("Unbounded shader array was truncated or stage visibility was ignored");
    std::cout<<"{\"strippedShaderRecovery\":true,\"sm50\":true,\"sm51\":true,\"arrayRange\":true,\"registerSpace\":true}"<<std::endl;
}
#include "deferred_command_tape_test.inl"
#include "capture_failure_test.inl"
#include "replay_descriptor_arena_test.inl"
#include "initial_resource_state_test.inl"
#include "operation_statistics_test.inl"
#include "binding_array_routes_test.inl"
#include "resource_state_storage_test.inl"
#include "boundary_diagnostic_demand_test.inl"
#include "writable_range_test.inl"
#include "enhanced_native_copy_test.inl"
#include "existing_render_target_test.inl"
#include "runtime_surface_test.inl"
#include "audience_fg_sharing_test.hpp"
int wmain(int argc,wchar_t** argv){try{
    if(argc==2 && wcscmp(argv[1],L"--feature-scratch")==0){FeatureScratchTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--registered-parameter")==0){RegisteredParameterResourceTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--audience-sharing")==0){AudienceFgSharingTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--runtime-surface")==0){RuntimeSurfaceTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--existing-rtv")==0){ExistingRenderTargetTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--enhanced-native-copy")==0){EnhancedNativeCopyTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--writable-range")==0){WritableRangeTest();return 0;}
    if(argc==3 && wcscmp(argv[1],L"--capture-failure")==0){CaptureFailureTest(argv[2]);return 0;}
    if(argc==2 && wcscmp(argv[1],L"--boundary-diagnostics")==0){BoundaryDiagnosticDemandTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--state-storage")==0){ResourceStateStorageTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--binding-arrays")==0){BindingArrayRoutesTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--depth-typeless")==0){SnapshotInputFailureTest();TypelessDepthSnapshotTest();MipDepthSnapshotTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--operation-statistics")==0){OperationStatisticsTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--initial-state")==0){InitialResourceStateTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--descriptor-arena")==0){ReplayDescriptorArenaTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--deferred-tape")==0){DeferredCommandTapeTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--seed-submission")==0){PendingSeedSubmissionTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--depth-layout")==0){DepthKernelLayoutTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--depth-layout-exclusive")==0){DepthKernelLayoutTest(false);return 0;}
    if(argc==2 && wcscmp(argv[1],L"--partial-copy")==0){PartialSubresourceCopyTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--stripped-shader")==0){StrippedShaderReflectionProbe();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--bound-table")==0){BoundDescriptorTableTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--shader-usage")==0){ShaderUavUsageTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--debug-routing")==0){DebugLayerRoutingTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--resource-lifetime")==0){NativeResourceLifetimeTest();return 0;}
    if(argc==2 && wcscmp(argv[1],L"--segment-release")==0){SegmentReleaseOrderTest();return 0;}
    NativeUiDrawContractTest();
    if(argc==2 && wcscmp(argv[1],L"--callbacks")==0)return CallbackContract();
    if(argc==3 && wcscmp(argv[1],L"--cancel-before-first-input")==0)return CancelBeforeFirstInput(argv[2]);
    return argc==4 && wcscmp(argv[1],L"--child")==0?Child(static_cast<unsigned>(std::stoul(argv[2])),static_cast<unsigned>(std::stoul(argv[3]))):Parent();
}catch(const std::runtime_error& error){if(child_shared){strncpy_s(child_shared->lanes[child_lane].error,error.what(),_TRUNCATE);InterlockedExchange(&child_shared->failed,static_cast<LONG>(child_lane+1));SetEvent(Event(child_shared->producer_pid,L"failed",false));}std::cerr<<error.what()<<'\n';return 2;}}
