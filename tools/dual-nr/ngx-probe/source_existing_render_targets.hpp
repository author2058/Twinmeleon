#pragma once
#include <reshade.hpp>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <cstdint>
#include "../../../src/discovery/d3d12_downstream_replay.hpp"
#include "source_existing_depth_views.hpp"

// Query the already-installed ReShade catalog only on a real RTV copy miss.
// No Twmn view history is kept while replay is disabled.
namespace ngx_existing_render_targets {
inline std::shared_mutex mutex;
inline std::map<ID3D12Device*,reshade::api::device*> devices;
inline std::uint64_t PresentationResource(ID3D12Device* native,D3D12_CPU_DESCRIPTOR_HANDLE view) {
    std::shared_lock lock(mutex);
    const auto found=devices.find(native);
    return found==devices.end()?0:found->second->get_resource_from_view({view.ptr}).handle;
}
inline bool Description(const reshade::api::resource_view_desc& source,
    const D3D12_RESOURCE_DESC& resource,D3D12_RENDER_TARGET_VIEW_DESC& target) {
    target={};target.Format=static_cast<DXGI_FORMAT>(source.format);
    using T=reshade::api::resource_view_type;
    if(source.type==T::texture_2d) {
        target.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
        target.Texture2D.MipSlice=source.texture.first_level;
        return true;
    }
    if(source.type==T::texture_2d_array) {
        target.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
        target.Texture2DArray.MipSlice=source.texture.first_level;
        target.Texture2DArray.FirstArraySlice=source.texture.first_layer;
        target.Texture2DArray.ArraySize=source.texture.layers==UINT_MAX?
            resource.DepthOrArraySize-source.texture.first_layer:source.texture.layers;
        return true;
    }
    return false;
}
inline bool Resolve(ID3D12Device* native,D3D12_CPU_DESCRIPTOR_HANDLE view,D3D12_DESCRIPTOR_HEAP_TYPE type,
    twinmeleon::downstream_replay::recovered_render_target& result) {
    std::shared_lock lock(mutex);
    const auto found=devices.find(native);if(found==devices.end())return false;
    const auto description=found->second->get_resource_view_desc({view.ptr});
    if(description.type==reshade::api::resource_view_type::unknown)return false;
    const auto resource=found->second->get_resource_from_view({view.ptr});
    result.resource=reinterpret_cast<ID3D12Resource*>(resource.handle);
    if(type==D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) {
        // Diagnostic lookup only: a public view description is not proof of
        // the native shader-view kind, component mapping or opaque bytes.
        result.kind=0;result.description_known=false;
        result.description.Format=static_cast<DXGI_FORMAT>(description.format);return true;
    }
    if(type==D3D12_DESCRIPTOR_HEAP_TYPE_DSV) {
        ngx_existing_depth_views::Record record;
        if(ngx_existing_depth_views::Find(native,view.ptr,result.resource.Get(),record)) {
            result.kind=5;result.depth_description=record.description;result.implicit=record.implicit;return true;
        }
        // The public description omits native DSV read-only flags. Its resource
        // identity suffices to reject unrelated draws; never invent the flags.
        result.kind=5;result.description_known=false;return true;
    }
    const auto shape=result.resource?result.resource->GetDesc():D3D12_RESOURCE_DESC{};
    D3D12_FEATURE_DATA_FORMAT_INFO format{shape.Format,0};
    if(result.resource && (FAILED(native->CheckFeatureSupport(D3D12_FEATURE_FORMAT_INFO,&format,sizeof(format))) || format.PlaneCount!=1))
        return false; // The public view description does not expose PlaneSlice.
    return Description(description,shape,result.description);
}
inline void Add(reshade::api::device* device) {
    if(device->get_api()!=reshade::api::device_api::d3d12)return;
    std::unique_lock lock(mutex);devices[reinterpret_cast<ID3D12Device*>(device->get_native())]=device;
    twinmeleon::downstream_replay::render_target_resolver.store(&Resolve,std::memory_order_release);
}
inline void Remove(reshade::api::device* device) {
    if(device->get_api()!=reshade::api::device_api::d3d12)return;
    std::unique_lock lock(mutex);
    const auto found=devices.find(reinterpret_cast<ID3D12Device*>(device->get_native()));
    if(found!=devices.end() && found->second==device)devices.erase(found);
    ngx_existing_depth_views::Remove(reinterpret_cast<ID3D12Device*>(device->get_native()));
}
}
