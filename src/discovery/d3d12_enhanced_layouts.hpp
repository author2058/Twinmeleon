#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <map>
#include <vector>
#include <stdexcept>
#include <string>
#include "d3d12_recording_resource_states.hpp"

namespace twinmeleon::d3d12_enhanced_layouts {
struct Layout {
    D3D12_BARRIER_LAYOUT value=D3D12_BARRIER_LAYOUT_UNDEFINED;
    D3D12_BARRIER_ACCESS access=D3D12_BARRIER_ACCESS_NO_ACCESS;
    D3D12_BARRIER_SYNC sync=D3D12_BARRIER_SYNC_NONE;
    bool pending=false;
    bool legacy=false;
};
class Tracker {
    std::map<std::pair<ID3D12Resource*,UINT>,Layout> values_;
public:
    bool contains(ID3D12Resource* resource)const {
        const auto found=values_.lower_bound({resource,0});return found!=values_.end() && found->first.first==resource;
    }
    const Layout* find(ID3D12Resource* resource,UINT part)const {
        if(const auto found=values_.find({resource,part});found!=values_.end())return found->second.legacy?nullptr:&found->second;
        const auto found=values_.find({resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES});
        return found==values_.end()?nullptr:&found->second;
    }
    void forget(ID3D12Resource* resource) {
        values_.erase(values_.lower_bound({resource,0}),values_.upper_bound({resource,UINT_MAX}));
    }
    void legacy(ID3D12Resource* resource,UINT part) {
        if(part==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES){forget(resource);return;}
        if(contains(resource)){Layout value;value.legacy=true;values_[{resource,part}]=value;}
    }
    void clear(){values_.clear();}
    void observe(UINT count,const D3D12_BARRIER_GROUP* groups) {
        for(UINT group=0;group<count;++group)if(groups[group].Type==D3D12_BARRIER_TYPE_TEXTURE)
            for(UINT i=0;i<groups[group].NumBarriers;++i) {
                const auto& barrier=groups[group].pTextureBarriers[i];
                const Layout value{barrier.LayoutAfter,barrier.AccessAfter,barrier.SyncAfter,
                    (barrier.SyncAfter&D3D12_BARRIER_SYNC_SPLIT)!=0};
                const auto store=[&](UINT part) {
                    if(part==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) {
                        const auto [entry,inserted]=d3d12_recording_resource_states::retain_all(values_,barrier.pResource);
                        (void)inserted;entry->second=value;
                    } else values_[{barrier.pResource,part}]=value;
                };
                const auto& range=barrier.Subresources;
                if(range.IndexOrFirstMipLevel==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES){store(range.IndexOrFirstMipLevel);continue;}
                if(!range.NumMipLevels){store(range.IndexOrFirstMipLevel);continue;}
                const auto shape=barrier.pResource->GetDesc();
                const UINT arrays=shape.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE3D?1u:shape.DepthOrArraySize;
                Microsoft::WRL::ComPtr<ID3D12Device> device;
                D3D12_FEATURE_DATA_FORMAT_INFO info{shape.Format,0};
                if(FAILED(barrier.pResource->GetDevice(IID_PPV_ARGS(&device))) ||
                    FAILED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_INFO,&info,sizeof(info))))
                    throw std::runtime_error("Enhanced texture barrier format planes are unavailable");
                if(range.IndexOrFirstMipLevel>=shape.MipLevels || range.NumMipLevels>shape.MipLevels-range.IndexOrFirstMipLevel ||
                    range.FirstArraySlice>=arrays || range.NumArraySlices>arrays-range.FirstArraySlice ||
                    range.FirstPlane>=info.PlaneCount || range.NumPlanes>info.PlaneCount-range.FirstPlane)
                    throw std::runtime_error("Enhanced texture barrier range exceeds the actual resource");
                for(UINT plane=0;plane<range.NumPlanes;++plane)
                    for(UINT array=0;array<range.NumArraySlices;++array)
                        for(UINT mip=0;mip<range.NumMipLevels;++mip)
                            store(range.IndexOrFirstMipLevel+mip+(range.FirstArraySlice+array)*shape.MipLevels+
                                (range.FirstPlane+plane)*shape.MipLevels*arrays);
            }
    }
};
// A genuine COMMON handoff permits the existing legacy copy implementation.
// Never reinterpret an enhanced layout as a legacy RESOURCE_STATES value.
// https://microsoft.github.io/DirectX-Specs/d3d/D3D12EnhancedBarriers.html#interop-with-legacy-resourcebarrier
class LegacyCopy {
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList7> list_;
    ID3D12Resource* resource_;
    std::vector<std::pair<UINT,Layout>> layouts_;
    bool submitted_=false;
    void transition(bool restore)noexcept {
        for(const auto& [part,layout]:layouts_) {
            D3D12_TEXTURE_BARRIER barrier{};
            barrier.SyncBefore=D3D12_BARRIER_SYNC_ALL;barrier.SyncAfter=D3D12_BARRIER_SYNC_ALL;
            barrier.AccessBefore=restore?D3D12_BARRIER_ACCESS_COMMON:layout.access;
            barrier.AccessAfter=restore?layout.access:D3D12_BARRIER_ACCESS_COMMON;
            barrier.LayoutBefore=restore?D3D12_BARRIER_LAYOUT_COMMON:layout.value;
            barrier.LayoutAfter=restore?layout.value:D3D12_BARRIER_LAYOUT_COMMON;
            barrier.pResource=resource_;barrier.Subresources.IndexOrFirstMipLevel=part;
            D3D12_BARRIER_GROUP group{};group.Type=D3D12_BARRIER_TYPE_TEXTURE;group.NumBarriers=1;group.pTextureBarriers=&barrier;
            list_->Barrier(1,&group);
        }
    }
public:
    LegacyCopy(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        std::map<UINT,D3D12_RESOURCE_STATES>& states,const Tracker& tracker,bool interleaved):resource_(resource) {
        for(auto& [part,state]:states)if(const auto layout=tracker.find(resource,part)) {
            if(!interleaved || layout->pending || layout->value==D3D12_BARRIER_LAYOUT_UNDEFINED || layout->access==D3D12_BARRIER_ACCESS_NO_ACCESS)
                throw std::runtime_error("Enhanced source copy has no active layout at this command: layout="+
                    std::to_string(static_cast<UINT>(layout->value))+" access="+std::to_string(static_cast<UINT>(layout->access))+
                    " pending="+std::to_string(layout->pending)+" interleaved="+std::to_string(interleaved));
            layouts_.emplace_back(part,*layout);state=D3D12_RESOURCE_STATE_COMMON;
        }
        if(layouts_.empty())return;
        const auto status=list->QueryInterface(IID_PPV_ARGS(&list_));
        if(FAILED(status))throw std::runtime_error("Enhanced source copy command interface HRESULT="+std::to_string(static_cast<UINT>(status)));
        transition(false);submitted_=true;
    }
    LegacyCopy(const LegacyCopy&)=delete;
    LegacyCopy& operator=(const LegacyCopy&)=delete;
    ~LegacyCopy(){if(submitted_)transition(true);}
    bool active()const{return submitted_;}
};
}
