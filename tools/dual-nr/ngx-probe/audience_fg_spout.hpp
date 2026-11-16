#pragma once
#include "audience_fg_ngx.hpp"
#include "../../../src/outputs/spout/d3d11_spout_sender.hpp"
#include <d3d11_4.h>
#include <dxgi1_4.h>
#include <chrono>
#include <condition_variable>
#include <thread>

namespace twmn_audience_fg {
inline constexpr unsigned publication_count=3;
struct Publication {
    std::array<ComPtr<ID3D12Resource>,2> textures;
    std::array<HANDLE,2> handles{};
    std::array<ComPtr<ID3D11Texture2D>,2> opened;
    ComPtr<ID3D12Fence> ready;
    UINT64 value=0;
    std::uint64_t source=0;
    double frame_ms=0;
    std::atomic<bool> busy{false};
    ~Publication(){for(auto handle:handles)if(handle)CloseHandle(handle);}
};
// The prototype has a separate stream so its real/generated output can be
// compared with unchanged Twinmeleon.Composite before product integration.
class PacedSpout {
    std::mutex mutex;
    std::condition_variable changed;
    std::array<std::shared_ptr<Publication>,publication_count> pending;
    unsigned pending_head=0,pending_size=0;
    std::thread worker;
    bool stopping=false;
    std::string failure;
    ComPtr<ID3D12Device> source_device;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    twinmeleon::d3d11_spout_sender sender;
    void Run() {
        try {
            ComPtr<IDXGIFactory4> factory;ComPtr<IDXGIAdapter> adapter;
            CheckFg(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"Audience FG sender factory");
            CheckFg(factory->EnumAdapterByLuid(source_device->GetAdapterLuid(),IID_PPV_ARGS(&adapter)),"Audience FG sender adapter");
            CheckFg(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context),"Audience FG sender device");
            if(!sender.initialize(device.Get(),"Twinmeleon.AudienceFG",true))throw GenerationFailure("Audience FG Spout initialization failed");
            ComPtr<ID3D11Device1> modern;CheckFg(device.As(&modern),"Audience FG sender shared resources");
            ComPtr<ID3D11Device5> device5;ComPtr<ID3D11DeviceContext4> sync;
            CheckFg(device.As(&device5),"Audience FG sender fence device");CheckFg(context.As(&sync),"Audience FG sender fence context");
            ComPtr<ID3D11Fence> consumed;CheckFg(device5->CreateFence(0,D3D11_FENCE_FLAG_NONE,IID_PPV_ARGS(&consumed)),"Audience FG sender consumption fence");
            UINT64 consumed_value=0;
            HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
            if(!event)throw GenerationFailure("Audience FG sender event win32="+std::to_string(GetLastError()));
            struct Close {HANDLE value;~Close(){CloseHandle(value);}} close{event};
            const auto capture_name=L"Local\\Twinmeleon.AudienceFG.Capture."+std::to_wstring(GetCurrentProcessId());
            HANDLE capture_event=CreateEventW(nullptr,FALSE,FALSE,capture_name.c_str());
            if(!capture_event)throw GenerationFailure("Audience FG pair capture event failed");
            Close close_capture{capture_event};
            twinmeleon::d3d11_spout_sender capture_generated,capture_real;
            for(;;) {
                std::shared_ptr<Publication> frame;
                {std::unique_lock lock(mutex);changed.wait(lock,[&]{return stopping||pending_size;});
                    if(stopping&&!pending_size)break;frame=std::move(pending[pending_head]);pending_head=(pending_head+1)%pending.size();--pending_size;}
                CheckFg(frame->ready->SetEventOnCompletion(frame->value,event),"Audience FG publication fence");
                const auto wait=WaitForSingleObject(event,INFINITE);
                if(wait!=WAIT_OBJECT_0 || frame->ready->GetCompletedValue()==UINT64_MAX)
                    throw GenerationFailure("Audience FG publication GPU wait failed="+std::to_string(wait));
                for(unsigned i=0;i<2;++i)if(!frame->opened[i])
                    CheckFg(modern->OpenSharedResource1(frame->handles[i],IID_PPV_ARGS(&frame->opened[i])),"Audience FG publication texture");
                // Explicit finite diagnostic: freeze both outputs of one model
                // evaluation for the existing external Spout pixel probe.
                if(WaitForSingleObject(capture_event,0)==WAIT_OBJECT_0) {
                    if(!capture_generated.initialize(device.Get(),"Twinmeleon.AudienceFG.Generated") ||
                        !capture_real.initialize(device.Get(),"Twinmeleon.AudienceFG.Real") ||
                        !capture_generated.send(frame->opened[0].Get()) || !capture_real.send(frame->opened[1].Get()))
                        throw GenerationFailure("Audience FG paired diagnostic publication failed");
                    if(report)report("audience_fg_pair_capture",",\"source\":"+std::to_string(frame->source)+",\"ready_value\":"+std::to_string(frame->value));
                }
                const auto first=std::chrono::steady_clock::now();
                if(!sender.send(frame->opened[0].Get()))throw GenerationFailure("Audience FG generated Spout send failed");
                {
                    const auto due=first+std::chrono::duration<double,std::milli>(frame->frame_ms*0.5);
                    std::unique_lock lock(mutex);
                    // A source arriving after loading can carry the whole load
                    // duration as its interval. A newer, actually submitted
                    // source invalidates that prediction: finish this pair
                    // before the next one instead of filling every lease.
                    changed.wait_until(lock,due,[&]{return stopping||pending_size;});
                    if(!stopping&&pending_size&&std::chrono::steady_clock::now()<due)
                        pacing_preemptions.fetch_add(1,std::memory_order_relaxed);
                }
                if(!sender.send(frame->opened[1].Get()))throw GenerationFailure("Audience FG real Spout send failed");
                // SendTexture flushes a GPU copy; its return does not retire the
                // input texture. Keep the bank leased until that read completes.
                const auto marker=++consumed_value;
                CheckFg(sync->Signal(consumed.Get(),marker),"Audience FG consumption signal");context->Flush();
                CheckFg(consumed->SetEventOnCompletion(marker,event),"Audience FG consumption event");
                const auto retired=WaitForSingleObject(event,INFINITE);
                if(retired!=WAIT_OBJECT_0 || consumed->GetCompletedValue()==UINT64_MAX)
                    throw GenerationFailure("Audience FG consumption wait failed="+std::to_string(retired));
                generated.fetch_add(1,std::memory_order_relaxed);real.fetch_add(1,std::memory_order_relaxed);
                frame->busy.store(false,std::memory_order_release);
            }
        } catch(const GenerationFailure& error) {std::scoped_lock lock(mutex);failure=error.what();for(auto& frame:pending)frame.reset();pending_size=0;}
        sender.reset();context.Reset();device.Reset();
    }
public:
    std::atomic<std::uint64_t> generated{},real{};
    std::atomic<std::uint64_t> pacing_preemptions{};
    explicit PacedSpout(ID3D12Device* gpu):source_device(gpu){worker=std::thread([this]{Run();});}
    ~PacedSpout(){ {std::scoped_lock lock(mutex);stopping=true;} changed.notify_all();if(worker.joinable())worker.join();}
    void Check() {std::scoped_lock lock(mutex);if(!failure.empty())throw GenerationFailure(failure);}
    void Submit(const std::shared_ptr<Publication>& frame) {
        {std::scoped_lock lock(mutex);if(!failure.empty())throw GenerationFailure(failure);
            if(pending_size==pending.size())throw GenerationFailure("Audience FG publication leases exceeded their owned banks");
            frame->busy.store(true,std::memory_order_release);pending[(pending_head+pending_size)%pending.size()]=frame;++pending_size;}changed.notify_one();
    }
};
}
