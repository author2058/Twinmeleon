#pragma once
#include "continuation.hpp"
#include <reshade_api_resource.hpp>

namespace ngx_initial_resource_state {
// ReShade's D3D12 creation event carries the resource's actual initial usage,
// including resources created through newer device interfaces or Resource1/2.
inline std::optional<D3D12_RESOURCE_STATES> Native(reshade::api::resource_usage usage) {
    using U=reshade::api::resource_usage;
    if(usage==U::undefined)return std::nullopt;
    if(usage==U::general || usage==U::present)return D3D12_RESOURCE_STATE_COMMON;
    auto value=static_cast<UINT>(usage);
    if(value&static_cast<UINT>(U::constant_buffer)) {
        value&=~static_cast<UINT>(U::constant_buffer);
        value|=D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    }
    // Initial usage is the exact native state from the public creation event,
    // rather than a resource's permitted usage flags or an inferred COMMON.
    return static_cast<D3D12_RESOURCE_STATES>(value);
}
inline std::optional<D3D12_RESOURCE_STATES> Created(ID3D12Resource* resource,reshade::api::resource_usage usage) {
    if(!resource)return std::nullopt;
    auto state=Native(usage);
    // Enhanced resource creation reports UNDEFINED for buffers because they
    // have no texture layout. Their legacy interop initial state is COMMON;
    // an undefined texture still has no known initial layout.
    // https://microsoft.github.io/DirectX-Specs/d3d/D3D12EnhancedBarriers.html#initial-resource-state
    if(!state && resource->GetDesc().Dimension==D3D12_RESOURCE_DIMENSION_BUFFER)
        state=D3D12_RESOURCE_STATE_COMMON;
    if(!state)return std::nullopt;
    const bool missed_native_creation=continuation::InitialState(resource,*state);
    if(missed_native_creation) {
        static std::atomic<bool> reported=false;
        const auto level=reported.exchange(true)?twinmeleon::logging::Level::debug:twinmeleon::logging::Level::info;
        if(!twinmeleon::logging::Enabled(level))return state;
        const auto desc=resource->GetDesc();
        twinmeleon::logging::Write(level,"{\"event\":\"source_initial_state_public\",\"resource\":"+
            std::to_string(reinterpret_cast<uintptr_t>(resource))+",\"initial_state\":"+std::to_string(*state)+
            ",\"initial_usage\":"+std::to_string(static_cast<UINT>(usage))+
            ",\"dimension\":"+std::to_string(desc.Dimension)+",\"width\":"+std::to_string(desc.Width)+
            ",\"height\":"+std::to_string(desc.Height)+",\"format\":"+std::to_string(desc.Format)+"}");
    }
    return state;
}
}
