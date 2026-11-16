#pragma once
#include "audience_fg_inputs.hpp"
#include "audience_fg_ngx.hpp"
#include "audience_fg_spout.hpp"
#include "audience_fg_atlas.hpp"
#include "host_graphics_identity.hpp"
#include "audience_fg_validation.hpp"
#include "audience_fg_faults.hpp"
#include "source_native_context.hpp"
#include "audience_fg_timing.hpp"
#include <d3d11on12.h>

namespace twmn_audience_fg {
struct FrameBank {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> commands;
    ComPtr<ID3D12CommandAllocator> generation_allocator;
    ComPtr<ID3D12GraphicsCommandList> generation_commands;
    ComPtr<ID3D12GraphicsCommandList> generation_native;
    ComPtr<ID3D12Resource> color,depth,motion;
    std::array<ngx_host::Kernel,3> copies;
    GpuTiming timing;
    std::shared_ptr<Publication> publication=std::make_shared<Publication>();
};
class Pipeline {
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12Fence> ready;
    ComPtr<ID3D11On12Device2> on12;
    Validation validation;
    FaultObservation fault_observation;
    NgxGenerator generator;
    // Each bank is a lease held until both Spout publications complete. Three
    // leases cover GPU recording, publication and the next source frame.
    std::array<FrameBank,publication_count> banks;
    std::unique_ptr<PacedSpout> output;
    UINT64 completed=0;
    std::uint64_t previous_source=0,skipped_busy=0,evaluated=0;
    std::chrono::steady_clock::time_point previous_tick{};
    ULONGLONG last_report=0;
    HANDLE pause_event=nullptr;
    TimingTotals timing;
    unsigned width=0,height=0;
    ComPtr<ID3D12Resource> MakeTexture(DXGI_FORMAT format,bool shared) {
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=width;desc.Height=height;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;
        desc.Format=format;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        if(shared)desc.Flags|=D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        return ngx_host::Texture(device.Get(),desc,shared,D3D12_RESOURCE_STATE_COMMON);
    }
    FrameBank* Acquire() {
        for(auto& bank:banks)if(!bank.publication->busy.load(std::memory_order_acquire) && ready->GetCompletedValue()>=bank.publication->value)return &bank;
        ++skipped_busy;return nullptr;
    }
    void InitializeBank(FrameBank& bank) {
        if(bank.allocator) {
            CheckFg(bank.allocator->Reset(),"Audience FG allocator reset");
            CheckFg(bank.commands->Reset(bank.allocator.Get(),nullptr),"Audience FG commands reset");
            CheckFg(bank.generation_allocator->Reset(),"Audience FG generation allocator reset");
            CheckFg(bank.generation_commands->Reset(bank.generation_allocator.Get(),nullptr),"Audience FG generation commands reset");return;
        }
        Phase("bank_create_begin");
        CheckFg(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&bank.allocator)),"Audience FG allocator");
        CheckFg(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,bank.allocator.Get(),nullptr,IID_PPV_ARGS(&bank.commands)),"Audience FG commands");
        CheckFg(ngx_source_context::CreateRecording(device.Get(),D3D12_COMMAND_LIST_TYPE_DIRECT,
            bank.generation_allocator,bank.generation_commands,bank.generation_native),"Audience FG generation command objects");
        bank.color=MakeTexture(DXGI_FORMAT_R8G8B8A8_UNORM,false);bank.depth=MakeTexture(DXGI_FORMAT_R32_FLOAT,false);
        bank.motion=MakeTexture(DXGI_FORMAT_R16G16_FLOAT,false);
        bank.copies[0].Init(device.Get(),ngx_host::color_copy_shader);
        bank.copies[1].Init(device.Get(),depth_atlas);bank.copies[2].Init(device.Get(),motion_atlas);
        for(unsigned i=0;i<2;++i) {
            bank.publication->textures[i]=MakeTexture(DXGI_FORMAT_R8G8B8A8_UNORM,true);
            CheckFg(device->CreateSharedHandle(bank.publication->textures[i].Get(),nullptr,GENERIC_ALL,nullptr,&bank.publication->handles[i]),"Audience FG output sharing");
        }
        bank.publication->ready=ready;
        Phase("bank_create_complete");
    }
