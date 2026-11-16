#define NOMINMAX
#include "../src/discovery/d3d12_downstream_replay.hpp"
#include "../tools/dual-nr/ngx-probe/pixel_pair_diagnostic.hpp"
#include "../src/discovery/d3d12_replay_resource_parts.hpp"
#include "../src/discovery/d3d12_replay_immediate_writes.hpp"
#include "../tools/dual-nr/ngx-probe/audience_fg_atlas.hpp"
#include <d3d12sdklayers.h>
#include <iostream>
#include <set>
#include <type_traits>
using namespace ngx_host;
namespace replay=twinmeleon::downstream_replay;
namespace image_contract {
using Microsoft::WRL::ComPtr;
using replay::image_surface;
namespace d3d12_replay_writes=twinmeleon::d3d12_replay_writes;
namespace d3d12_replay_resource_parts=twinmeleon::d3d12_replay_resource_parts;
#include "../src/discovery/d3d12_downstream_image.inl"
}
static_assert(!std::is_assignable_v<decltype(std::declval<replay::image_surface&>().resource()),ComPtr<ID3D12Resource>>);
static_assert(!std::is_assignable_v<decltype(std::declval<replay::image_surface&>().state()),D3D12_RESOURCE_STATES>);
ID3D12Resource* native_surface=nullptr;
ID3D12Resource* seed_surface=nullptr;
D3D12_RESOURCE_STATES submitted_state=D3D12_RESOURCE_STATE_COMMON;
D3D12_RESOURCE_STATES seed_state=D3D12_RESOURCE_STATE_COMMON;
struct Gpu {
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12DescriptorHeap> heap;
    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    UINT64 serial=0;
    Gpu() {
        Check(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&device)),"test device");
        D3D12_COMMAND_QUEUE_DESC desc{};
        Check(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue)),"test queue");
        Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"test allocator");
        Check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"test list");
        Check(list->Close(),"initial close");
        Check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"test fence");
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=1;
        Check(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap)),"test RTV heap");
    }
    ~Gpu(){CloseHandle(event);}
    void begin(){Check(allocator->Reset(),"test allocator reset");Check(list->Reset(allocator.Get(),nullptr),"test list reset");}
    void submit(bool wait=true) {
        Check(list->Close(),"test close");ID3D12CommandList* lists[]={list.Get()};queue->ExecuteCommandLists(1,lists);
        replay::submitted(queue.Get(),1,lists);
        Check(queue->Signal(fence.Get(),++serial),"test signal");if(wait)WaitFence(fence.Get(),serial,event,GetTickCount64()+15000);
    }
    ComPtr<ID3D12Resource> texture(float red,float green,float blue) {
        D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=d.Height=8;
        d.DepthOrArraySize=d.MipLevels=1;d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.SampleDesc.Count=1;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        auto image=Texture(device.Get(),d,false,D3D12_RESOURCE_STATE_COMMON);replay::created(image.Get(),D3D12_RESOURCE_STATE_COMMON);
        device->CreateRenderTargetView(image.Get(),nullptr,heap->GetCPUDescriptorHandleForHeapStart());
        begin();auto b=Transition(image.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_RENDER_TARGET);list->ResourceBarrier(1,&b);
        const float color[]={red,green,blue,1};list->ClearRenderTargetView(heap->GetCPUDescriptorHandleForHeapStart(),color,0,nullptr);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);submit();return image;
    }
    void verify(ID3D12Resource* image,D3D12_RESOURCE_STATES state,unsigned red,unsigned green,unsigned blue,bool tail=false,bool white_left=false) {
        begin();ngx_pixels::Readback read;read.Record(device.Get(),list.Get(),image,state);submit();
        const auto bytes=read.Read();for(size_t i=0;i<bytes.size();i+=4) {
            const bool cleared=tail && (i/4)%8>=4;
            const bool white=white_left && (i/4)%8<4;
            if(bytes[i]!=(white?255:cleared?0:red) || bytes[i+1]!=(white?255:cleared?0:green) || bytes[i+2]!=(white?255:cleared?255:blue) || bytes[i+3]!=255)
                throw std::runtime_error("Private or borrowed native pixels differ from the current source");
        }
    }
    void validate(unsigned source) {
        ComPtr<ID3D12InfoQueue> info;Check(device.As(&info),"test info queue");
        unsigned errors=0;
        for(UINT64 i=0;i<info->GetNumStoredMessages();++i) {
            SIZE_T size=0;Check(info->GetMessage(i,nullptr,&size),"test message size");std::vector<BYTE> bytes(size);
            auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());Check(info->GetMessage(i,message,&size),"test message");
            if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) {
                ++errors;std::cerr<<"source="<<source<<" "<<message->pDescription<<'\n';
            }
        }
        info->ClearStoredMessages();
        if(errors)throw std::runtime_error("GPU validation errors="+std::to_string(errors));
    }
};
int main(){try {
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"test debug layer");debug->EnableDebugLayer();
    Gpu gpu;
    auto original=gpu.texture(1,0,0),host=gpu.texture(0,1,0),scene=gpu.texture(1,0,0);
    {
        image_contract::Image image;image.adopt_owned(scene,D3D12_RESOURCE_STATE_COPY_DEST);
        image.set_part(0,D3D12_RESOURCE_STATE_COMMON);
        if(image.publish().state()!=D3D12_RESOURCE_STATE_COMMON || image.base_state()!=D3D12_RESOURCE_STATE_COPY_DEST)
            throw std::runtime_error("Publication ignored the actual subresource state");
        image.borrow_native(original,100,1);bool rejected=false;
        try{(void)image.writable();}catch(const std::runtime_error&){rejected=true;}
        if(!rejected || image.read()!=original.Get())throw std::runtime_error("Borrowed image permitted a direct write");
        image.release_borrow();
        if(image.writable()!=scene.Get() || image.current_state(0)!=D3D12_RESOURCE_STATE_COMMON)
            throw std::runtime_error("Writable reuse lost its actual state");
    }
    std::cout<<"Image contract: borrowed write rejected; current subresource publication and writable reuse passed\n";
    native_surface=scene.Get();seed_surface=original.Get();
    replay::submitted_state_resolver=[](ID3D12Resource* image,UINT,D3D12_RESOURCE_STATES* state) {
        if(image==native_surface){*state=submitted_state;return true;}
        if(image==seed_surface){*state=seed_state;return true;}
        return false;
    };
    replay::configure(true);replay::defer_present_finish=true;
    std::array<ID3D12Resource*,2> reused_scene{};
    for(unsigned source=1;source<=10;++source) {
        replay::defer_present_finish=source!=5;
        const unsigned early=source==1 || source==4 || source==5?2u:0u;
        const unsigned early_mask=source==5?3u:early;
        const unsigned late=source==3?1u:source>=6 && source!=9?2u:0u;
        const bool native_fx=source==6 || source==7;
        gpu.begin();const auto state=D3D12_RESOURCE_STATE_COMMON;
        replay::seed(gpu.list.Get(),original.Get(),source,&state);replay::activate_source(source);
        replay::select_seed_branches(source,early);replay::resolve_seed(gpu.list.Get(),original.Get(),source,state);
        if(early)replay::host_seed(gpu.list.Get(),original.Get(),host.Get(),source,1,1,0);
        if(replay::execution_active()!=(early!=0))throw std::runtime_error("Early work used previous-source demand");
        auto from=Transition(original.Get(),state,D3D12_RESOURCE_STATE_COPY_SOURCE);
        auto to=Transition(scene.Get(),state,D3D12_RESOURCE_STATE_COPY_DEST);
        seed_state=D3D12_RESOURCE_STATE_COPY_SOURCE;submitted_state=D3D12_RESOURCE_STATE_COPY_DEST;
        gpu.list->ResourceBarrier(1,&from);replay::barriers(gpu.list.Get(),1,&from);
        gpu.list->ResourceBarrier(1,&to);replay::barriers(gpu.list.Get(),1,&to);
        replay::before_copy(gpu.list.Get(),scene.Get(),original.Get());
        gpu.list->CopyResource(scene.Get(),original.Get());replay::copy_resource(gpu.list.Get(),scene.Get(),original.Get());
        std::swap(from.Transition.StateBefore,from.Transition.StateAfter);std::swap(to.Transition.StateBefore,to.Transition.StateAfter);
        seed_state=state;submitted_state=state;
        gpu.list->ResourceBarrier(1,&from);replay::barriers(gpu.list.Get(),1,&from);
        gpu.list->ResourceBarrier(1,&to);replay::barriers(gpu.list.Get(),1,&to);
        const auto rtv=gpu.heap->GetCPUDescriptorHandleForHeapStart();
        gpu.device->CreateRenderTargetView(scene.Get(),nullptr,rtv);
        D3D12_RENDER_TARGET_VIEW_DESC desc{};desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
        replay::view(gpu.device.Get(),rtv,4,scene.Get(),nullptr,&desc);
        auto barrier=Transition(scene.Get(),state,D3D12_RESOURCE_STATE_RENDER_TARGET);
        gpu.list->ResourceBarrier(1,&barrier);submitted_state=D3D12_RESOURCE_STATE_RENDER_TARGET;replay::barriers(gpu.list.Get(),1,&barrier);
        const float blue[]={0,0,1,1};const D3D12_RECT rect{4,0,8,8};
        gpu.list->ClearRenderTargetView(rtv,blue,1,&rect);replay::clear_target(gpu.list.Get(),rtv,blue,1,&rect);
        std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
        gpu.list->ResourceBarrier(1,&barrier);submitted_state=state;replay::barriers(gpu.list.Get(),1,&barrier);
        replay::boundary_frame boundary;std::string error;
        if(!replay::scene_boundary(gpu.queue.Get(),scene.Get(),boundary,error))throw std::runtime_error(error);
        if(boundary.replay_mask!=early_mask)throw std::runtime_error("Wrong early branch set");
        if(boundary.replay_mask!=3 && !replay::snapshot_scene(gpu.list.Get(),scene.Get(),state,boundary,error))throw std::runtime_error(error);
        if(!early && boundary.surfaces[0].resource()!=boundary.surfaces[1].resource())throw std::runtime_error("Native sides did not share one snapshot");
        if(native_fx) { // Player composition precedes a real native FX pass.
            auto read=Transition(host.Get(),state,D3D12_RESOURCE_STATE_COPY_SOURCE);
            auto write=Transition(scene.Get(),state,D3D12_RESOURCE_STATE_COPY_DEST);
            gpu.list->ResourceBarrier(1,&read);gpu.list->ResourceBarrier(1,&write);gpu.list->CopyResource(scene.Get(),host.Get());
            std::swap(read.Transition.StateBefore,read.Transition.StateAfter);std::swap(write.Transition.StateBefore,write.Transition.StateAfter);
            gpu.list->ResourceBarrier(1,&read);gpu.list->ResourceBarrier(1,&write);
        }
        std::array<ID3D12Resource*,2> outputs{};if(late)outputs[(late&2)?1:0]=host.Get();
        if(!replay::return_scene(gpu.list.Get(),scene.Get(),boundary,outputs,late,error,native_fx))throw std::runtime_error(error);
        if(replay::execution_active()!=((early|late)!=0))throw std::runtime_error("Late work was not activated at its own boundary");
        if(native_fx) {
            auto b=Transition(scene.Get(),state,D3D12_RESOURCE_STATE_RENDER_TARGET);gpu.list->ResourceBarrier(1,&b);
            submitted_state=D3D12_RESOURCE_STATE_RENDER_TARGET;replay::barriers(gpu.list.Get(),1,&b);
            const float white[]={1,1,1,1};const D3D12_RECT left{0,0,4,8};
            gpu.list->ClearRenderTargetView(rtv,white,1,&left);replay::clear_target(gpu.list.Get(),rtv,white,1,&left);
            std::swap(b.Transition.StateBefore,b.Transition.StateAfter);gpu.list->ResourceBarrier(1,&b);
            submitted_state=state;replay::barriers(gpu.list.Get(),1,&b);
        }
        gpu.submit(source!=1);gpu.validate(source);
        auto final_queue=gpu.queue;
        if(source==1) {
            D3D12_COMMAND_QUEUE_DESC descriptor{};ComPtr<ID3D12CommandQueue> presentation_queue;
            Check(gpu.device->CreateCommandQueue(&descriptor,IID_PPV_ARGS(&presentation_queue)),"presentation-only queue");
            ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> commands;
            Check(gpu.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"presentation allocator");
            Check(gpu.device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&commands)),"presentation list");
            {
                const replay::command_replay_scope private_commands;
                auto transition=Transition(scene.Get(),state,D3D12_RESOURCE_STATE_COPY_SOURCE);
                commands->ResourceBarrier(1,&transition);replay::barriers(commands.Get(),1,&transition);
                std::swap(transition.Transition.StateBefore,transition.Transition.StateAfter);
                commands->ResourceBarrier(1,&transition);replay::barriers(commands.Get(),1,&transition);
            }
            Check(commands->Close(),"presentation close");ID3D12CommandList* presented[]={commands.Get()};
            {
                const replay::native_presentation_scope present;
                {const replay::native_presentation_scope forwarding;if(replay::native_presentation_depth!=2)throw std::runtime_error("Forwarded Present scope was lost");}
                replay::submitted(presentation_queue.Get(),1,presented);
                presentation_queue->ExecuteCommandLists(1,presented);
                Check(presentation_queue->Signal(gpu.fence.Get(),++gpu.serial),"presentation completion");
                WaitFence(gpu.fence.Get(),gpu.serial,gpu.event,GetTickCount64()+15000);
                replay::boundary_frame delivered;if(!replay::scene_boundary(presentation_queue.Get(),scene.Get(),delivered,error))throw std::runtime_error(error);
            }
            if(replay::native_presentation_depth)throw std::runtime_error("Present scope leaked into subsequent game work");
            final_queue=presentation_queue;
        }
        if(source==4 || source==5) {
            D3D12_COMMAND_QUEUE_DESC descriptor{};ComPtr<ID3D12CommandQueue> consumer;
            Check(gpu.device->CreateCommandQueue(&descriptor,IID_PPV_ARGS(&consumer)),"asynchronous presentation consumer");
            if(source==4) {
                replay::boundary_frame delivered;
                if(!replay::scene_boundary(consumer.Get(),scene.Get(),delivered,error))throw std::runtime_error(error);
            }
            final_queue=consumer;
        }
        replay::finish(final_queue.Get(),scene.Get());
        const unsigned expected_mask=native_fx?3u:early_mask|late;
        replay::final_frame frame;if(!replay::latest(frame) || frame.source!=source || frame.replayed_mask!=expected_mask)
            throw std::runtime_error("Final frame lost its source or actual replay mask");
        std::cout<<"source="<<source<<" early="<<early<<" late="<<late<<" verifying pixels\n"<<std::flush;
        gpu.verify(frame.surfaces[0].resource().Get(),frame.surfaces[0].state(),(late&1)?0:255,(late&1)?255:0,0,!(late&1),native_fx);
        gpu.verify(frame.surfaces[1].resource().Get(),frame.surfaces[1].state(),early || (late&2)?0:255,early || (late&2)?255:0,0,!(late&2),native_fx);
        gpu.verify(scene.Get(),state,native_fx?0:255,native_fx?255:0,0,!native_fx,native_fx);gpu.verify(original.Get(),state,255,0,0);
        if(source==6)for(unsigned side=0;side<2;++side)reused_scene[side]=frame.surfaces[side].resource().Get();
        if(source==7 && frame.surfaces[0].resource().Get()!=reused_scene[0])throw std::runtime_error("Native FX target was allocated again");
        if(source>=7 && source!=9 && frame.surfaces[1].resource().Get()!=reused_scene[1])throw std::runtime_error("Late target was allocated again");
        gpu.validate(source);
    }
    {
        const auto state=D3D12_RESOURCE_STATE_COMMON;
        replay::defer_present_finish=false;native_surface=seed_surface=original.Get();submitted_state=seed_state=state;
        auto private_use=[&] {
            const replay::command_replay_scope private_commands;
            auto transition=Transition(original.Get(),state,D3D12_RESOURCE_STATE_COPY_SOURCE);
            gpu.list->ResourceBarrier(1,&transition);replay::barriers(gpu.list.Get(),1,&transition);
            std::swap(transition.Transition.StateBefore,transition.Transition.StateAfter);
            gpu.list->ResourceBarrier(1,&transition);replay::barriers(gpu.list.Get(),1,&transition);
        };
        gpu.begin();replay::seed(gpu.list.Get(),original.Get(),11,&state);replay::activate_source(11);
        replay::select_seed_branches(11,2);replay::resolve_seed(gpu.list.Get(),original.Get(),11,state);
        replay::host_seed(gpu.list.Get(),original.Get(),host.Get(),11,1,1,0);private_use();gpu.submit();
        replay::presentation_boundary_changed();
        replay::final_frame stale;
        if(replay::latest(stale) || replay::execution_active())throw std::runtime_error("Presentation owner change retained the old in-flight frame");
        D3D12_COMMAND_QUEUE_DESC descriptor{};ComPtr<ID3D12CommandQueue> next_queue;
        Check(gpu.device->CreateCommandQueue(&descriptor,IID_PPV_ARGS(&next_queue)),"new presentation owner queue");
        gpu.queue=next_queue;gpu.begin();
        replay::seed(gpu.list.Get(),original.Get(),12,&state);replay::activate_source(12);
        replay::select_seed_branches(12,2);replay::resolve_seed(gpu.list.Get(),original.Get(),12,state);
        replay::host_seed(gpu.list.Get(),original.Get(),host.Get(),12,1,1,0);private_use();gpu.submit();
        replay::finish(gpu.queue.Get(),original.Get(),replay::final_boundary::application_present);
        replay::final_frame frame;
        if(!replay::latest(frame) || frame.source!=12){
            replay::boundary_frame boundary;std::string error;replay::scene_boundary(gpu.queue.Get(),original.Get(),boundary,error);
            throw std::runtime_error("New presentation owner failed to publish its source: "+error+"; "+boundary.unavailable);
        }
        gpu.verify(frame.surfaces[0].resource().Get(),frame.surfaces[0].state(),255,0,0);
        gpu.verify(frame.surfaces[1].resource().Get(),frame.surfaces[1].state(),0,255,0);
        replay::presentation_boundary_changed();
        if(replay::latest(stale))throw std::runtime_error("Presentation owner change retained a previous published frame");
        gpu.validate(12);
        gpu.begin();
        replay::seed(gpu.list.Get(),original.Get(),14,&state);replay::activate_source(14);
        replay::select_seed_branches(14,2);replay::resolve_seed(gpu.list.Get(),original.Get(),14,state);
        replay::host_seed(gpu.list.Get(),original.Get(),host.Get(),14,1,1,0);private_use();gpu.submit();
        replay::seed(gpu.list.Get(),original.Get(),15,&state);
        replay::session_boundary_changed();replay::activate_source(15);
        if(replay::latest(stale) || replay::execution_active() || replay::seed_pending(15))
            throw std::runtime_error("Session retirement retained an active or pending private source");
        ComPtr<ID3D12CommandQueue> resumed_queue;
        Check(gpu.device->CreateCommandQueue(&descriptor,IID_PPV_ARGS(&resumed_queue)),"resumed session queue");
        ID3D12CommandList* old_lists[]={gpu.list.Get()};replay::submitted(resumed_queue.Get(),1,old_lists);
        replay::boundary_frame unavailable;std::string cancelled_error;
        if(replay::scene_boundary(resumed_queue.Get(),original.Get(),unavailable,cancelled_error) || !cancelled_error.empty())
            throw std::runtime_error("Cancelled private work poisoned the resumed session: "+cancelled_error);
        gpu.queue=resumed_queue;gpu.begin();
        replay::seed(gpu.list.Get(),original.Get(),16,&state);replay::activate_source(16);
        replay::select_seed_branches(16,2);replay::resolve_seed(gpu.list.Get(),original.Get(),16,state);
        replay::host_seed(gpu.list.Get(),original.Get(),host.Get(),16,1,1,0);private_use();gpu.submit();
        replay::finish(gpu.queue.Get(),original.Get(),replay::final_boundary::application_present);
        if(!replay::latest(frame) || frame.source!=16)throw std::runtime_error("New session did not resume private output");
        gpu.verify(frame.surfaces[0].resource().Get(),frame.surfaces[0].state(),255,0,0);
        gpu.verify(frame.surfaces[1].resource().Get(),frame.surfaces[1].state(),0,255,0);gpu.validate(16);
    }
    {
        gpu.begin();const auto state=D3D12_RESOURCE_STATE_COMMON;
        replay::seed(gpu.list.Get(),original.Get(),13,&state);replay::activate_source(13);
        replay::select_seed_branches(13,2);replay::resolve_seed(gpu.list.Get(),original.Get(),13,state);
        replay::host_seed(gpu.list.Get(),original.Get(),host.Get(),13,1,1,0);
        {
            const replay::command_replay_scope private_commands;
            auto transition=Transition(original.Get(),state,D3D12_RESOURCE_STATE_COPY_SOURCE);
            gpu.list->ResourceBarrier(1,&transition);replay::barriers(gpu.list.Get(),1,&transition);
            std::swap(transition.Transition.StateBefore,transition.Transition.StateAfter);
            gpu.list->ResourceBarrier(1,&transition);replay::barriers(gpu.list.Get(),1,&transition);
        }
        gpu.submit();
        D3D12_COMMAND_QUEUE_DESC descriptor{};ComPtr<ID3D12CommandQueue> unrelated_queue;
        Check(gpu.device->CreateCommandQueue(&descriptor,IID_PPV_ARGS(&unrelated_queue)),"unobserved game queue");
        ID3D12CommandList* unsubmitted[]={gpu.list.Get()};replay::submitted(unrelated_queue.Get(),1,unsubmitted);
        replay::boundary_frame frame;std::string error;
        if(replay::scene_boundary(gpu.queue.Get(),original.Get(),frame,error) || error.find("synchronization graph")==error.npos)
            throw std::runtime_error("Unexpected outside-Present result: "+error+"; active="+std::to_string(replay::execution_active())+
                "; depth="+std::to_string(replay::native_presentation_depth));
    }
    replay::configure(false);replay::retire_device(gpu.device.Get());replay::submitted_state_resolver=nullptr;
    for(unsigned kind=0;kind<2;++kind) {
        D3D12_RESOURCE_DESC input{};input.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;input.Width=2;input.Height=1;
        input.DepthOrArraySize=input.MipLevels=1;input.SampleDesc.Count=1;input.Format=kind?DXGI_FORMAT_R32G32_FLOAT:DXGI_FORMAT_R32_FLOAT;
        auto source=Texture(gpu.device.Get(),input,false,D3D12_RESOURCE_STATE_COPY_DEST);
        auto output=input;output.Width=4;output.Format=kind?DXGI_FORMAT_R16G16_FLOAT:DXGI_FORMAT_R32_FLOAT;output.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        auto target=Texture(gpu.device.Get(),output,false,D3D12_RESOURCE_STATE_COMMON);
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT rows=0;UINT64 row_bytes=0,total=0;
        gpu.device->GetCopyableFootprints(&input,0,1,0,&footprint,&rows,&row_bytes,&total);
        D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=total;
        buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;ComPtr<ID3D12Resource> upload;
        Check(gpu.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload)),"atlas upload");
        void* mapped=nullptr;Check(upload->Map(0,nullptr,&mapped),"atlas map");
        const float depth_values[]={0.25f,0.75f};const float motion_values[]={1,2,3,4};
        std::memcpy(mapped,kind?motion_values:depth_values,static_cast<size_t>(row_bytes));upload->Unmap(0,nullptr);
        Kernel kernel;kernel.Init(gpu.device.Get(),kind?twmn_audience_fg::motion_atlas:twmn_audience_fg::depth_atlas);
        gpu.begin();D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=upload.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;from.PlacedFootprint=footprint;
        to.pResource=source.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;gpu.list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        const D3D12_RESOURCE_BARRIER barriers[]={Transition(source.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),Transition(target.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS)};
        gpu.list->ResourceBarrier(2,barriers);kernel.Draw(gpu.device.Get(),gpu.list.Get(),source.Get(),input.Format,target.Get(),2,1,4,1);
        ngx_pixels::Readback read;read.Record(gpu.device.Get(),gpu.list.Get(),target.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS);gpu.submit();const auto bytes=read.Read();
        const float expected_depth[]={0.25f,0.75f,0.25f,0.75f};
        const std::uint16_t expected_motion[]={0x3c00,0x4000,0x4200,0x4400,0x3c00,0x4000,0x4200,0x4400};
        const void* expected=kind?static_cast<const void*>(expected_motion):static_cast<const void*>(expected_depth);
        if(bytes.size()!=16 || std::memcmp(bytes.data(),expected,16)!=0)throw std::runtime_error("Full SBS auxiliary atlas differs at a view boundary");
        gpu.validate(20+kind);
    }
    gpu.validate(0);
    std::cout<<"GPU current-source demand / legacy / native FX tail: pixels and native isolation passed\n";
    return 0;
}catch(const std::runtime_error& error){std::cerr<<error.what()<<'\n';return 1;}}
