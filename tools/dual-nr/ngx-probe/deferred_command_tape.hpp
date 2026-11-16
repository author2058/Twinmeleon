#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <functional>
#include <vector>
#include <memory>
#include <stdexcept>
#include <mutex>
#include <iomanip>
#include <sstream>
#include <type_traits>
#include <utility>
#include <algorithm>
#include "../../../src/discovery/d3d12_downstream_replay.hpp"
#include "../../../src/discovery/d3d12_replay_resource_parts.hpp"
#include "../../../src/discovery/d3d12_replay_operation_trace.hpp"
#include "../../../src/discovery/d3d12_capture_descriptor_pool.hpp"

namespace ngx_command_tape {
using Microsoft::WRL::ComPtr;
using Operation=std::function<void(ID3D12GraphicsCommandList*)>;
inline thread_local std::vector<ID3D12Resource*>* capturing_references=nullptr;
inline void Reference(ID3D12Resource* resource) {
    if(capturing_references && resource)capturing_references->push_back(resource);
}
struct RecordedOperation {
    Operation private_commands,original_commands;
    std::uint16_t kind=0;
    template<class Action,class Original=Operation>
        requires (!std::is_same_v<std::remove_cvref_t<Action>,RecordedOperation>)
    RecordedOperation(Action&& replay,Original&& original={},std::uint16_t type=0)
        :private_commands(std::forward<Action>(replay)),original_commands(std::forward<Original>(original)),kind(type){}
    void operator()(ID3D12GraphicsCommandList* list) const {
        const twinmeleon::downstream_replay::failure_context::Scope fault("prepare",kind,list,
            reinterpret_cast<ID3D12CommandQueue*>(twinmeleon::downstream_replay::failure_context::current.queue));
        twinmeleon::downstream_replay::operation_trace::scope trace(kind,twinmeleon::downstream_replay::native_only_render_pass!=0);
        const twinmeleon::downstream_replay::public_observation_scope observation;
        try { private_commands(list); }
        catch(const twinmeleon::downstream_replay::unsupported_operation& error) {
            twinmeleon::downstream_replay::operation_trace::unsupported(error.what());
            const auto* observer=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
            if(observer && observer->unsupported)observer->unsupported(error.what());
        }
        const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
        if(original_commands && (!tap || !tap->execution_active || tap->execution_active())) {
            original_commands(list);
            if(tap && tap->diagnostic_after_original)tap->diagnostic_after_original(list);
        }
        trace.complete();
    }
};
inline thread_local UINT applied_topology=0,topology_bindings=0,clear_bindings=0;
inline std::string(*capture_origin)()=nullptr;
inline std::string(*failure_origin)()=nullptr;
inline thread_local const std::string* replay_origin=nullptr;
inline thread_local uintptr_t replay_original=0;
struct DiagnosticOrigin {
    const std::string* previous=replay_origin;uintptr_t original=replay_original;
    DiagnosticOrigin(const std::string& value,ID3D12CommandList* command){replay_origin=&value;replay_original=reinterpret_cast<uintptr_t>(command);}
    ~DiagnosticOrigin(){replay_origin=previous;replay_original=original;}
};
inline void BeginDiagnostics(){applied_topology=topology_bindings=clear_bindings=0;}
inline std::string Diagnostics(){return ",\"replay_topology\":"+std::to_string(applied_topology)+",\"replay_topology_bindings\":"+std::to_string(topology_bindings)+",\"replay_clear_bindings\":"+std::to_string(clear_bindings)+",\"replay_original_list\":"+std::to_string(replay_original)+(replay_origin && !replay_origin->empty()?",\"recorded_draw_origin\":{\"available\":true"+*replay_origin+"}":"");}
inline void BeforeGraphics() {
    static std::atomic<bool> reported=false;
    if(capture_origin && !topology_bindings && !reported.exchange(true))
        twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::warn,"{\"event\":\"g3_replay_draw_without_topology\""+Diagnostics()+"}");
}
inline const GUID query_sink_key{0xd2c387a1,0x7d66,0x4142,{0x9a,0x2e,0x36,0xa9,0x28,0x37,0xe6,0x01}};
struct QuerySinks {UINT cpu=0,gpu=0;};
inline std::mutex query_sink_mutex;
inline bool CpuQuerySink(ID3D12QueryHeap* query,D3D12_QUERY_TYPE type) {
    std::scoped_lock lock(query_sink_mutex);QuerySinks usage{};UINT bytes=sizeof(usage);
    if(FAILED(query->GetPrivateData(query_sink_key,&bytes,&usage)) || bytes!=sizeof(usage))return false;
    const UINT bit=1u<<static_cast<UINT>(type);return (usage.cpu&bit) && !(usage.gpu&bit);
}
inline void ObserveQueryResolve(ID3D12QueryHeap* query,D3D12_QUERY_TYPE type,ID3D12Resource* destination) {
    D3D12_HEAP_PROPERTIES heap{};D3D12_HEAP_FLAGS flags{};const auto status=destination->GetHeapProperties(&heap,&flags);
    const UINT bit=1u<<static_cast<UINT>(type);
    if(SUCCEEDED(status)) {
        std::scoped_lock lock(query_sink_mutex);QuerySinks usage{};UINT bytes=sizeof(usage);
        if(FAILED(query->GetPrivateData(query_sink_key,&bytes,&usage)) || bytes!=sizeof(usage))usage={};
        (heap.Type==D3D12_HEAP_TYPE_READBACK?usage.cpu:usage.gpu)|=bit;
        query->SetPrivateData(query_sink_key,sizeof(usage),&usage);
    }
    static const bool diagnostic=[](){wchar_t value[2]{};return GetEnvironmentVariableW(L"TWINMELEON_D3D12_VALIDATION",value,2)==1 && value[0]==L'1';}();
    static std::atomic<UINT> reported=0;
    if(!diagnostic || (reported.fetch_or(bit)&bit))return;
    twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::info,"{\"event\":\"g3_query_resolve_destination\",\"query_type\":"+std::to_string(type)+",\"query_heap\":"+std::to_string(reinterpret_cast<uintptr_t>(query))+",\"resource\":"+std::to_string(reinterpret_cast<uintptr_t>(destination))+",\"heap_status\":"+std::to_string(static_cast<unsigned>(status))+",\"destination_heap\":"+std::to_string(heap.Type)+"}");
}
inline bool Enabled() noexcept {
    return twinmeleon::downstream_replay::deferred_commands_enabled.load(std::memory_order_relaxed);
}
inline bool Capturing() noexcept {
    return Enabled() && !twinmeleon::downstream_replay::failure_context::stopped.load(std::memory_order_acquire) &&
        !twinmeleon::downstream_replay::command_replay_depth &&
        !twinmeleon::downstream_replay::native_evaluation_depth;
}
struct DescriptorCaptureFailure : std::runtime_error {
    HRESULT result,removed;bool device_status_known;
    DescriptorCaptureFailure(const std::string& message,HRESULT code,HRESULT device_status,bool known)
        :std::runtime_error(message),result(code),removed(device_status),device_status_known(known){}
};
inline void CaptureFailed(const char* message,HRESULT result,HRESULT removed,bool device_status_known) {
    namespace fault=twinmeleon::downstream_replay::failure_context;
    if(fault::stopped.exchange(true,std::memory_order_acq_rel))return;
    twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::error,
        "{\"event\":\"postfx_capture_failed\",\"error\":"+fault::Quote(message)+
        ",\"hresult\":"+std::to_string(static_cast<unsigned>(result))+
        ",\"device_removed\":"+(device_status_known?std::to_string(static_cast<unsigned>(removed)):"null")+fault::Fields()+
        ",\"action\":\"stop_private_recording_preserve_native\",\"failed_operation_submitted\":false"+
        (failure_origin?failure_origin():"")+"}");
    if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);tap && tap->failure)
        tap->failure(message);
}
struct Tape {
    std::vector<RecordedOperation> operations;
    std::vector<ID3D12Resource*> references;
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> addresses;
    std::string draw_origin;
    bool opaque=false;
};
template<class Action> void Capture(unsigned kind,ID3D12GraphicsCommandList* list,Action&& action) {
    if(!Capturing())return;
    const twinmeleon::downstream_replay::failure_context::Scope context("capture",kind,list);
    // Only private snapshots are in this boundary; never wrap CallOriginal or
    // the continuation's native binding/state maintenance in a fallback catch.
    try {action();}
    catch(const DescriptorCaptureFailure& error){CaptureFailed(error.what(),error.result,error.removed,error.device_status_known);}
    catch(const std::bad_alloc& error){CaptureFailed(error.what(),E_OUTOFMEMORY,S_OK,false);}
}
template<class Action> void Capture(unsigned kind,ID3D12GraphicsCommandList* list,
    Tape& tape,Action&& action) {
    // An NGX implementation may append work we cannot see (including CUDA).
    // Any recording containing that work must retain its original command list.
    if(Enabled() && twinmeleon::downstream_replay::native_evaluation_depth)tape.opaque=true;
    if(!Capturing())return;
    struct References {
        std::vector<ID3D12Resource*>* previous=capturing_references;
        explicit References(std::vector<ID3D12Resource*>& value){capturing_references=&value;}
        ~References(){capturing_references=previous;}
    } scope(tape.references);
    Capture(kind,list,std::forward<Action>(action));
}
inline void ResetTape(std::shared_ptr<Tape>& tape) {
    // Recorded segments/GPU leases can still own an earlier tape. Only the
    // exclusive owner may release operations while keeping vector capacity.
    if(tape.use_count()==1) {
        tape->operations.clear();tape->references.clear();tape->addresses.clear();
        tape->draw_origin.clear();tape->opaque=false;
    }else tape=std::make_shared<Tape>();
}
// The caller has retired GPU consumers. Mutate the shared recording version so
// pooled compiled lists cannot keep a second lease to the same old buffers.
inline bool RetireCompletedResources(Tape& tape,std::span<ID3D12Resource* const> resources) {
    const bool affected=std::any_of(tape.references.begin(),tape.references.end(),[&](auto* resource){
        return std::find(resources.begin(),resources.end(),resource)!=resources.end();
    });
    if(!affected)return false;
    tape.operations.clear();tape.references.clear();tape.addresses.clear();tape.draw_origin.clear();tape.opaque=true;
    return true;
}
struct BarrierSnapshot {
    std::vector<D3D12_RESOURCE_BARRIER> barriers;
    std::vector<ComPtr<ID3D12Resource>> resources;
};
inline std::shared_ptr<const BarrierSnapshot> FreezeBarriers(UINT count,const D3D12_RESOURCE_BARRIER* values) {
    auto saved=std::make_shared<BarrierSnapshot>();
    if(values && count)saved->barriers.assign(values,values+count);
    saved->resources.reserve(saved->barriers.size()*2);
    for(const auto& barrier:saved->barriers) {
        if(barrier.Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)saved->resources.emplace_back(barrier.Transition.pResource);
        else if(barrier.Type==D3D12_RESOURCE_BARRIER_TYPE_UAV)saved->resources.emplace_back(barrier.UAV.pResource);
        else {saved->resources.emplace_back(barrier.Aliasing.pResourceBefore);saved->resources.emplace_back(barrier.Aliasing.pResourceAfter);}
    }
    for(const auto& resource:saved->resources)Reference(resource.Get());
    return saved;
}
inline auto& descriptor_created=twinmeleon::downstream_replay::failure_context::capture_descriptor_created;
inline auto& descriptor_live=twinmeleon::downstream_replay::failure_context::capture_descriptor_live;
inline auto& descriptor_native_resets=twinmeleon::downstream_replay::failure_context::capture_native_resets;
inline auto& descriptor_capture_resets=twinmeleon::downstream_replay::failure_context::capture_recording_resets;
inline std::string DescriptorStatistics() {
    std::ostringstream out;out<<",\"snapshot_heaps\":[";
    for(unsigned i=0;i<4;++i){if(i)out<<',';out<<"{\"type\":"<<i<<",\"created\":"<<descriptor_created[i].load(std::memory_order_relaxed)<<",\"live\":"<<descriptor_live[i].load(std::memory_order_relaxed)<<'}';}
    out<<"],\"native_resets\":"<<descriptor_native_resets.load(std::memory_order_relaxed)<<",\"capture_resets\":"<<descriptor_capture_resets.load(std::memory_order_relaxed);
    return out.str();
}
inline void ReportDescriptorStatistics() {
    static const bool diagnostic=[](){wchar_t value[2]{};return GetEnvironmentVariableW(L"TWINMELEON_DESCRIPTOR_DIAGNOSTICS",value,2)==1 && value[0]==L'1';}();
    if(!diagnostic)return;
    static std::atomic<ULONGLONG> last=0;const auto now=GetTickCount64();auto previous=last.load(std::memory_order_relaxed);
    if(now-previous<5000 || !last.compare_exchange_strong(previous,now,std::memory_order_relaxed))return;
    twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::info,"{\"event\":\"command_tape_descriptor_lifetime\""+DescriptorStatistics()+"}");
}
struct FrozenDescriptors {
    std::vector<std::shared_ptr<twinmeleon::descriptor_mirrors::Pool::Slot>> slots;
    std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> values;
    unsigned tracked_type=0;bool tracked=false;
    ~FrozenDescriptors(){if(tracked)descriptor_live[tracked_type].fetch_sub(1,std::memory_order_relaxed);}
};
#if defined(TWINMELEON_CAPTURE_FAILURE_TEST)
// Compiled only into the GPU fixture, never into either product binary.
inline thread_local HRESULT (*descriptor_allocation_test)(D3D12_DESCRIPTOR_HEAP_TYPE)=nullptr;
#endif
inline std::shared_ptr<FrozenDescriptors> Freeze(ID3D12GraphicsCommandList* list,
    D3D12_DESCRIPTOR_HEAP_TYPE type,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE* values,bool contiguous=false) {
    auto& context=twinmeleon::downstream_replay::failure_context::current;
    context.descriptor_type=static_cast<unsigned>(type);context.descriptor_count=count;
    context.descriptor=count && values?values[0].ptr:0;
    auto saved=std::make_shared<FrozenDescriptors>();
    if(!count)return saved;
    ComPtr<ID3D12Device> device;
    const auto require=[&](HRESULT result,const char* operation) {
        if(SUCCEEDED(result))return;
        std::ostringstream message;message<<operation<<" HRESULT=0x"<<std::hex<<static_cast<unsigned>(result)<<std::dec
            <<" type="<<static_cast<unsigned>(type)<<" count="<<count;
        const auto removed=device?device->GetDeviceRemovedReason():S_OK;
        message<<" device_removed=0x"<<std::hex<<static_cast<unsigned>(removed);
        twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::error,"{\"event\":\"command_tape_descriptor_failure\""+DescriptorStatistics()+"}");
        throw DescriptorCaptureFailure(message.str(),result,removed,device.Get()!=nullptr);
    };
    require(list->GetDevice(IID_PPV_ARGS(&device)),"Command tape descriptor device is unavailable");
