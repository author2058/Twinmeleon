#pragma once
#include <d3d12.h>
#include <utility>

namespace twinmeleon::d3d12_recording_resource_states {
// Query one submitted state without constructing a COM-owning resource snapshot.
template<class Map> bool resolve(const Map& values,ID3D12Resource* resource,UINT part,D3D12_RESOURCE_STATES* output) {
    auto found=values.find({resource,part});
    if(found==values.end())found=values.find({resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES});
    if(found==values.end())return false;
    *output=static_cast<D3D12_RESOURCE_STATES>(found->second);return true;
}
// ALL sorts after every subresource. It is the first entry only when there are
// no per-subresource overrides; a mixed resource needs the exact query above.
template<class Map> bool uniform(const Map& values,ID3D12Resource* resource,D3D12_RESOURCE_STATES* output) {
    const auto found=values.lower_bound({resource,0});
    if(found==values.end() || found->first.first!=resource || found->first.second!=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES)return false;
    *output=static_cast<D3D12_RESOURCE_STATES>(found->second);return true;
}
template<class Map> void erase_resource(Map& values,ID3D12Resource* resource) {
    auto first=values.lower_bound({resource,0}),last=first;
    while(last!=values.end() && last->first.first==resource)++last;
    values.erase(first,last);
}
// Replacing ALL invalidates its subresource overrides, but neither a new state
// value nor those overrides invalidate the existing ALL node or its ownership.
template<class Map> auto retain_all(Map& values,ID3D12Resource* resource) {
    auto first=values.lower_bound({resource,0}),base=first;
    while(base!=values.end() && base->first.first==resource &&
        base->first.second!=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES)++base;
    const bool retained=base!=values.end() && base->first.first==resource;
    values.erase(first,base);
    if(retained)return std::pair{base,false};
    return std::pair{values.try_emplace(base,{resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES}),true};
}
}
