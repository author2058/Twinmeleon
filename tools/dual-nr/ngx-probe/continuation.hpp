#pragma once
#include "../diagnostic_logging.hpp"
#include "../gpu_shutdown_diagnostics.hpp"
#include <wrl/client.h>
#include <functional>
#include <optional>
#include <set>
#include <memory>
#include <algorithm>
#include <stdexcept>
#include <map>
#include <array>
#include <atomic>
#include <utility>
#include "observation_copy_source.hpp"
#include "native_descriptor_heaps.hpp"
#include "source_native_context.hpp"
#include "../../../src/discovery/d3d12_downstream_replay.hpp"
#include "deferred_command_tape.hpp"
#include "source_raytracing_observation.hpp"
#include "../../../src/diagnostics/frame_timeline.hpp"
#include "../../../src/diagnostics/dual_nr_cost_probe.hpp"
#include "source_consumption_probe.hpp"
#include "binding_array_storage.hpp"
#include "../../../src/discovery/d3d12_recording_resource_states.hpp"
#include "presentation_frame_metadata.hpp"

namespace continuation {
using Microsoft::WRL::ComPtr;
using Report = void(*)(const char*, const std::string&);
inline Report report = nullptr;
inline bool enabled = false;
inline bool route_only = false;
inline bool separate_submit = false;
inline std::recursive_mutex submission_mutex;
struct ResourceState { ComPtr<ID3D12Resource> resource; UINT subresource; D3D12_RESOURCE_STATES state; };
// Release the separately retained native interface before the owning proxy;
// the allocator outlives both command-list interfaces (reverse member order).
struct RecordingObjects { ComPtr<ID3D12CommandAllocator> allocator; ComPtr<ID3D12GraphicsCommandList> application_list,list; std::shared_ptr<ngx_command_tape::Tape> captured; std::shared_ptr<ngx_presentation_frame::Recording> presentation=std::make_shared<ngx_presentation_frame::Recording>(); };
struct Segment { std::shared_ptr<RecordingObjects> recording; ComPtr<ID3D12CommandAllocator> allocator; ComPtr<ID3D12GraphicsCommandList> application_list,list; unsigned long long evaluation=0; bool capture_inputs=false; std::shared_ptr<ngx_command_tape::Tape> prefix_tape; std::vector<ResourceState> prefix_states; std::vector<ngx_observation_copy::Reference> prefix_observations; std::array<ComPtr<ID3D12Resource>,4> inputs; };
inline std::mutex resource_mutex;
inline std::map<std::pair<ID3D12Resource*,UINT>,D3D12_RESOURCE_STATES> submitted_states;
// Caller holds resource_mutex. The ordered key keeps one resource's entries
// contiguous, including its ALL base and individual subresource overrides.
inline auto SubmittedRange(ID3D12Resource* resource) {
    auto first=submitted_states.lower_bound({resource,0}),last=first;
    while(last!=submitted_states.end() && last->first.first==resource) ++last;
    return std::pair{first,last};
}
inline bool InitialState(ID3D12Resource* resource,D3D12_RESOURCE_STATES state) { std::scoped_lock lock(resource_mutex); const auto [first,last]=SubmittedRange(resource); const bool unseen=first==last; submitted_states.erase(first,last); submitted_states[{resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES}]=state; return unseen; }
inline ID3D12Resource* FindResourceByAddress(uintptr_t address) {
    const auto resource=reinterpret_cast<ID3D12Resource*>(address);
    std::scoped_lock lock(resource_mutex);
    const auto found=submitted_states.lower_bound({resource,0});
    return found!=submitted_states.end() && found->first.first==resource?resource:nullptr;
}
inline void ForgetResource(ID3D12Resource* resource) { std::scoped_lock lock(resource_mutex); const auto [first,last]=SubmittedRange(resource); submitted_states.erase(first,last); ngx_source_consumption::Forget(resource); }
inline void CommitStates(const std::vector<ResourceState>& changes) {
    ngx_cost::Scope cost(ngx_cost::source_commit_states);
    std::scoped_lock lock(resource_mutex);
    ngx_cost::Scope apply_cost(ngx_cost::source_commit_states_apply);
    if(ngx_cost::Enabled())ngx_cost::counters[ngx_cost::source_commit_items].calls.fetch_add(changes.size(),std::memory_order_relaxed);
    // Each recording snapshot stores its final ALL state plus newer per-subresource overrides.
    // Numeric map order puts ALL last, so commit the base before those overrides.
    for(const auto& item:changes) if(item.subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) {
        if(ngx_source_consumption::Enabled()){
            const auto [first,last]=SubmittedRange(item.resource.Get());
            // ALL replaces every override, so equal base values alone are not
            // an unchanged snapshot when other subresource entries exist.
            const bool equal=first!=last && std::next(first)==last && first->first.second==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES && first->second==item.state;
            ngx_source_consumption::StateValue(first!=last,equal);
        }
        const auto [found,inserted]=twinmeleon::d3d12_recording_resource_states::retain_all(submitted_states,item.resource.Get());
        (void)inserted;found->second=item.state;
    }
    for(const auto& item:changes) if(item.subresource!=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) {
        if(ngx_source_consumption::Enabled()){
            D3D12_RESOURCE_STATES before{};
            const bool known=twinmeleon::d3d12_recording_resource_states::resolve(submitted_states,item.resource.Get(),item.subresource,&before);
            ngx_source_consumption::StateValue(known,known && before==item.state);
        }
        submitted_states[{item.resource.Get(),item.subresource}]=item.state;
    }
    ngx_source_consumption::StateWrites(changes);
}
inline std::vector<ResourceState> States(ID3D12Resource* resource,ngx_source_consumption::ReadPurpose purpose=ngx_source_consumption::ReadPurpose::replay) {
    std::scoped_lock lock(resource_mutex); std::vector<ResourceState> result;
    const auto [first,last]=SubmittedRange(resource);
    for(auto it=first;it!=last;++it) result.push_back({ComPtr<ID3D12Resource>(resource),it->first.second,it->second});
    ngx_source_consumption::StateRead(resource,result.size(),purpose);
    return result;
}
inline void ReportBoundaryStates(const Segment& segment) {
    if(!twmn_diagnostics::Detailed())return;
    ngx_cost::Scope diagnostic_cost(ngx_cost::source_prefix_diagnostic);
    for(unsigned i=0;i<segment.inputs.size();++i) if(segment.inputs[i]) {
        const auto known=States(segment.inputs[i].Get(),ngx_source_consumption::ReadPurpose::diagnostic);
        std::string fields=",\"evaluation\":"+std::to_string(segment.evaluation)+",\"input\":"+std::to_string(i)+",\"states\":[";
        for(size_t j=0;j<known.size();++j) {if(j)fields+=',';fields+="{\"subresource\":"+std::to_string(known[j].subresource)+",\"state\":"+std::to_string(known[j].state)+"}";}
        report("boundary_state",fields+']');
    }
}
using Boundary = void(*)(ID3D12CommandQueue*, ID3D12Fence*, UINT64, const Segment&);
inline Boundary boundary=nullptr;
struct State {
    ComPtr<ID3D12GraphicsCommandList> source;
    ComPtr<ID3D12Device> presentation_device;
    UINT rtv_increment=0;
    std::vector<ngx_presentation_frame::Target> presentation_targets;
    std::uint64_t presentation_bind_version=1;
    ngx_presentation_frame::Recording presentation;
    std::shared_ptr<ngx_presentation_frame::Recording> presentation_alias;
    void** original_table=nullptr;
    std::vector<void*> original, routed;
    std::vector<std::function<void(ID3D12GraphicsCommandList*)>> bindings;
    ngx_binding_arrays::Cache binding_arrays;
    ngx_source_consumption::Recording binding_consumption;
    std::shared_ptr<ngx_command_tape::Tape> tape=std::make_shared<ngx_command_tape::Tape>();
    std::vector<std::shared_ptr<RecordingObjects>> recordings;
    std::vector<Segment> segments;
    std::map<std::pair<ID3D12Resource*,UINT>,ResourceState> resources;
    std::vector<ngx_observation_copy::Reference> observation_writes;
    std::set<std::pair<ID3D12QueryHeap*, UINT>> queries;
    bool render_pass = false;
    const char* untracked_binding = nullptr;
    unsigned long long split_count = 0;
    unsigned long long reset_count = 0;
    ~State() { if(source && original_table) InterlockedExchangePointer(reinterpret_cast<void**>(source.Get()),original_table); }
};
inline std::mutex registry_mutex;
inline std::unordered_map<ID3D12GraphicsCommandList*, std::shared_ptr<State>> registry;
inline std::atomic<unsigned long long> registry_generation{1};
inline std::shared_ptr<State> Find(ID3D12GraphicsCommandList* list) {
    // Registration is stable across this object's recording calls. Retain only
    // a weak association: the fast path must not prolong a detached State or
    // any of its GPU leases. Real registry changes invalidate every thread.
    struct Cache { ID3D12GraphicsCommandList* list=nullptr; std::weak_ptr<State> state; unsigned long long generation=0; };
    thread_local Cache cache;
    const auto generation=registry_generation.load(std::memory_order_acquire);
    if(cache.list==list && cache.generation==generation) {
        if(auto state=cache.state.lock();state && registry_generation.load(std::memory_order_acquire)==generation)return state;
    }
    std::scoped_lock lock(registry_mutex);
    auto state=registry.at(list);
    cache={list,state,registry_generation.load(std::memory_order_relaxed)};
    return state;
}
inline ID3D12GraphicsCommandList* Target(State& state) { return state.segments.empty() ? state.source.Get() : state.segments.back().list.Get(); }
using PresentationViewResource=std::uint64_t(*)(ID3D12Device*,D3D12_CPU_DESCRIPTOR_HANDLE);
inline std::atomic<PresentationViewResource> presentation_view_resource{nullptr};
inline ngx_presentation_frame::Recording& OriginalPresentation(State& state) {
    return state.presentation_alias?*state.presentation_alias:state.presentation;
}
inline ngx_presentation_frame::Recording& PresentationRecording(State& state) {
    return state.segments.empty()?OriginalPresentation(state):*state.segments.back().recording->presentation;
}
template<class View> void PresentationTargets(State& state,UINT count,View view) {
    if(!ngx_presentation_frame::frames.enabled()) {
        if(!state.presentation_targets.empty()){state.presentation_targets.clear();++state.presentation_bind_version;}
        return;
    }
    std::array<ngx_presentation_frame::Target,D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT> targets;
    size_t used=0;
    if(const auto resolve=presentation_view_resource.load(std::memory_order_relaxed))for(UINT i=0;i<count;++i) {
        const auto resource=resolve(state.presentation_device.Get(),view(i));
        if(auto target=ngx_presentation_frame::frames.target(resource);target &&
            std::find(targets.begin(),targets.begin()+used,target)==targets.begin()+used)targets.at(used++)=std::move(target);
    }
    if(state.presentation_targets.size()==used && std::equal(state.presentation_targets.begin(),state.presentation_targets.end(),targets.begin()))return;
    state.presentation_targets.assign(targets.begin(),targets.begin()+used);++state.presentation_bind_version;
}
inline void PresentationTargets(State& state,UINT count,const D3D12_CPU_DESCRIPTOR_HANDLE* views,BOOL single) {
    PresentationTargets(state,count,[&](UINT i){return single?D3D12_CPU_DESCRIPTOR_HANDLE{views[0].ptr+i*state.rtv_increment}:views[i];});
}
inline void PresentationDraw(State& state) {
    if(!state.presentation_targets.empty() && ngx_presentation_frame::frames.enabled())PresentationRecording(state).bound(state.presentation_targets,state.presentation_bind_version);
}
inline void PresentationWrite(State& state,ID3D12Resource* resource) {
    PresentationRecording(state).write(ngx_presentation_frame::frames.target(reinterpret_cast<uint64_t>(resource)));
}
inline void PresentationClear(State& state,D3D12_CPU_DESCRIPTOR_HANDLE view) {
    if(ngx_presentation_frame::frames.enabled())if(const auto resolve=presentation_view_resource.load(std::memory_order_relaxed))
        PresentationRecording(state).write(ngx_presentation_frame::frames.target(resolve(state.presentation_device.Get(),view)));
}
inline void PresentationPass(State& state,UINT count,const D3D12_RENDER_PASS_RENDER_TARGET_DESC* views) {
    PresentationTargets(state,count,[&](UINT i){return views[i].cpuDescriptor;});
    for(UINT i=0;i<count;++i) {
        if(views[i].BeginningAccess.Type==D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR)PresentationClear(state,views[i].cpuDescriptor);
        if(views[i].EndingAccess.Type==D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_RESOLVE)PresentationWrite(state,views[i].EndingAccess.Resolve.pDstResource);
    }
}
template<class T> auto Copy(size_t count, const T* data) { return data && count ? std::vector<T>(data,data+count) : std::vector<T>(); }
template<class T> auto Optional(const T* data) { return data ? std::optional<T>(*data) : std::optional<T>(); }
template<class T> auto Keep(T* data) {
    if constexpr(std::is_convertible_v<T*,ID3D12Resource*>)ngx_command_tape::Reference(data);
    return ComPtr<T>(data);
}
template<class T> auto Hold(const std::vector<T*>& data) { std::vector<ComPtr<T>> held; for(auto p:data) held.emplace_back(Keep(p)); return held; }
template<class Action,class Original=ngx_command_tape::Operation> void RecordTape(State& state,Action&& action,Original&& original={}) {
    if(ngx_command_tape::Capturing())state.tape->operations.emplace_back(std::forward<Action>(action),std::forward<Original>(original));
}
template<class Action,class Original=ngx_command_tape::Operation> void RecordTypedTape(State& state,unsigned kind,Action&& action,Original&& original={}) {
    if(ngx_command_tape::Capturing())state.tape->operations.emplace_back(std::forward<Action>(action),std::forward<Original>(original),static_cast<std::uint16_t>(kind));
}
inline void ResetRecording(State& state,ID3D12PipelineState* initial) {
    ngx_cost::Scope cost(ngx_cost::source_binding_reset);
    ngx_source_consumption::Reset(state.binding_consumption);
    state.bindings.clear();state.segments.clear();state.resources.clear();state.observation_writes.clear();state.queries.clear();
    OriginalPresentation(state).reset();state.presentation_targets.clear();++state.presentation_bind_version;
    state.render_pass=false;state.untracked_binding=nullptr;ngx_command_tape::ResetTape(state.tape);
    state.binding_arrays.Reset();
    if(initial){auto held=Keep(initial);state.bindings.emplace_back([held](ID3D12GraphicsCommandList* list){list->SetPipelineState(held.Get());});ngx_source_consumption::BindingAdded(state.binding_consumption,25);RecordTape(state,state.bindings.back());}
}
inline void Check(HRESULT result, const char* operation) {
    if (FAILED(result)) {
        report("observer_error",",\"operation\":\""+std::string(operation)+"\",\"hresult\":"+std::to_string(static_cast<unsigned>(result)));
        throw std::runtime_error(std::string(operation)+" HRESULT="+std::to_string(static_cast<unsigned>(result)));
    }
}
inline std::shared_ptr<RecordingObjects> AcquireRecording(State& state,ID3D12Device* device,D3D12_COMMAND_LIST_TYPE type) {
    // Each recorded Segment, including its GPU-fence Retirement copy, owns a
    // lease. Only the pool's sole reference permits allocator/list reset.
    for(const auto& item:state.recordings) if(item.use_count()==1) {
        item->presentation->reset();
        Check(item->allocator->Reset(),"continuation reused allocator Reset");
        Check(item->application_list->Reset(item->allocator.Get(),nullptr),"continuation reused list Reset");
        if(ngx_cost::Enabled())ngx_cost::Add(ngx_cost::source_recording_reused,0);
        return item;
    }
    auto item=std::make_shared<RecordingObjects>();
    Check(ngx_source_context::CreateRecording(device,type,item->allocator,item->application_list,item->list),"continuation command objects");
    {std::scoped_lock lock(registry_mutex);if(const auto found=registry.find(item->list.Get());found!=registry.end())found->second->presentation_alias=item->presentation;}
    state.recordings.push_back(item);
    if(ngx_cost::Enabled())ngx_cost::Add(ngx_cost::source_recording_created,0);
    return item;
}
inline ID3D12GraphicsCommandList* ResolveCurrent(ID3D12GraphicsCommandList* source) {
    std::scoped_lock lock(registry_mutex);
    const auto found=registry.find(source);
    return found==registry.end()?source:Target(*found->second);
}
inline void Refresh(State& state);
// Native implementations can call private virtual methods beyond the public
// COM ABI. Let their bodies see the complete original table, rather than the
// public forwarding table. Recording one command list is externally serialized.
class NativeCallScope {
    State& state;
    void** table;
    bool changed;
public:
    explicit NativeCallScope(State& value):state(value),table(value.original_table),
        changed(InterlockedCompareExchangePointer(reinterpret_cast<void**>(value.source.Get()),
            table,value.routed.data())==value.routed.data()){}
    ~NativeCallScope(){if(changed)InterlockedCompareExchangePointer(
        reinterpret_cast<void**>(state.source.Get()),state.routed.data(),table);}
};
template<class Fn,class... Args> decltype(auto) CallOriginal(State& state,Fn call,
    ID3D12GraphicsCommandList* target,Args&&... args) {
    if(target!=state.source.Get())return call(target,std::forward<Args>(args)...);
    NativeCallScope original(state);
    return call(target,std::forward<Args>(args)...);
}
template<class Fn,class... Args> decltype(auto) CallNativeSlot(std::size_t slot,
    ID3D12GraphicsCommandList* target,Args&&... args) {
    std::shared_ptr<State> state;
    {std::scoped_lock lock(registry_mutex);if(auto found=registry.find(target);found!=registry.end())state=found->second;}
    if(state)return CallOriginal(*state,reinterpret_cast<Fn>(state->original.at(slot)),target,std::forward<Args>(args)...);
    const auto call=reinterpret_cast<Fn>((*reinterpret_cast<void***>(target))[slot]);
    return call(target,std::forward<Args>(args)...);
}
inline HRESULT STDMETHODCALLTYPE RouteClose(ID3D12GraphicsCommandList* self) {
    auto state = Find(self);
    if (!state->segments.empty()) return Target(*state)->Close();
    const auto result=CallOriginal(*state,reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*)>(state->original[9]),self);
    Refresh(*state);
    return result;
}
inline HRESULT STDMETHODCALLTYPE RouteReset(ID3D12GraphicsCommandList* self, ID3D12CommandAllocator* allocator, ID3D12PipelineState* initial) {
    auto state = Find(self);
    const auto result = CallOriginal(*state,reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12CommandAllocator*, ID3D12PipelineState*)>(state->original[10]),self,allocator,initial);
    if (SUCCEEDED(result)) {
        if(twmn_diagnostics::Detailed()) report("reset_table",",\"changed\":"+std::string(*reinterpret_cast<void***>(self)==state->routed.data() ? "false" : "true"));
        Refresh(*state);
        ++state->reset_count;
        ngx_command_tape::descriptor_native_resets.fetch_add(1,std::memory_order_relaxed);
        ResetRecording(*state,initial);
    }
    return result;
}
inline void TrackBarriers(State& state, UINT count, const D3D12_RESOURCE_BARRIER* barriers) {
    for(UINT i=0;i<count;++i) if(barriers[i].Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION && barriers[i].Flags!=D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY) {
        const auto& change=barriers[i].Transition;
        const auto [found,inserted]=change.Subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES?
            twinmeleon::d3d12_recording_resource_states::retain_all(state.resources,change.pResource):
            state.resources.try_emplace({change.pResource,change.Subresource});
        if(inserted){found->second.resource=Keep(change.pResource);found->second.subresource=change.Subresource;}
        found->second.state=change.StateAfter;
    }
}
#include "render_pass_tape.inl"
#include "native_only_command_snapshots.hpp"
#include "routing.generated.hpp"
inline void Refresh(State& state) {
    auto table=*reinterpret_cast<void***>(state.source.Get());
    if(table!=state.routed.data()) {
        state.original_table=table;
        state.original.assign(table,table+state.original.size());
        SetRoutes(state);
        InterlockedExchangePointer(reinterpret_cast<void**>(state.source.Get()),state.routed.data());
    }
}
template<class Interface> bool SameInterface(ID3D12GraphicsCommandList* source) {
    ComPtr<Interface> found;
    return SUCCEEDED(source->QueryInterface(IID_PPV_ARGS(&found))) && reinterpret_cast<void*>(found.Get())==source;
}
inline void Attach(ID3D12GraphicsCommandList* source) {
    if (!enabled) return;
    twinmeleon::downstream_replay::native_recording_resolver.store(ResolveCurrent,std::memory_order_release);
    std::scoped_lock lock(registry_mutex);
    if (registry.contains(source)) return;
    unsigned version=0;
    if (SameInterface<ID3D12GraphicsCommandList10>(source)) version=10;
    else if (SameInterface<ID3D12GraphicsCommandList9>(source)) version=9;
    else if (SameInterface<ID3D12GraphicsCommandList8>(source)) version=8;
    else if (SameInterface<ID3D12GraphicsCommandList7>(source)) version=7;
    else if (SameInterface<ID3D12GraphicsCommandList6>(source)) version=6;
    else if (SameInterface<ID3D12GraphicsCommandList5>(source)) version=5;
    else if (SameInterface<ID3D12GraphicsCommandList4>(source)) version=4;
    else if (SameInterface<ID3D12GraphicsCommandList3>(source)) version=3;
    else if (SameInterface<ID3D12GraphicsCommandList2>(source)) version=2;
    else if (SameInterface<ID3D12GraphicsCommandList1>(source)) version=1;
    auto state=std::make_shared<State>(); state->source=source;
    Check(source->GetDevice(IID_PPV_ARGS(&state->presentation_device)),"presentation recording device");
    state->rtv_increment=state->presentation_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    auto table=*reinterpret_cast<void***>(source);
    state->original_table=table; state->original.assign(table,table+version_slots[version]); SetRoutes(*state);
    registry.emplace(source,state);
    registry_generation.fetch_add(1,std::memory_order_release);
    InterlockedExchangePointer(reinterpret_cast<void**>(source),state->routed.data());
}
inline void CaptureReset(ID3D12GraphicsCommandList* source,ID3D12PipelineState* initial) {
    if(!enabled || !ngx_command_tape::Capturing() || twinmeleon::downstream_replay::public_observation_depth>1)return;
    // The core observer may see ReShade's facade. Route the underlying native
    // recording, just as the NGX entry does; the facade retains its own vtable.
    ComPtr<ID3D12GraphicsCommandList> unwrapped;
    const auto identity=source->QueryInterface(unwrapped_object,reinterpret_cast<void**>(unwrapped.GetAddressOf()));
    if(identity!=E_NOINTERFACE){Check(identity,"command capture native identity");source=unwrapped.Get();}
    Attach(source);auto state=Find(source);
    ngx_command_tape::descriptor_capture_resets.fetch_add(1,std::memory_order_relaxed);
    ResetRecording(*state,initial);
}
inline bool ResolveSubmittedState(ID3D12Resource* resource,UINT part,D3D12_RESOURCE_STATES* output,
    ngx_source_consumption::ReadPurpose purpose) {
    std::scoped_lock lock(resource_mutex);
    const auto found=twinmeleon::d3d12_recording_resource_states::resolve(submitted_states,resource,part,output);
    ngx_source_consumption::StateRead(resource,found?1u:0u,purpose);return found;
}
inline bool ResolveSubmittedState(ID3D12Resource* resource,UINT part,D3D12_RESOURCE_STATES* output) {
    return ResolveSubmittedState(resource,part,output,ngx_source_consumption::ReadPurpose::replay);
}
inline bool ResolveUniformSubmittedState(ID3D12Resource* resource,D3D12_RESOURCE_STATES* output) {
    std::scoped_lock lock(resource_mutex);
    const auto found=twinmeleon::d3d12_recording_resource_states::uniform(submitted_states,resource,output);
    ngx_source_consumption::StateRead(resource,found?1u:0u,ngx_source_consumption::ReadPurpose::replay);return found;
}
inline void Detach(ID3D12GraphicsCommandList* source) {
    if (!enabled) return;
    std::shared_ptr<State> retiring;
    {
        std::scoped_lock lock(registry_mutex);
        auto it=registry.find(source); if(it==registry.end()) return;
        InterlockedExchangePointer(reinterpret_cast<void**>(source),it->second->original_table);
        retiring=std::move(it->second);
        registry.erase(it);
        registry_generation.fetch_add(1,std::memory_order_release);
    }
    // Releasing a public recording can synchronously call destroy_command_list
    // and Detach again. Its COM lifetime must end outside the registry lock.
}
// Public GPU consumers retain the application's COM facade and GetDevice
// identity. Routing/submission tracks the native object owning that recording.
class NativeRecording {
    std::shared_ptr<State> parent, recorded;
    ID3D12GraphicsCommandList* target=nullptr;
public:
    explicit NativeRecording(std::shared_ptr<State> state):parent(std::move(state)) {
        target=Target(*parent);
        if(ngx_command_tape::Enabled())parent->tape->opaque=true;
        if(target==parent->source.Get())return;
        Attach(target);recorded=Find(target);
        recorded->presentation_alias=parent->segments.back().recording->presentation;
        recorded->presentation_targets=std::move(parent->presentation_targets);
        recorded->presentation_bind_version=parent->presentation_bind_version;
        {ngx_cost::Scope cost(ngx_cost::source_binding_copy);recorded->bindings=parent->bindings;}
        ngx_source_consumption::Clone(recorded->binding_consumption,parent->binding_consumption);
    }
    NativeRecording(const NativeRecording&)=delete;
    ~NativeRecording(){if(recorded)Detach(target);}
    ID3D12GraphicsCommandList* Get() const{return parent->segments.empty() || !parent->segments.back().application_list?target:parent->segments.back().application_list.Get();}
    void Finish(){
        if(!recorded)return;
        parent->bindings=std::move(recorded->bindings);
        PresentationRecording(*parent).merge(OriginalPresentation(*recorded));
        parent->presentation_targets=std::move(recorded->presentation_targets);
        parent->presentation_bind_version=recorded->presentation_bind_version;
        if(ngx_source_consumption::Enabled())parent->binding_consumption=std::move(recorded->binding_consumption);
        parent->resources=std::move(recorded->resources);
        parent->observation_writes=std::move(recorded->observation_writes);
        parent->queries=std::move(recorded->queries);
        parent->render_pass=recorded->render_pass;
        parent->untracked_binding=recorded->untracked_binding;
        Detach(target);recorded.reset();
    }
};
inline void Split(ID3D12GraphicsCommandList* source, unsigned long long evaluation) {
    auto state=Find(source);
    if(twmn_diagnostics::Detailed()) report("route_state",",\"evaluation\":"+std::to_string(evaluation)+",\"bindings\":"+std::to_string(state->bindings.size())+",\"resets_seen\":"+std::to_string(state->reset_count)+",\"table_still_routed\":"+(*reinterpret_cast<void***>(source)==state->routed.data() ? "true" : "false"));
    if(route_only) return;
    // Concrete D3D12 contracts: an open render pass/query cannot be silently severed.
    if(state->render_pass || !state->queries.empty() || state->untracked_binding)
        throw std::runtime_error(std::string("Cannot split current recording scope: ")+(state->untracked_binding ? state->untracked_binding : state->render_pass ? "render pass" : "query"));
    ComPtr<ID3D12Device> device; Check(source->GetDevice(IID_PPV_ARGS(&device)),"continuation GetDevice");
    Segment next; next.evaluation=evaluation; next.prefix_observations=std::move(state->observation_writes);next.prefix_tape=state->tape;
    for(const auto& [key,item]:state->resources) next.prefix_states.push_back(item);
    next.recording=AcquireRecording(*state,device.Get(),source->GetType());
    next.allocator=next.recording->allocator;next.application_list=next.recording->application_list;next.list=next.recording->list;
    if(separate_submit) for(const auto& [key,item]:state->resources) {
        const auto desc=item.resource->GetDesc();
        if(item.state!=D3D12_RESOURCE_STATE_COMMON && (desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER || (desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS))) {
            D3D12_RESOURCE_BARRIER restore{}; restore.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            restore.Transition={item.resource.Get(),item.subresource,D3D12_RESOURCE_STATE_COMMON,item.state}; next.list->ResourceBarrier(1,&restore);
        }
    }
    if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed))tap->alias(Target(*state),next.list.Get());
    ngx_source_consumption::Restore(state->binding_consumption,state->bindings.size());
    {ngx_cost::Scope cost(ngx_cost::source_binding_restore);for(const auto& binding:state->bindings) binding(next.list.Get());}
    auto current=Target(*state);
    const auto closed=current==source ? reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*)>(state->original[9])(source) : current->Close();
    Check(closed,"continuation prefix Close");
    if(current==source) Refresh(*state);
    state->resources.clear();
    state->segments.push_back(std::move(next)); ++state->split_count;
    state->tape=std::make_shared<ngx_command_tape::Tape>();
    if(ngx_command_tape::Capturing())for(const auto& binding:state->bindings)state->tape->operations.emplace_back(binding);
    if(twmn_diagnostics::Detailed()) report("split",",\"evaluation\":"+std::to_string(evaluation)+",\"list\":"+std::to_string(reinterpret_cast<uintptr_t>(source))+",\"bindings\":"+std::to_string(state->bindings.size())+",\"segments\":"+std::to_string(state->segments.size()));
}
using Execute = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList*const*);
inline Execute original_execute = nullptr;
using QueueSync = HRESULT(STDMETHODCALLTYPE*)(ID3D12CommandQueue*,ID3D12Fence*,UINT64);
inline QueueSync original_signal=nullptr,original_wait=nullptr;
inline constexpr GUID presentation_release_key{0x765a8afd,0x00e9,0x4b32,{0x9f,0x73,0x28,0xaa,0x94,0xeb,0xe2,0x1a}};
inline HRESULT STDMETHODCALLTYPE SignalPresentation(ID3D12CommandQueue* queue,ID3D12Fence* fence,UINT64 value) {
    const auto release=ngx_presentation_frame::frames.release(reinterpret_cast<uint64_t>(queue),value);
    const auto result=original_signal(queue,fence,value);
    // Store the snapshot on the fence itself so a recycled pointer cannot inherit it.
    if(SUCCEEDED(result) && release)fence->SetPrivateData(presentation_release_key,sizeof(*release),&*release);
    return result;
}
inline HRESULT STDMETHODCALLTYPE WaitPresentation(ID3D12CommandQueue* queue,ID3D12Fence* fence,UINT64 value) {
    const auto result=original_wait(queue,fence,value);
    if(SUCCEEDED(result) && ngx_presentation_frame::frames.observes_handoffs()) {
        ngx_presentation_frame::Release release;
        UINT size=sizeof(release);
        const auto identity=reinterpret_cast<uint64_t>(queue);
        if(SUCCEEDED(fence->GetPrivateData(presentation_release_key,&size,&release)) && size==sizeof(release) &&
           ngx_presentation_frame::frames.acquire(identity,value,release) && twmn_diagnostics::Detailed())
            report("presentation_frame_handoff",",\"queue\":"+std::to_string(identity)+",\"source_queue\":"+std::to_string(release.queue)+
                ",\"fence_value\":"+std::to_string(value)+",\"transport_sequence\":"+std::to_string(release.frame.sequence));
    }
    return result;
}
struct ApplicationSubmission {
    ID3D12CommandQueue *queue,*native_queue;
    std::unordered_map<ID3D12CommandList*,ID3D12CommandList*> lists;
};
inline thread_local ApplicationSubmission* application_submission=nullptr;
class ApplicationSubmissionScope {
    ApplicationSubmission value;
    ApplicationSubmission* previous;
public:
    ApplicationSubmissionScope(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList*const* lists):value{queue,queue,{}},previous(application_submission) {
        ComPtr<ID3D12CommandQueue> native_queue;
        const auto unwrapped=queue->QueryInterface(unwrapped_object,reinterpret_cast<void**>(native_queue.GetAddressOf()));
        if(unwrapped!=E_NOINTERFACE){Check(unwrapped,"application queue identity");value.native_queue=native_queue.Get();}
        for(UINT i=0;i<count;++i) {
            ComPtr<ID3D12CommandList> native;
            const auto result=lists[i]->QueryInterface(unwrapped_object,reinterpret_cast<void**>(native.GetAddressOf()));
            if(result==E_NOINTERFACE)value.lists[lists[i]]=lists[i];
            else {Check(result,"application command list identity");value.lists[native.Get()]=lists[i];}
        }
        application_submission=&value;
    }
    ~ApplicationSubmissionScope(){application_submission=previous;}
};
inline thread_local bool internal_submission=false;
inline void STDMETHODCALLTYPE SubmitObserved(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList*const* lists){
    twinmeleon::frame_timeline::Scope timeline("source_submit",count,reinterpret_cast<uint64_t>(queue));
    struct Scope {bool previous=internal_submission;Scope(){internal_submission=true;}~Scope(){internal_submission=previous;}} scope;
    // Plugin-owned recordings retain their public list/queue identity. Private
    // Twmn copy lists have no facade and continue through the native queue.
    if(application_submission && application_submission->native_queue==queue) {
        std::vector<ID3D12CommandList*> public_lists;public_lists.reserve(count);
        for(UINT i=0;i<count;++i){const auto found=application_submission->lists.find(lists[i]);if(found==application_submission->lists.end())break;public_lists.push_back(found->second);}
        if(public_lists.size()==count){application_submission->queue->ExecuteCommandLists(count,public_lists.data());return;}
    }
    queue->ExecuteCommandLists(count,lists);
}
struct Retirement { UINT64 value; std::vector<Segment> segments; std::vector<std::shared_ptr<RecordingObjects>> seed_initializers,private_commands; };
struct QueueState { std::mutex mutex; ComPtr<ID3D12CommandQueue> queue; ComPtr<ID3D12Fence> fence; UINT64 value=0; std::vector<Retirement> pending; };
inline std::mutex retirement_mutex;
inline std::unordered_map<ID3D12CommandQueue*, QueueState> queues;
#include "deferred_command_submission.inl"
inline std::string EvaluationFields(const std::vector<Segment>& segments) {
    std::string text=",\"evaluations\":[";
    for(size_t i=0;i<segments.size();++i) { if(i) text+=','; text+=std::to_string(segments[i].evaluation); }
    return text+']';
}
inline void CommitList(ID3D12CommandQueue* queue,ID3D12CommandList* command) {
    ngx_cost::Scope cost(ngx_cost::source_commit_list);
    std::scoped_lock lock(registry_mutex);
    ngx_cost::Scope locked_cost(ngx_cost::source_commit_list_locked);
    ngx_cost::Scope lookup_cost(ngx_cost::source_commit_lookup);
    size_t scanned_states=0,scanned_segments=0;
    for(const auto& [source,state]:registry) {
        ++scanned_states;
        if(command==source) { ngx_source_consumption::Lookup(scanned_states,scanned_segments);lookup_cost.Stop();ngx_observation_copy::Submitted(queue,state->segments.empty()?state->observation_writes:state->segments.front().prefix_observations);
            ngx_presentation_frame::frames.submitted(reinterpret_cast<uint64_t>(queue),OriginalPresentation(*state).writes);
            if(!state->segments.empty()) CommitStates(state->segments.front().prefix_states);
            else { ngx_cost::Scope snapshot_cost(ngx_cost::source_commit_snapshot);std::vector<ResourceState> items; for(const auto& [key,item]:state->resources) items.push_back(item);snapshot_cost.Stop(); CommitStates(items); }
            return;
        }
        for(size_t i=0;i<state->segments.size();++i) {++scanned_segments;if(command==state->segments[i].list.Get()) { ngx_source_consumption::Lookup(scanned_states,scanned_segments);lookup_cost.Stop();ngx_observation_copy::Submitted(queue,i+1<state->segments.size()?state->segments[i+1].prefix_observations:state->observation_writes);
            ngx_presentation_frame::frames.submitted(reinterpret_cast<uint64_t>(queue),state->segments[i].recording->presentation->writes);
            if(i+1<state->segments.size()) CommitStates(state->segments[i+1].prefix_states);
            else { ngx_cost::Scope snapshot_cost(ngx_cost::source_commit_snapshot);std::vector<ResourceState> items; for(const auto& [key,item]:state->resources) items.push_back(item);snapshot_cost.Stop(); CommitStates(items); }
            return;
        }}
    }
    ngx_source_consumption::Lookup(scanned_states,scanned_segments);
}
inline void ReportDred(ID3D12Device* device) {
    if(!device || SUCCEEDED(device->GetDeviceRemovedReason()))return;
    ComPtr<ID3D12DeviceRemovedExtendedData1> dred;
    if(FAILED(device->QueryInterface(IID_PPV_ARGS(&dred))))return;
    D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT1 crumbs{};
    if(SUCCEEDED(dred->GetAutoBreadcrumbsOutput1(&crumbs)))for(auto* node=crumbs.pHeadAutoBreadcrumbNode;node;node=node->pNext) {
        const auto done=node->pLastBreadcrumbValue?*node->pLastBreadcrumbValue:0;
        std::string operations="[";const auto start=done>4?done-4:0;
        for(UINT i=start;i<std::min(node->BreadcrumbCount,done+5);++i){if(i!=start)operations+=',';operations+=std::to_string(node->pCommandHistory[i]);}
        report("device_removed_breadcrumb",",\"list\":"+std::to_string(reinterpret_cast<uintptr_t>(node->pCommandList))+
            ",\"queue\":"+std::to_string(reinterpret_cast<uintptr_t>(node->pCommandQueue))+",\"completed\":"+std::to_string(done)+
            ",\"total\":"+std::to_string(node->BreadcrumbCount)+",\"history_start\":"+std::to_string(start)+",\"operations\":"+operations+"]");
    }
    D3D12_DRED_PAGE_FAULT_OUTPUT1 fault{};
    if(SUCCEEDED(dred->GetPageFaultAllocationOutput1(&fault))) {
        report("device_removed_page_fault",",\"address\":"+std::to_string(fault.PageFaultVA));
        for(unsigned retired=0;retired<2;++retired)for(auto* node=retired?fault.pHeadRecentFreedAllocationNode:fault.pHeadExistingAllocationNode;node;node=node->pNext)
            report("device_removed_allocation",",\"retired\":"+std::string(retired?"true":"false")+
                ",\"object\":"+std::to_string(reinterpret_cast<uintptr_t>(node->pObject))+",\"type\":"+std::to_string(node->AllocationType));
    }
}
inline void Retire() {
    std::vector<std::pair<ID3D12CommandQueue*,QueueState*>> snapshot;
    { std::scoped_lock lock(retirement_mutex); for(auto& [pointer,queue]:queues) snapshot.emplace_back(pointer,&queue); }
    for(auto& [pointer,entry]:snapshot) {
        auto& queue=*entry; std::scoped_lock lock(queue.mutex);
        if(!queue.fence) continue;
        const auto complete=queue.fence->GetCompletedValue();
        if(complete==UINT64_MAX) {
            ComPtr<ID3D12Device> device; queue.queue->GetDevice(IID_PPV_ARGS(&device));
            ReportDred(device.Get());
            report("observer_error",",\"operation\":\"continuation device removed\",\"hresult\":"+std::to_string(device?static_cast<unsigned>(device->GetDeviceRemovedReason()):0)); continue;
        }
        std::erase_if(queue.pending,[&](const Retirement& item){ if(item.value>complete) return false; report("retired",",\"queue\":"+std::to_string(reinterpret_cast<uintptr_t>(pointer))+",\"fence_value\":"+std::to_string(item.value)+",\"segments\":"+std::to_string(item.segments.size())+EvaluationFields(item.segments)); return true; });
    }
}
#include "swapchain_recording_retirement.hpp"
inline void STDMETHODCALLTYPE ExecuteSplit(ID3D12CommandQueue* queue, UINT count, ID3D12CommandList*const* lists) {
    twinmeleon::frame_timeline::Scope timeline("source_execute",count,reinterpret_cast<uint64_t>(queue));
    twmn_gpu_shutdown::Submitted(queue,count);
    if(internal_submission){original_execute(queue,count,lists);return;}
    // D3D11On12 may submit ordinary compositor work on an internal worker
    // while its caller holds the source lifecycle lock and waits for Signal.
    // Only NGX segments require that lock. Preserve state observation for
    // unrelated lists, but never route them through host lifecycle retirement.
    bool segmented=false;
    { std::scoped_lock lock(registry_mutex);
        for(UINT i=0;i<count;++i) {const auto found=registry.find(reinterpret_cast<ID3D12GraphicsCommandList*>(lists[i]));if(found!=registry.end() && !found->second->segments.empty()){segmented=true;break;}}
    }
    if(!segmented) {
        if(ngx_command_tape::Enabled() && !twinmeleon::downstream_replay::public_observation_depth)SubmitPlainDeferred(queue,count,lists);
        else {for(UINT i=0;i<count;++i)CommitList(queue,lists[i]);original_execute(queue,count,lists);}
        return;
    }
    std::scoped_lock submission_lock(submission_mutex);
    std::vector<ID3D12CommandList*> expanded;
    Retirement retired{};
    {
        std::scoped_lock lock(registry_mutex);
        for(UINT i=0;i<count;++i) {
            expanded.push_back(lists[i]);
            auto it=registry.find(reinterpret_cast<ID3D12GraphicsCommandList*>(lists[i]));
            if(it==registry.end()) continue;
            for(const auto& segment:it->second->segments) { expanded.push_back(segment.list.Get()); retired.segments.push_back(segment); }
        }
    }
    QueueState* entry;
    { std::scoped_lock lock(retirement_mutex); entry=&queues[queue]; entry->queue=queue; }
    auto& state=*entry; std::scoped_lock queue_lock(state.mutex);
    if(retired.segments.empty()) { for(UINT i=0;i<count;++i) CommitList(queue,lists[i]); original_execute(queue,count,lists); return; }
    if(!state.fence) {
        state.queue=queue; ComPtr<ID3D12Device> device;
        Check(queue->GetDevice(IID_PPV_ARGS(&device)),"retirement GetDevice");
        Check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.fence)),"retirement fence");
    }
    if(application_submission)for(const auto& segment:retired.segments)if(segment.application_list)application_submission->lists[segment.list.Get()]=segment.application_list.Get();
    if(separate_submit) {
        std::vector<ID3D12CommandList*> batch;
        for(auto command:expanded) {
            const auto segment=std::find_if(retired.segments.begin(),retired.segments.end(),[&](const Segment& value){return value.list.Get()==command;});
            if(segment!=retired.segments.end()) {
                SubmitObserved(queue,static_cast<UINT>(batch.size()),batch.data()); batch.clear();
                const auto value=++state.value; Check(queue->Signal(state.fence.Get(),value),"prefix ready Signal");
                if(twmn_diagnostics::Detailed()) report("prefix_submit",",\"queue\":"+std::to_string(reinterpret_cast<uintptr_t>(queue))+",\"evaluation\":"+std::to_string(segment->evaluation)+",\"capture_inputs\":"+(segment->capture_inputs?"true":"false")+",\"fence_value\":"+std::to_string(value));
                ReportBoundaryStates(*segment);
                if(!segment->capture_inputs)if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);tap && tap->activate_source)tap->activate_source(segment->evaluation);
                if(boundary) boundary(queue,state.fence.Get(),value,*segment);
                // Host retirement does not cancel already-recorded game tails.
                // Their private images still need the actual native NGX output.
                const auto* replay=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
                if(!segment->capture_inputs && segment->inputs[3] && replay && replay->seed_pending && replay->seed_pending(segment->evaluation)) {
                    const auto states=States(segment->inputs[3].Get());std::optional<D3D12_RESOURCE_STATES> before;
                    for(const auto& item:states)if(item.subresource==0 || (item.subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES && !before))before=item.state;
                    if(!before)throw std::runtime_error("Pending downstream seed has no submitted native state");
                    auto copy=std::make_shared<RecordingObjects>();ComPtr<ID3D12Device> device;Check(queue->GetDevice(IID_PPV_ARGS(&device)),"pending seed device");
                    Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&copy->allocator)),"pending seed allocator");
                    Check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,copy->allocator.Get(),nullptr,IID_PPV_ARGS(&copy->list)),"pending seed list");
                    replay->resolve_seed(copy->list.Get(),segment->inputs[3].Get(),segment->evaluation,*before);
                    Check(copy->list->Close(),"pending seed close");ID3D12CommandList* initialization[]={copy->list.Get()};SubmitObserved(queue,1,initialization);
                    retired.seed_initializers.push_back(std::move(copy));
                    report("downstream_seed_without_host_return",",\"evaluation\":"+std::to_string(segment->evaluation));
                }
            }
            auto prepared=ngx_command_tape::Enabled()?CompileDeferred(queue,command):nullptr;
            CommitList(queue,command);
            if(prepared){batch.push_back(prepared->list.Get());retired.private_commands.push_back(std::move(prepared));}
            else batch.push_back(command);
        }
        if(!batch.empty()) SubmitObserved(queue,static_cast<UINT>(batch.size()),batch.data());
    } else {
        // Original batch preserves the application's queue waits without an added decay boundary.
        for(auto command:expanded) CommitList(queue,command);
        SubmitObserved(queue,static_cast<UINT>(expanded.size()),expanded.data());
    }
    retired.value=++state.value;
    Check(queue->Signal(state.fence.Get(),retired.value),"retirement Signal");
    if(twmn_diagnostics::Detailed()) report("expanded_submit",",\"queue\":"+std::to_string(reinterpret_cast<uintptr_t>(queue))+",\"original_lists\":"+std::to_string(count)+",\"submitted_lists\":"+std::to_string(expanded.size())+",\"segments\":"+std::to_string(retired.segments.size())+",\"fence_value\":"+std::to_string(retired.value)+EvaluationFields(retired.segments));
    state.pending.push_back(std::move(retired));
}
}