#if defined(TWINMELEON_CAPTURE_FAILURE_TEST)
    if(descriptor_allocation_test)require(descriptor_allocation_test(type),"Injected CPU descriptor allocation failed");
#endif
    const auto pool=twinmeleon::capture_descriptor_pool::get(device.Get(),type);
    saved->tracked_type=static_cast<unsigned>(type);saved->tracked=true;
    descriptor_created[saved->tracked_type].fetch_add(1,std::memory_order_relaxed);descriptor_live[saved->tracked_type].fetch_add(1,std::memory_order_relaxed);
    ReportDescriptorStatistics();
    const auto stride=device->GetDescriptorHandleIncrementSize(type);
    for(UINT i=0;i<count;++i) {
        const D3D12_CPU_DESCRIPTOR_HANDLE from=contiguous?D3D12_CPU_DESCRIPTOR_HANDLE{values[0].ptr+SIZE_T(i)*stride}:values[i];
        auto slot=pool->allocate(device.Get(),require);const auto to=slot->cpu();
        saved->slots.push_back(std::move(slot));
        device->CopyDescriptorsSimple(1,to,from,type);saved->values.push_back(to);
        if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);tap && tap->copy_views)
            tap->copy_views(device.Get(),1,&to,nullptr,1,&from,nullptr,type);
    }
    return saved;
}
inline void Unsupported(const char* operation) {
    twinmeleon::downstream_replay::operation_trace::unsupported(operation);
    if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed)) {
        static std::atomic<bool> reported=false;
        if(tap->execution_active && tap->execution_active() && !reported.exchange(true)) {
            std::ostringstream quoted;quoted<<std::quoted(operation);
            twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::warn,
                "{\"event\":\"g3_unsupported_command\",\"operation\":"+quoted.str()+
                Diagnostics()+(failure_origin?failure_origin():"")+"}");
        }
        tap->unsupported(operation);
    }
}
}