public:
    Pipeline(ID3D12Device* gpu,ID3D12CommandQueue* source,ID3D11Device* compositor,unsigned w,unsigned h):device(gpu),queue(source),validation(gpu),width(w),height(h) {
        CheckFg(compositor->QueryInterface(IID_PPV_ARGS(&on12)),"Audience FG compositor unwrap interface");
        CheckFg(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&ready)),"Audience FG ready fence");
        output=std::make_unique<PacedSpout>(device.Get());
        pause_event=CreateEventW(nullptr,TRUE,FALSE,(L"Local\\Twinmeleon.AudienceFG.Pause."+std::to_wstring(GetCurrentProcessId())).c_str());
        if(!pause_event)throw GenerationFailure("Audience FG pause event failed");
    }
    ~Pipeline() {
        output.reset();
        if(ready && queue) {
            const auto marker=++completed;
            const auto signalled=queue->Signal(ready.Get(),marker);
            HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
            if(event){
                if(SUCCEEDED(signalled) && SUCCEEDED(ready->SetEventOnCompletion(marker,event)))WaitForSingleObject(event,INFINITE);
                CloseHandle(event);
            }
            if(generator.input_event)SetEvent(generator.input_event);
        }
        generator.Shutdown();
        if(pause_event)CloseHandle(pause_event);
    }
    bool SameShape(unsigned w,unsigned h,ID3D12CommandQueue* source)const{return width==w&&height==h&&queue.Get()==source;}
    bool Generate(const InputFrame& input,ID3D11DeviceContext* context,ID3D11Texture2D* composite) {
        const CallObservation observe_faults;
        const bool paused=WaitForSingleObject(pause_event,0)==WAIT_OBJECT_0;
        const auto now=GetTickCount64();
        if(!last_report || now-last_report>=10000) {
            last_report=now;
            if(report)report("audience_fg_summary",",\"source\":"+std::to_string(input.source)+",\"evaluated\":"+std::to_string(evaluated)+
                ",\"paused\":"+(paused?"true":"false")+",\"width\":"+std::to_string(width)+",\"height\":"+std::to_string(height)+
                ",\"generated_published\":"+std::to_string(output->generated.load())+",\"real_published\":"+std::to_string(output->real.load())+
                ",\"busy_skips\":"+std::to_string(skipped_busy)+",\"pacing_preemptions\":"+std::to_string(output->pacing_preemptions.load())+
                timing.Fields()+",\"stream\":\"Twinmeleon.AudienceFG\"");
            timing={};
        }
        if(paused){previous_tick={};return false;}
        output->Check();if(previous_source==input.source)return false;
        auto* bank=Acquire();if(!bank)return false;bank->timing.Read(timing);
        const auto cpu_begin=std::chrono::steady_clock::now();InitializeBank(*bank);
        auto* list=bank->commands.Get();
        bank->timing.Stamp(device.Get(),queue.Get(),list,0);
        ComPtr<ID3D12Resource> source;
        CheckFg(on12->UnwrapUnderlyingResource(composite,queue.Get(),IID_PPV_ARGS(&source)),"Audience FG composite unwrap");
        context->Flush();
        // Only this owner changes the checked-out composite; Return supplies
        // the exact fence that restores COMMON before D3D11 uses it again.
        bool returned=false;
        struct Return {
            ID3D11On12Device2* owner;ID3D11Resource* resource;bool& returned;
            ~Return(){if(!returned)owner->ReturnUnderlyingResource(resource,0,nullptr,nullptr);}
        } guard{on12.Get(),composite,returned};
        CheckFg(queue->Wait(input.ready.Get(),input.ready_value),"Audience FG input ready wait");
        const std::array<ID3D12Resource*,3> inputs={source.Get(),input.depth.Get(),input.motion.Get()};
        const std::array<ID3D12Resource*,3> targets={bank->color.Get(),bank->depth.Get(),bank->motion.Get()};
        for(unsigned i=0;i<3;++i) {
            const auto desc=inputs[i]->GetDesc();
            const D3D12_RESOURCE_BARRIER before[]={ngx_host::Transition(inputs[i],D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                ngx_host::Transition(targets[i],D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS)};
            list->ResourceBarrier(2,before);
            bank->copies[i].Draw(device.Get(),list,inputs[i],desc.Format,targets[i],static_cast<unsigned>(desc.Width),desc.Height,width,height);
            const D3D12_RESOURCE_BARRIER after[]={ngx_host::Transition(inputs[i],D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON),
                ngx_host::Transition(targets[i],D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)};
            list->ResourceBarrier(2,after);
        }
        bank->timing.Stamp(device.Get(),queue.Get(),list,1);
        CheckFg(list->Close(),"Audience FG input command close");
        ID3D12CommandList* preparation[]={list};queue->ExecuteCommandLists(1,preparation);
        const auto copied=++completed;CheckFg(queue->Signal(ready.Get(),copied),"Audience FG input copy signal");
        ID3D12Fence* fences[]={ready.Get()};UINT64 values[]={copied};
        CheckFg(on12->ReturnUnderlyingResource(composite,1,values,fences),"Audience FG composite return");returned=true;
        if(!previous_source)Phase("input_copy_submitted");
        list=bank->generation_commands.Get();
        bank->timing.Stamp(device.Get(),queue.Get(),list,2);
        for(auto& texture:bank->publication->textures) {
            const auto barrier=ngx_host::Transition(texture.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);list->ResourceBarrier(1,&barrier);
        }
        {
            const twinmeleon::downstream_replay::native_evaluation_scope own_generation;
            if(!generator.feature){Phase("feature_create_begin");ngx_host::ReportGraphicsIdentity(list,"audience_fg_create");generator.Initialize(native_api,list,width,height);Phase("feature_create_complete");}
            if(!previous_source)Phase("first_evaluate_begin");
            generator.Evaluate(list,input.application_queue.Get(),bank->generation_allocator.Get(),input,bank->color.Get(),bank->depth.Get(),bank->motion.Get(),
                bank->publication->textures[0].Get(),bank->publication->textures[1].Get());
        }
        for(auto& texture:bank->publication->textures) {
            const auto barrier=ngx_host::Transition(texture.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON);list->ResourceBarrier(1,&barrier);
        }
        for(auto* target:targets) {
            const auto barrier=ngx_host::Transition(target,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON);list->ResourceBarrier(1,&barrier);
        }
        bank->timing.Stamp(device.Get(),queue.Get(),list,3);
        CheckFg(list->Close(),"Audience FG command close");
        ID3D12CommandList* submit[]={bank->generation_native.Get()};queue->ExecuteCommandLists(1,submit);
        const auto signal=++completed;CheckFg(queue->Signal(ready.Get(),signal),"Audience FG completion signal");
        CheckFg(ready->SetEventOnCompletion(signal,generator.input_event),"Audience FG runtime input signal");
        const auto time=std::chrono::steady_clock::now();auto& publication=*bank->publication;
        publication.value=signal;publication.source=input.source;
        publication.frame_ms=previous_tick.time_since_epoch().count()?std::chrono::duration<double,std::milli>(time-previous_tick).count():0;
        previous_tick=time;previous_source=input.source;output->Submit(bank->publication);++evaluated;
        if(TimingRequested()){timing.cpu_ms+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-cpu_begin).count();++timing.cpu_frames;}
        return true;
    }
};
inline std::unique_ptr<Pipeline> pipeline;
inline bool generation_failed=false;
inline void ResetPipeline(){pipeline.reset();}
}
