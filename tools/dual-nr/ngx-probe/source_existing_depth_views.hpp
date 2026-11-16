#pragma once
#include <d3d12.h>
#include <map>
#include <set>
#include <mutex>
#include <atomic>
#include "../../../src/discovery/d3d12_downstream_replay.hpp"
#include "../../../src/diagnostics/dual_nr_cost_probe.hpp"

// The public ReShade view description omits DSV read-only flags. Retain only
// this otherwise irrecoverable native view metadata across output pauses.
// No COM references, GPU objects, frame history or other descriptor kinds.
namespace ngx_existing_depth_views {
struct Record {
    ID3D12Resource* resource=nullptr;
    D3D12_DEPTH_STENCIL_VIEW_DESC description{};
    bool implicit=false;
};
struct Catalog {
    std::map<SIZE_T,Record> views;
    std::map<ID3D12Resource*,std::set<SIZE_T>> resources;
    void Erase(SIZE_T handle) {
        const auto old=views.find(handle);if(old==views.end())return;
        const auto owner=resources.find(old->second.resource);
        if(owner!=resources.end()) {
            owner->second.erase(handle);if(owner->second.empty())resources.erase(owner);
        }
        views.erase(old);
    }
    void Set(SIZE_T handle,const Record& record) {
        Erase(handle);views.emplace(handle,record);resources[record.resource].insert(handle);
    }
    void Forget(ID3D12Resource* resource) {
        const auto owner=resources.find(resource);if(owner==resources.end())return;
        for(const auto handle:owner->second)views.erase(handle);
        resources.erase(owner);
    }
};
inline bool enabled() noexcept {
    return twinmeleon::downstream_replay::retain_cpu_metadata.load(std::memory_order_relaxed);
}
inline std::mutex mutex;
inline std::map<ID3D12Device*,Catalog> devices;
inline void Created(ID3D12Device* device,ID3D12Resource* resource,
    const D3D12_DEPTH_STENCIL_VIEW_DESC* description,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    if(!enabled())return;
    ngx_cost::Scope idle_cost(ngx_cost::postfx_idle_metadata,!twinmeleon::downstream_replay::deferred_commands_enabled.load(std::memory_order_relaxed));
    Record record;record.resource=resource;record.implicit=!description;
    if(description)record.description=*description;
    std::scoped_lock lock(mutex);devices[device].Set(handle.ptr,record);
}
inline void Copied(ID3D12Device* device,UINT dc,const D3D12_CPU_DESCRIPTOR_HANDLE* destinations,const UINT* ds,
    UINT sc,const D3D12_CPU_DESCRIPTOR_HANDLE* sources,const UINT* ss,D3D12_DESCRIPTOR_HEAP_TYPE type) {
    if(type!=D3D12_DESCRIPTOR_HEAP_TYPE_DSV || !enabled())return;
    ngx_cost::Scope idle_cost(ngx_cost::postfx_idle_metadata,!twinmeleon::downstream_replay::deferred_commands_enabled.load(std::memory_order_relaxed));
    const auto stride=device->GetDescriptorHandleIncrementSize(type);
    std::scoped_lock lock(mutex);auto& catalog=devices[device];
    UINT di=0,si=0,d=0,s=0;
    while(di<dc && si<sc) {
        if(d>=(ds?ds[di]:1)){++di;d=0;continue;}
        if(s>=(ss?ss[si]:1)){++si;s=0;continue;}
        const auto from=sources[si].ptr+SIZE_T(s)*stride,to=destinations[di].ptr+SIZE_T(d)*stride;
        const auto found=catalog.views.find(from);
        if(found==catalog.views.end())catalog.Erase(to);
        else {const auto record=found->second;catalog.Set(to,record);}
        ++d;++s;
    }
}
inline bool Find(ID3D12Device* device,SIZE_T handle,ID3D12Resource* resource,Record& result) {
    if(!enabled())return false;
    std::scoped_lock lock(mutex);const auto owner=devices.find(device);if(owner==devices.end())return false;
    const auto view=owner->second.views.find(handle);
    if(view==owner->second.views.end() || view->second.resource!=resource)return false;
    result=view->second;return true;
}
inline void Forget(ID3D12Device* device,ID3D12Resource* resource) {
    if(!enabled())return;
    ngx_cost::Scope idle_cost(ngx_cost::postfx_idle_metadata,!twinmeleon::downstream_replay::deferred_commands_enabled.load(std::memory_order_relaxed));
    std::scoped_lock lock(mutex);const auto owner=devices.find(device);
    if(owner!=devices.end())owner->second.Forget(resource);
}
inline void Remove(ID3D12Device* device) {
    ngx_cost::Scope idle_cost(ngx_cost::postfx_idle_metadata,enabled() && !twinmeleon::downstream_replay::deferred_commands_enabled.load(std::memory_order_relaxed));
    std::scoped_lock lock(mutex);devices.erase(device);
}
}
