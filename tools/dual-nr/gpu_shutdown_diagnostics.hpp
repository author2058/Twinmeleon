#pragma once
#include "diagnostic_logging.hpp"
#include <d3d11.h>
#include <d3d12.h>
#include <atomic>
#include <initializer_list>
#include <iostream>
#include <map>
#include <mutex>
#include <vector>

namespace twmn_gpu_shutdown {
inline std::string Quote(std::string_view text) {
    constexpr char hex[]="0123456789abcdef";std::string result="\"";
    for(const unsigned char c:text) {
        if(c=='\\'||c=='\"'){result+='\\';result+=static_cast<char>(c);}
        else if(c<32){result+="\\u00";result+=hex[c>>4];result+=hex[c&15];}
        else result+=static_cast<char>(c);
    }
    return result+'\"';
}
inline void Emit(std::string_view row,bool error=false) noexcept {
    const auto level=error?twinmeleon::logging::Level::error:twinmeleon::logging::Level::info;
    if(twinmeleon::logging::Configured()) {twinmeleon::logging::Checkpoint(level,row);return;}
    std::osyncstream(std::cout)<<row<<std::endl;
}
struct Queue {
    uintptr_t address=0,device=0;
    unsigned long long identity=0,submits=0,lists=0,last_tick=0;
    D3D12_COMMAND_QUEUE_DESC description{};
    bool known=false,retired=false;
};
struct Registry {
    std::mutex mutex;
    std::map<uintptr_t,Queue> live,unknown;
    std::vector<Queue> retired;
    std::atomic<unsigned> windows{};
    std::atomic<const char*> phase{"none"};
    unsigned long long identity=0,epoch=0;
};
inline Registry& State(){static auto* state=new Registry;return *state;}
// The live registry owns no COM references. Only metadata is retained, so
// observation cannot prolong a queue/device beyond the application's lifetime.
inline void Observe(ID3D12CommandQueue* queue) {
    if(!queue)return;
    auto& state=State();std::scoped_lock lock(state.mutex);
    const auto key=reinterpret_cast<uintptr_t>(queue);
    if(state.live.contains(key))return;
    Queue row;row.address=key;row.identity=++state.identity;row.description=queue->GetDesc();row.known=true;
    ID3D12Device* device=nullptr;
    if(SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(&device)))){row.device=reinterpret_cast<uintptr_t>(device);device->Release();}
    state.live.emplace(key,row);
}
inline void Forget(ID3D12CommandQueue* queue) {
    auto& state=State();std::scoped_lock lock(state.mutex);
    const auto found=state.live.find(reinterpret_cast<uintptr_t>(queue));
    if(found==state.live.end())return;
    if(state.windows.load(std::memory_order_relaxed)){auto row=found->second;row.retired=true;state.retired.push_back(row);}
    state.live.erase(found);
}
class Window {
public:
    Window() {
        auto& state=State();std::scoped_lock lock(state.mutex);
        if(!state.windows.load(std::memory_order_relaxed)) {
            ++state.epoch;state.retired.clear();state.unknown.clear();
            for(auto& [key,row]:state.live){row.submits=row.lists=row.last_tick=0;}
        }
        state.windows.fetch_add(1,std::memory_order_release);
    }
    Window(const Window&)=delete;
    Window& operator=(const Window&)=delete;
    ~Window(){State().windows.fetch_sub(1,std::memory_order_release);}
};
inline void Submitted(ID3D12CommandQueue* queue,unsigned lists) noexcept {
    auto& state=State();
    if(!state.windows.load(std::memory_order_acquire))return;
    try {
        bool first=false,known=false;unsigned long long identity=0;
        const auto key=reinterpret_cast<uintptr_t>(queue);
        {std::scoped_lock lock(state.mutex);
         const auto found=state.live.find(key);
         auto& row=found!=state.live.end()?found->second:state.unknown[key];
         row.address=key;first=!row.submits;++row.submits;row.lists+=lists;row.last_tick=GetTickCount64();known=row.known;identity=row.identity;}
        if(first)Emit("{\"event\":\"gpu_shutdown_first_submission\",\"queue\":"+std::to_string(key)+",\"identity\":"+std::to_string(identity)
            +",\"lifetime_known\":"+(known?std::string("true"):std::string("false"))+",\"phase\":"+Quote(state.phase.load())+",\"thread\":"+std::to_string(GetCurrentThreadId())+",\"tick_ms\":"+std::to_string(GetTickCount64())+"}");
    } catch(const std::exception& error){Emit("{\"event\":\"gpu_shutdown_diagnostic_failed\",\"phase\":\"observe_submission\",\"detail\":"+Quote(error.what())+"}",true);}
}
struct Fence {const char* name;ID3D12Fence* object;UINT64 expected;};
struct Resource {const char* name;ID3D12Resource* object;};
inline void Checkpoint(const char* owner,const char* phase,ID3D12Device* device,
                       std::initializer_list<Fence> fences={},std::initializer_list<Resource> resources={},ID3D11Device* device11=nullptr) noexcept {
    try {
        State().phase=phase;
        Emit("{\"event\":\"gpu_shutdown_phase\",\"owner\":"+Quote(owner)+",\"phase\":"+Quote(phase)
            +",\"thread\":"+std::to_string(GetCurrentThreadId())+",\"tick_ms\":"+std::to_string(GetTickCount64())+",\"snapshot_pending\":true}");
        std::vector<Queue> queues;unsigned long long epoch=0;
        {auto& state=State();std::scoped_lock lock(state.mutex);epoch=state.epoch;
         for(const auto& [key,row]:state.live)queues.push_back(row);
         for(const auto& [key,row]:state.unknown)queues.push_back(row);
         queues.insert(queues.end(),state.retired.begin(),state.retired.end());}
        const auto reason=device?device->GetDeviceRemovedReason():S_OK;
        const auto reason11=device11?device11->GetDeviceRemovedReason():S_OK;
        bool failed=FAILED(reason)||FAILED(reason11);
        std::ostringstream row;
        row<<"{\"event\":\"gpu_shutdown_checkpoint\",\"owner\":"<<Quote(owner)<<",\"phase\":"<<Quote(phase)
           <<",\"thread\":"<<GetCurrentThreadId()<<",\"tick_ms\":"<<GetTickCount64()<<",\"epoch\":"<<epoch
           <<",\"device12\":"<<reinterpret_cast<uintptr_t>(device)<<",\"device12_sampled\":"<<(device?"true":"false")<<",\"device12_hresult\":"<<static_cast<unsigned>(reason)
           <<",\"device11\":"<<reinterpret_cast<uintptr_t>(device11)<<",\"device11_sampled\":"<<(device11?"true":"false")<<",\"device11_hresult\":"<<static_cast<unsigned>(reason11)
           <<",\"queue_scope\":\"ReShade lifetime events and explicitly owned queues\",\"submission_counts\":\"observed callback entries during shutdown; not GPU completion\",\"global_gpu_idle_proven\":false,\"fences\":[";
        bool comma=false;
        for(const auto& fence:fences) {
            if(comma)row<<',';comma=true;
            row<<"{\"name\":"<<Quote(fence.name)<<",\"object\":"<<reinterpret_cast<uintptr_t>(fence.object)<<",\"expected\":"<<fence.expected;
            if(fence.object){const auto value=fence.object->GetCompletedValue();failed|=value==UINT64_MAX;row<<",\"completed\":"<<value<<",\"device_removed\":"<<(value==UINT64_MAX?"true":"false")<<",\"reached\":"<<(value!=UINT64_MAX&&value>=fence.expected?"true":"false");}
            else row<<",\"sampled\":false";
            row<<'}';
        }
        row<<"],\"queues\":[";comma=false;
        for(const auto& queue:queues) {
            if(comma)row<<',';comma=true;
            row<<"{\"object\":"<<queue.address<<",\"identity\":"<<queue.identity<<",\"device\":"<<queue.device
               <<",\"lifetime_known\":"<<(queue.known?"true":"false")<<",\"retired\":"<<(queue.retired?"true":"false")
               <<",\"type\":"<<queue.description.Type<<",\"flags\":"<<queue.description.Flags<<",\"node\":"<<queue.description.NodeMask
               <<",\"submits\":"<<queue.submits<<",\"command_lists\":"<<queue.lists<<",\"last_submit_tick\":"<<queue.last_tick<<'}';
        }
        row<<"],\"resources\":[";comma=false;
        for(const auto& resource:resources){
            if(comma)row<<',';comma=true;row<<"{\"name\":"<<Quote(resource.name)<<",\"object\":"<<reinterpret_cast<uintptr_t>(resource.object);
            if(resource.object){const auto desc=resource.object->GetDesc();row<<",\"width\":"<<desc.Width<<",\"height\":"<<desc.Height<<",\"format\":"<<desc.Format<<",\"flags\":"<<desc.Flags;}
            row<<'}';
        }
        row<<"],\"device_failure_observed\":"<<(failed?"true":"false")<<'}';Emit(row.str(),failed);
    } catch(const std::exception& error) {
        Emit("{\"event\":\"gpu_shutdown_diagnostic_failed\",\"owner\":"+Quote(owner)+",\"phase\":"+Quote(phase)+",\"detail\":"+Quote(error.what())+"}",true);
    }
}
inline void FenceFailure(ID3D12Fence* fence,UINT64 expected,UINT64 completed,DWORD wait,const char* phase,HRESULT setup=S_OK,DWORD win32_error=0) noexcept {
    ID3D12Device* device=nullptr;const auto queried=fence->GetDevice(IID_PPV_ARGS(&device));
    const auto sampled=device!=nullptr;const auto reason=device?device->GetDeviceRemovedReason():S_OK;
    if(device)device->Release();
    Emit("{\"event\":\"gpu_fence_wait_failed\",\"phase\":"+Quote(phase)+",\"thread\":"+std::to_string(GetCurrentThreadId())
        +",\"tick_ms\":"+std::to_string(GetTickCount64())+",\"fence\":"+std::to_string(reinterpret_cast<uintptr_t>(fence))
        +",\"expected\":"+std::to_string(expected)+",\"completed\":"+std::to_string(completed)+",\"wait_result\":"+std::to_string(wait)
        +",\"device_query_hresult\":"+std::to_string(static_cast<unsigned>(queried))+",\"device_sampled\":"+(sampled?"true":"false")
        +",\"device_hresult\":"+std::to_string(static_cast<unsigned>(reason))+",\"setup_hresult\":"+std::to_string(static_cast<unsigned>(setup))+",\"wait_win32\":"+std::to_string(win32_error)+"}",true);
}
}
