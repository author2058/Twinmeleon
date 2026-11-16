#pragma once
#include "observation_resources.hpp"
#include "observation_diagnostics.hpp"
#include "../../../src/diagnostics/dual_nr_cost_probe.hpp"
#include <wrl/client.h>
#include <map>
#include <memory>
#include <vector>
#include <algorithm>
#include <string>

namespace ngx_observation_copy {
using Microsoft::WRL::ComPtr;
inline bool enabled=false; // Explicit experiment until public-copy coverage is verified.
// This candidate samples public buffer-copy source reads and destination writes. It does not infer UAV
// dispatch writes, shader bindings, or a provider's private exposure selection.
struct Entry {
    unsigned long long id=0;
    D3D12_RESOURCE_DESC description{};
    ComPtr<ID3D12Resource> snapshot;
    ID3D12CommandQueue* submitted_queue=nullptr;
    unsigned long long recorded_copies=0,submitted_copies=0;
    std::mutex mutex;
};
using Reference=std::shared_ptr<Entry>;
struct Registry {
    std::mutex mutex;
    std::map<ID3D12Resource*,std::weak_ptr<Entry>> entries;
    std::vector<Reference> retired;
    unsigned long long next=0;
};
inline Registry registry;
inline std::atomic<unsigned long long> allocations{},copies{},copy_bytes{},created_eight{};
inline constexpr GUID lifetime_key={0xc49ba126,0xc883,0x42dd,{0xb5,0x7d,0x6b,0x74,0x28,0x1b,0x58,0x9e}};
inline constexpr GUID description_key={0x87f42dd6,0x6579,0x47bb,{0x8a,0xfa,0x46,0x4a,0x77,0x9b,0x90,0x7f}};
inline void Check(HRESULT result,const char* operation) {
    if(FAILED(result))throw std::runtime_error(std::string(operation)+" HRESULT="+std::to_string(static_cast<unsigned>(result)));
}
// The game object owns this token; the token owns only a Twmn snapshot. No
// back-reference AddRef keeps the game object alive or resurrects a weak COM pointer.
class Lifetime final:public IUnknown {
    std::atomic<ULONG> references{1};
    ID3D12Resource* key;
    Reference entry;
public:
    Lifetime(ID3D12Resource* resource,Reference value):key(resource),entry(std::move(value)){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** output) override {
        if(!output)return E_POINTER;*output=nullptr;
        if(iid!=__uuidof(IUnknown))return E_NOINTERFACE;
        *output=static_cast<IUnknown*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return ++references;}
    ULONG STDMETHODCALLTYPE Release() override {
        const auto count=--references;
        if(!count){
            {std::scoped_lock lock(registry.mutex);
                const auto found=registry.entries.find(key);
                if(found!=registry.entries.end() && found->second.lock()==entry){
                    std::scoped_lock entry_lock(entry->mutex);
                    // An abandoned recording has no final GPU update to publish.
                    if(entry->snapshot && entry->submitted_copies)registry.retired.push_back(entry);
                    registry.entries.erase(found);
                }}
            delete this;
        }
        return count;
    }
};
inline void Created(ID3D12Resource* resource) {
    const auto desc=resource->GetDesc();
    if(!ngx_resources::ObservationBuffer(desc))return;
    D3D12_HEAP_PROPERTIES heap{};D3D12_HEAP_FLAGS flags{};
    Check(resource->GetHeapProperties(&heap,&flags),"Observation creation heap");
    if(heap.Type!=D3D12_HEAP_TYPE_DEFAULT)return;
    Reference entry;
    {std::scoped_lock lock(registry.mutex);
        const auto found=registry.entries.find(resource);
        if(found!=registry.entries.end() && !found->second.expired())return;
        entry=std::make_shared<Entry>();entry->id=++registry.next;entry->description=desc;
        if(desc.Width==8)++created_eight;
        registry.entries[resource]=entry;
    }
    auto* token=new Lifetime(resource,entry);
    const auto result=resource->SetPrivateDataInterface(lifetime_key,token);token->Release();
    Check(result,"Observation lifetime token");
}
inline Reference Find(ID3D12Resource* resource) {
    std::scoped_lock lock(registry.mutex);const auto found=registry.entries.find(resource);
    return found==registry.entries.end()?Reference{}:found->second.lock();
}
// The caller forwards this second copy through the same original public method
// on the same command list. Both copies read the game's already-valid source.
// For an observed source read, destination==source and both offsets name that
// source range. The Twmn snapshot receives the bytes, never the game object.
template<class Copy> Reference Copied(ID3D12Resource* destination,UINT64 destination_offset,
    ID3D12Resource* source,UINT64 source_offset,UINT64 bytes,Copy copy) {
    ngx_cost::Scope cost(ngx_cost::source_observation_record);
    auto entry=Find(destination);if(!entry || !bytes)return {};
    std::scoped_lock lock(entry->mutex);
    if(!entry->snapshot){
        ComPtr<ID3D12Device> device;Check(destination->GetDevice(IID_PPV_ARGS(&device)),"Observation snapshot device");
        auto desc=entry->description;desc.Flags=D3D12_RESOURCE_FLAG_NONE;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        Check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&entry->snapshot)),"Observation copy snapshot");
        Check(entry->snapshot->SetPrivateData(description_key,sizeof(entry->description),&entry->description),"Observation original description");
        ngx_observation_audit::OriginTag(entry->snapshot.Get(),destination,entry->id);
        ++allocations;
    }
    copy(entry->snapshot.Get(),destination_offset,source,source_offset,bytes);
    ++copies;copy_bytes+=bytes;
    ++entry->recorded_copies;return entry;
}
inline void Submitted(ID3D12CommandQueue* queue,const std::vector<Reference>& references) {
    for(const auto& entry:references){std::scoped_lock lock(entry->mutex);entry->submitted_queue=queue;++entry->submitted_copies;}
}
struct SnapshotStats { size_t live=0,retired=0,unsubmitted=0,other_queue=0; };
inline std::vector<ComPtr<ID3D12Resource>> Snapshot(ID3D12CommandQueue* queue,SnapshotStats* stats=nullptr) {
    ngx_cost::Scope cost(ngx_cost::source_observation_catalog);
    std::vector<Reference> live;
    {std::scoped_lock lock(registry.mutex);
        for(const auto& [pointer,weak]:registry.entries)if(auto entry=weak.lock())live.push_back(std::move(entry));
        if(stats){stats->live=live.size();stats->retired=registry.retired.size();}
        for(auto i=registry.retired.begin();i!=registry.retired.end();){
            std::scoped_lock entry_lock((*i)->mutex);
            if((*i)->submitted_queue==queue){live.push_back(*i);i=registry.retired.erase(i);}else {if(stats)++stats->other_queue;++i;}
        }
    }
    std::sort(live.begin(),live.end(),[](const auto& a,const auto& b){return a->id<b->id;});
    std::vector<ComPtr<ID3D12Resource>> result;
    for(const auto& entry:live){std::scoped_lock lock(entry->mutex);
        if(entry->snapshot && entry->submitted_queue==queue)result.push_back(entry->snapshot);
        else if(stats){if(!entry->submitted_queue)++stats->unsubmitted;else ++stats->other_queue;}}
    return result;
}
inline D3D12_RESOURCE_DESC Description(ID3D12Resource* resource) {
    D3D12_RESOURCE_DESC desc{};UINT bytes=sizeof(desc);
    if(SUCCEEDED(resource->GetPrivateData(description_key,&bytes,&desc)))return desc;
    return resource->GetDesc();
}
inline bool IsSnapshot(ID3D12Resource* resource) {
    D3D12_RESOURCE_DESC desc{};UINT bytes=sizeof(desc);
    return SUCCEEDED(resource->GetPrivateData(description_key,&bytes,&desc));
}
}
