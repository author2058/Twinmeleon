#pragma once
#include "host_contract.hpp"
#include "observation_copy_source.hpp"
#include <map>
#include <algorithm>
#include <mutex>
#include <functional>
#include <MinHook.h>

namespace ngx_resources {
using namespace ngx_host;
inline std::wstring Suffix(unsigned long long id,const wchar_t* part) { return L"resource-"+std::to_wstring(id)+L"-"+part; }
inline D3D12_RESOURCE_DESC SharedDesc(D3D12_RESOURCE_DESC desc) {
    desc.Flags=desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER?D3D12_RESOURCE_FLAG_NONE:D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
    return desc;
}
inline void Validate(ID3D12Device* device,const D3D12_RESOURCE_DESC& desc) {
    if(desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER) return;
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.MipLevels!=1 || desc.DepthOrArraySize!=1 || desc.SampleDesc.Count!=1 || (desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) throw std::runtime_error("Additional NGX resource requires a buffer or single-subresource non-MSAA non-depth texture");
    D3D12_FEATURE_DATA_FORMAT_INFO info{desc.Format,0}; Check(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_INFO,&info,sizeof(info)),"NGX additional resource plane info");
    if(info.PlaneCount!=1) throw std::runtime_error("Additional NGX resource has multiple planes");
}
inline void Change(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
    if(before!=after) { const auto barrier=Transition(resource,before,after,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES); list->ResourceBarrier(1,&barrier); }
}
inline void CopyBaseImage(ID3D12GraphicsCommandList* list,ID3D12Resource* source,D3D12_RESOURCE_STATES source_state,
    ID3D12Resource* destination,D3D12_RESOURCE_STATES destination_state) {
    D3D12_RESOURCE_BARRIER barriers[2]{};UINT count=0;
    if(source_state!=D3D12_RESOURCE_STATE_COPY_SOURCE)barriers[count++]=Transition(source,source_state,D3D12_RESOURCE_STATE_COPY_SOURCE,0);
    if(destination_state!=D3D12_RESOURCE_STATE_COPY_DEST)barriers[count++]=Transition(destination,destination_state,D3D12_RESOURCE_STATE_COPY_DEST,0);
    if(count)list->ResourceBarrier(count,barriers);
    D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=source;to.pResource=destination;
    from.Type=to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
    for(UINT i=0;i<count;++i)std::swap(barriers[i].Transition.StateBefore,barriers[i].Transition.StateAfter);
    if(count)list->ResourceBarrier(count,barriers);
}
struct Source {
    std::wstring scope;
    struct Entry { unsigned long long id=0,identity=0; ComPtr<ID3D12Resource> original,snapshot; HANDLE handle=nullptr; std::array<ComPtr<ID3D12Resource>,2> returns; };
    std::map<std::pair<ID3D12Resource*,bool>,Entry> entries;
    unsigned long long next_id=0;
    ~Source() { for(auto& [key,e]:entries) if(e.handle) CloseHandle(e.handle); }
    template<class State> void CopyInputs(ID3D12Device* device,ID3D12GraphicsCommandList* list,unsigned pid,std::span<const ComPtr<ID3D12Resource>> objects,ngx_parameters::Frame& frame,State state,std::span<const ComPtr<ID3D12Resource>> observations={}) {
        frame.resources.clear();
        auto copy=[&](const auto& object,bool observation) {
            auto resource=object.Get(); const auto desc=observation?ngx_observation_copy::Description(resource):resource->GetDesc(); Validate(device,desc);
            D3D12_HEAP_PROPERTIES heap{}; D3D12_HEAP_FLAGS flags{}; Check(resource->GetHeapProperties(&heap,&flags),"NGX additional resource heap");
            if(heap.Type!=D3D12_HEAP_TYPE_DEFAULT) throw std::runtime_error("Additional NGX read/write resource requires a default GPU heap");
            const auto identity=observation?ObservationIdentity(resource):0;
            const auto key=std::make_pair(resource,observation);
            auto previous=entries.find(key);
            if(previous!=entries.end() && previous->second.identity!=identity) {if(previous->second.handle)CloseHandle(previous->second.handle);entries.erase(previous);}
            auto [found,inserted]=entries.try_emplace(key); auto& e=found->second;
            if(inserted) { e.id=++next_id;e.identity=identity;if(!observation)e.original=resource; e.snapshot=Texture(device,SharedDesc(desc),true,D3D12_RESOURCE_STATE_COMMON); e.handle=Share(device,e.snapshot.Get(),pid,(scope+Suffix(e.id,L"input")).c_str()); }
            if(inserted && observation)ngx_observation_audit::SourceBinding(resource,e.id,scope);
            const auto before=observation && ngx_observation_copy::IsSnapshot(resource)?D3D12_RESOURCE_STATE_COMMON:state(resource); frame.resources.push_back({e.id,desc,before,observation});
            Change(list,resource,before,D3D12_RESOURCE_STATE_COPY_SOURCE); list->CopyResource(e.snapshot.Get(),resource); Change(list,resource,D3D12_RESOURCE_STATE_COPY_SOURCE,before);
        };
        for(const auto& object:objects)copy(object,false);
        ngx_cost::Scope observation_cost(ngx_cost::source_observation_transfer,!observations.empty());
        for(const auto& object:observations)copy(object,true);
    }
    void CopyReturns(ID3D12Device* device,ID3D12GraphicsCommandList* list,unsigned pid,unsigned lane,const ngx_parameters::Frame& frame,unsigned sequence,const LaneOutput& result) {
        if(result.additional_return_sequence!=sequence)return;
        for(const auto& r:frame.resources) {
            if(r.observation)continue;
            auto found=std::find_if(entries.begin(),entries.end(),[&](const auto& item){return item.second.id==r.id;});
            if(found==entries.end()) throw std::runtime_error("NGX additional source resource identity disappeared"); auto& e=found->second;
            if(!e.returns[lane]) e.returns[lane]=Open<ID3D12Resource>(device,pid,LaneSuffix(lane,(scope+Suffix(r.id,L"return")).c_str()).c_str());
            Change(list,e.original.Get(),r.state,D3D12_RESOURCE_STATE_COPY_DEST); list->CopyResource(e.original.Get(),e.returns[lane].Get()); Change(list,e.original.Get(),D3D12_RESOURCE_STATE_COPY_DEST,r.state);
        }
    }
    void Retire(const ngx_parameters::Frame& frame,bool parameter_snapshot=true) {
        // Scene packets carry no NGX resource snapshot. Only a completed NGX
        // snapshot can retire its missing entries, including an empty snapshot.
        if(!parameter_snapshot)return;
        for(auto i=entries.begin();i!=entries.end();) {
            if(std::any_of(frame.resources.begin(),frame.resources.end(),[&](const auto& r){return r.id==i->second.id;})) { ++i; continue; }
            if(i->second.handle) CloseHandle(i->second.handle); i=entries.erase(i);
        }
    }
};

