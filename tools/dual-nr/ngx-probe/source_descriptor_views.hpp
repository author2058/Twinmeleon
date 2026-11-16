#pragma once
#include <reshade.hpp>
#include "../../../src/discovery/d3d12_downstream_replay.hpp"
#include "source_raytracing_observation.hpp"
#include "../../../src/discovery/d3d12_descriptor_view_observation.hpp"
#include "../../../src/discovery/d3d12_action_hook_state.hpp"
#include "source_existing_depth_views.hpp"

namespace ngx_source_descriptor_views {
using Cbv=void(STDMETHODCALLTYPE*)(ID3D12Device*,const D3D12_CONSTANT_BUFFER_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
inline Cbv original_cbv=nullptr;
inline void STDMETHODCALLTYPE CreatedConstantBuffer(ID3D12Device* device,const D3D12_CONSTANT_BUFFER_VIEW_DESC* description,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    original_cbv(device,description,handle);
    twinmeleon::descriptor_view_observation::native_scope observation(1,handle.ptr);
    twinmeleon::downstream_replay::view(device,handle,1,nullptr,nullptr,description);
}
using Srv = void(STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Resource*,const D3D12_SHADER_RESOURCE_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
inline Srv original_srv=nullptr;
using Rtv = void(STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Resource*,const D3D12_RENDER_TARGET_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
using Dsv = void(STDMETHODCALLTYPE*)(ID3D12Device*,ID3D12Resource*,const D3D12_DEPTH_STENCIL_VIEW_DESC*,D3D12_CPU_DESCRIPTOR_HANDLE);
inline Rtv original_rtv=nullptr;
inline Dsv original_dsv=nullptr;
inline void STDMETHODCALLTYPE CreatedRenderTarget(ID3D12Device* device,ID3D12Resource* resource,
    const D3D12_RENDER_TARGET_VIEW_DESC* description,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    original_rtv(device,resource,description,handle);
    twinmeleon::descriptor_view_observation::native_scope observation(4,handle.ptr);
    twinmeleon::downstream_replay::view(device,handle,4,resource,nullptr,description);
}
inline void STDMETHODCALLTYPE CreatedDepthStencil(ID3D12Device* device,ID3D12Resource* resource,
    const D3D12_DEPTH_STENCIL_VIEW_DESC* description,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    original_dsv(device,resource,description,handle);
    if(!twinmeleon::suppress_device_observation)
        ngx_existing_depth_views::Created(device,resource,description,handle);
    twinmeleon::descriptor_view_observation::native_scope observation(5,handle.ptr);
    twinmeleon::downstream_replay::view(device,handle,5,resource,nullptr,description);
}
inline void STDMETHODCALLTYPE CreatedNative(ID3D12Device* device,ID3D12Resource* resource,
    const D3D12_SHADER_RESOURCE_VIEW_DESC* description,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    original_srv(device,resource,description,handle);
    twinmeleon::descriptor_view_observation::native_scope observation(2,handle.ptr);
    ngx_raytracing_observation::View(description,handle);
    twinmeleon::downstream_replay::view(device,handle,2,resource,nullptr,description);
}
}
