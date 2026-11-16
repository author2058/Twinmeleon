#pragma once
#include "../../../src/discovery/d3d12_descriptor_copy_observation.hpp"
#include "../../../src/discovery/d3d12_downstream_replay.hpp"
#include "../../../src/discovery/d3d12_action_hook_state.hpp"
#include "source_existing_depth_views.hpp"

namespace ngx_source_descriptor_copies {
using Copy=void(STDMETHODCALLTYPE*)(ID3D12Device*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,const UINT*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,const UINT*,D3D12_DESCRIPTOR_HEAP_TYPE);
using Simple=void(STDMETHODCALLTYPE*)(ID3D12Device*,UINT,D3D12_CPU_DESCRIPTOR_HANDLE,D3D12_CPU_DESCRIPTOR_HANDLE,D3D12_DESCRIPTOR_HEAP_TYPE);
inline Copy original_copy=nullptr;
inline Simple original_simple=nullptr;
inline void STDMETHODCALLTYPE Copied(ID3D12Device* device,UINT destination_count,const D3D12_CPU_DESCRIPTOR_HANDLE* destinations,
    const UINT* destination_sizes,UINT source_count,const D3D12_CPU_DESCRIPTOR_HANDLE* sources,const UINT* source_sizes,D3D12_DESCRIPTOR_HEAP_TYPE type) {
    original_copy(device,destination_count,destinations,destination_sizes,source_count,sources,source_sizes,type);
    if(!twinmeleon::suppress_device_observation)
        ngx_existing_depth_views::Copied(device,destination_count,destinations,destination_sizes,source_count,sources,source_sizes,type);
    twinmeleon::descriptor_copy_observation::native_copy();
    twinmeleon::downstream_replay::copy_views(device,destination_count,destinations,destination_sizes,source_count,sources,source_sizes,type);
}
inline void STDMETHODCALLTYPE CopiedSimple(ID3D12Device* device,UINT count,D3D12_CPU_DESCRIPTOR_HANDLE destination,
    D3D12_CPU_DESCRIPTOR_HANDLE source,D3D12_DESCRIPTOR_HEAP_TYPE type) {
    original_simple(device,count,destination,source,type);
    if(!twinmeleon::suppress_device_observation)
        ngx_existing_depth_views::Copied(device,1,&destination,&count,1,&source,&count,type);
    twinmeleon::descriptor_copy_observation::native_copy();
    twinmeleon::downstream_replay::copy_views(device,1,&destination,&count,1,&source,&count,type);
}
template<class Status> bool Install(void** table,Status status) {
    void* trampoline=nullptr;
    if(!status(MH_CreateHook(table[23],reinterpret_cast<void*>(&Copied),&trampoline),"native descriptor ranges observation"))return false;
    original_copy=reinterpret_cast<Copy>(trampoline);
    if(!status(MH_QueueEnableHook(table[23]),"native descriptor ranges enable"))return false;
    if(!status(MH_CreateHook(table[24],reinterpret_cast<void*>(&CopiedSimple),&trampoline),"native descriptor simple observation"))return false;
    original_simple=reinterpret_cast<Simple>(trampoline);
    return status(MH_QueueEnableHook(table[24]),"native descriptor simple enable");
}
}