// Observe the public COM ResourceBarrier method, not provider names or binary RVAs.
// A proxy and native implementation may call each other: record the outer call once.
struct Barriers {
    using Function=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,const D3D12_RESOURCE_BARRIER*);
    inline static Function originals[2]{};
    inline static Barriers* owner=nullptr;
    inline static thread_local unsigned nesting=0;
    std::map<ID3D12Resource*,D3D12_RESOURCE_STATES> states;
    std::recursive_mutex mutex;
    std::string error;
    std::vector<void*> hooks;
    bool active=false;
    ComPtr<ID3D12Device> native_device; ComPtr<ID3D12CommandAllocator> native_allocator; ComPtr<ID3D12GraphicsCommandList> native_list;
    template<unsigned Index> static void STDMETHODCALLTYPE Call(ID3D12GraphicsCommandList* list,UINT count,const D3D12_RESOURCE_BARRIER* barriers) {
        const bool outer=nesting++==0; originals[Index](list,count,barriers); --nesting;
        if(outer && owner) owner->Record(count,barriers);
    }
    void Record(UINT count,const D3D12_RESOURCE_BARRIER* barriers) {
        std::scoped_lock lock(mutex); if(!active) return;
        for(UINT i=0;i<count;++i) {
            const auto& b=barriers[i]; if(b.Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION) continue;
            const auto found=states.find(b.Transition.pResource); if(found==states.end()) continue;
            if(b.Flags!=D3D12_RESOURCE_BARRIER_FLAG_NONE) { error="Additional NGX resource uses a split transition barrier"; continue; }
            if(b.Transition.Subresource!=0 && b.Transition.Subresource!=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) { error="Additional NGX resource transition has an unsupported subresource"; continue; }
            found->second=b.Transition.StateAfter;
        }
    }
    void Install(ID3D12GraphicsCommandList* api_list,IDXGIAdapter* adapter,ID3D12GraphicsCommandList* native_reference) {
        if(!hooks.empty()) return;
        if(native_reference) native_list=native_reference;
        else {
            Check(D3D12CreateDevice(adapter,D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&native_device)),"NGX resource barrier native device");
            Check(native_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&native_allocator)),"NGX resource barrier allocator");
            Check(native_device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,native_allocator.Get(),nullptr,IID_PPV_ARGS(&native_list)),"NGX resource barrier list");
        }
        const auto initialized=MH_Initialize(); if(initialized!=MH_OK && initialized!=MH_ERROR_ALREADY_INITIALIZED) throw std::runtime_error("NGX resource barrier hook initialization failed");
        void* targets[]={(*reinterpret_cast<void***>(api_list))[26],(*reinterpret_cast<void***>(native_list.Get()))[26]};
        owner=this;
        for(unsigned i=0;i<2;++i) {
            if(i && targets[1]==targets[0]) continue;
            const auto replacement=i?reinterpret_cast<void*>(&Call<1>):reinterpret_cast<void*>(&Call<0>);
            const auto created=MH_CreateHook(targets[i],replacement,reinterpret_cast<void**>(&originals[i]));
            if(created!=MH_OK) throw std::runtime_error("NGX resource barrier hook creation failed status="+std::to_string(created));
            hooks.push_back(targets[i]); const auto enabled=MH_EnableHook(targets[i]); if(enabled!=MH_OK) throw std::runtime_error("NGX resource barrier hook enable failed status="+std::to_string(enabled));
        }
        if(!native_reference) { native_list.Reset(); native_allocator.Reset(); native_device.Reset(); }
    }
    ~Barriers() { active=false; owner=nullptr; for(auto target:hooks) { MH_DisableHook(target); MH_RemoveHook(target); } }
};
struct Host {
    std::wstring scope;bool interop=false;
    struct Entry { ComPtr<ID3D12Resource> input,local,output; HANDLE handle=nullptr; };
    std::map<unsigned long long,Entry> entries;
    Barriers barriers;
    ComPtr<ID3D12Fence> evaluated;
    HANDLE evaluated_event=nullptr;
    UINT64 evaluations=0;
    ~Host() { for(auto& [id,e]:entries) if(e.handle) CloseHandle(e.handle); if(evaluated_event)CloseHandle(evaluated_event); }
    void CopyInputs(ID3D12Device* device,IDXGIAdapter* adapter,ID3D12GraphicsCommandList* list,ID3D12GraphicsCommandList* api_list,unsigned pid,unsigned lane,const ngx_parameters::Frame& frame,std::vector<ID3D12Resource*>& parameters,ID3D12GraphicsCommandList* native_reference=nullptr) {
        if(!interop && !frame.resources.empty()) barriers.Install(api_list,adapter,native_reference);
        std::scoped_lock lock(barriers.mutex); barriers.active=false; barriers.states.clear(); barriers.error.clear();
        for(const auto& r:frame.resources) {
            Validate(device,r.desc); auto [found,inserted]=entries.try_emplace(r.id); auto& e=found->second;
            if(inserted) {
                e.input=Open<ID3D12Resource>(device,pid,(scope+Suffix(r.id,L"input")).c_str()); auto local_desc=r.desc;if(interop && local_desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D)local_desc.Flags|=D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;e.local=Texture(device,local_desc,interop,D3D12_RESOURCE_STATE_COMMON);
                if(r.observation)ngx_observation_audit::HostBinding(e.local.Get(),r.id,scope);
                if(!r.observation) {e.output=Texture(device,SharedDesc(r.desc),true,D3D12_RESOURCE_STATE_COMMON);
                    e.handle=Share(device,e.output.Get(),pid,LaneSuffix(lane,(scope+Suffix(r.id,L"return")).c_str()).c_str());}
            }
            Change(list,e.local.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST); list->CopyResource(e.local.Get(),e.input.Get()); Change(list,e.local.Get(),D3D12_RESOURCE_STATE_COPY_DEST,interop?D3D12_RESOURCE_STATE_COMMON:r.state);
            barriers.states[e.local.Get()]=interop?D3D12_RESOURCE_STATE_COMMON:r.state; if(!r.observation)parameters.push_back(e.local.Get());
        }
        barriers.active=true;
    }
    void FinishEvaluation(ID3D12Device* device,ID3D12CommandQueue* queue,ID3D12GraphicsCommandList* list,ID3D12CommandAllocator* allocator,const ngx_parameters::Frame& frame,UINT64 deadline) {
        if(frame.resources.empty()) { std::scoped_lock lock(barriers.mutex); barriers.active=false; return; }
        { std::scoped_lock lock(barriers.mutex); barriers.active=false; if(!barriers.error.empty())throw std::runtime_error(barriers.error); }
        // Read-only buffer observations have no return copy. Buffers decay to
        // COMMON at the caller's existing ExecuteCommandLists boundary, so the
        // normal frame completion fence also covers them. Do not insert a
        // second submission/CPU wait merely because observations are present.
        if(std::all_of(frame.resources.begin(),frame.resources.end(),[](const auto& r){
            return r.observation && r.desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER;
        })) return;
        if(!evaluated) { Check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&evaluated)),"NGX additional evaluation fence"); evaluated_event=CreateEventW(nullptr,FALSE,FALSE,nullptr); if(!evaluated_event)throw std::runtime_error("NGX additional evaluation event failed"); }
        Check(list->Close(),"NGX additional evaluation close"); ID3D12CommandList* lists[]={list}; queue->ExecuteCommandLists(1,lists); Check(queue->Signal(evaluated.Get(),++evaluations),"NGX additional evaluation signal"); WaitFence(evaluated.Get(),evaluations,evaluated_event,deadline);
        Check(allocator->Reset(),"NGX additional return allocator reset"); Check(list->Reset(allocator,nullptr),"NGX additional return list reset");
        std::scoped_lock lock(barriers.mutex); barriers.active=false;
        for(const auto& r:frame.resources) {
            auto& e=entries.at(r.id);
            const auto decays=r.desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER || (r.desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS);
            const auto state=decays?D3D12_RESOURCE_STATE_COMMON:barriers.states.at(e.local.Get());
            if(r.observation) {Change(list,e.local.Get(),state,D3D12_RESOURCE_STATE_COMMON);continue;}
            Change(list,e.local.Get(),state,D3D12_RESOURCE_STATE_COPY_SOURCE); list->CopyResource(e.output.Get(),e.local.Get()); Change(list,e.local.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON);
        }
    }
    void Retire(const ngx_parameters::Frame& frame,const std::function<void(ID3D12Resource*)>& retire_view={}) {
        for(auto i=entries.begin();i!=entries.end();) {
            if(std::any_of(frame.resources.begin(),frame.resources.end(),[&](const auto& r){return r.id==i->first;})) { ++i; continue; }
            if(retire_view)retire_view(i->second.local.Get());
            if(i->second.handle) CloseHandle(i->second.handle); i=entries.erase(i);
        }
    }
};
}
