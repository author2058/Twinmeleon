#pragma once
#include <reshade.hpp>
#include <vector>
#include <stdexcept>
#include <string>
#include "../../../src/discovery/d3d12_root_signature_metadata.hpp"

namespace ngx_source_root_signature {
inline D3D12_DESCRIPTOR_RANGE_TYPE Type(reshade::api::descriptor_type type) {
    using T=reshade::api::descriptor_type;
    switch(type) {
    case T::sampler:return D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
    case T::constant_buffer:return D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
    case T::texture_shader_resource_view:case T::buffer_shader_resource_view:case T::acceleration_structure:return D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    case T::texture_unordered_access_view:case T::buffer_unordered_access_view:return D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    default:throw std::runtime_error("Unexpected D3D12 public descriptor range type");
    }
}
inline D3D12_SHADER_VISIBILITY Visibility(reshade::api::shader_stage stage) {
    using S=reshade::api::shader_stage;
    switch(stage) {
    case S::vertex:return D3D12_SHADER_VISIBILITY_VERTEX;
    case S::hull:return D3D12_SHADER_VISIBILITY_HULL;
    case S::domain:return D3D12_SHADER_VISIBILITY_DOMAIN;
    case S::geometry:return D3D12_SHADER_VISIBILITY_GEOMETRY;
    case S::pixel:return D3D12_SHADER_VISIBILITY_PIXEL;
    default:return D3D12_SHADER_VISIBILITY_ALL;
    }
}
inline twinmeleon::d3d12_root_signature_metadata::Metadata Describe(UINT count,const reshade::api::pipeline_layout_param *parameters) {
    using P=reshade::api::pipeline_layout_param_type;
    std::vector<D3D12_ROOT_PARAMETER> native(count);
    std::vector<std::vector<D3D12_DESCRIPTOR_RANGE>> ranges(count);
    twinmeleon::d3d12_root_signature_metadata::Metadata metadata;metadata.parameter_count=count;
    for(UINT index=0;index<count;++index) {
        auto &target=native[index];const auto &input=parameters[index];
        target.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        if(input.type==P::descriptor_table || input.type==P::descriptor_table_with_flags) {
            target.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            const auto append=[&](const auto &range) {
                ranges[index].push_back({Type(range.type),range.count,range.dx_register_index,range.dx_register_space,range.binding});
                target.ShaderVisibility=Visibility(range.visibility);
            };
            if(input.type==P::descriptor_table)for(UINT r=0;r<input.descriptor_table.count;++r)append(input.descriptor_table.ranges[r]);
            else for(UINT r=0;r<input.descriptor_table_with_flags.count;++r)append(input.descriptor_table_with_flags.ranges[r]);
            target.DescriptorTable={UINT(ranges[index].size()),ranges[index].data()};
        } else {
            const auto root_descriptor=[&](const auto &range) {
                const auto kind=Type(range.type);
                // D3D12 parameters fit its 64-DWORD root budget.
                if(kind==D3D12_DESCRIPTOR_RANGE_TYPE_SRV)metadata.srv_parameters|=UINT64(1)<<index;
                else if(kind==D3D12_DESCRIPTOR_RANGE_TYPE_UAV)metadata.uav_parameters|=UINT64(1)<<index;
                else if(kind==D3D12_DESCRIPTOR_RANGE_TYPE_CBV)metadata.cbv_parameters|=UINT64(1)<<index;
            };
            if(input.type==P::push_descriptors)root_descriptor(input.push_descriptors);
            else if(input.type==P::push_descriptors_with_ranges)
                for(UINT r=0;r<input.descriptor_table.count;++r)root_descriptor(input.descriptor_table.ranges[r]);
            else if(input.type==P::push_descriptors_with_ranges_and_flags)
                for(UINT r=0;r<input.descriptor_table_with_flags.count;++r)root_descriptor(input.descriptor_table_with_flags.ranges[r]);
        }
    }
    metadata.tables=twinmeleon::d3d12_root_signature_layout::from_parameters(native.data(),count);
    return metadata;
}
inline void Created(reshade::api::device *device,UINT count,const reshade::api::pipeline_layout_param *parameters,
                    reshade::api::pipeline_layout handle) {
    if(device->get_api()!=reshade::api::device_api::d3d12 || !handle.handle)return;
    const auto metadata=Describe(count,parameters);
    const auto status=twinmeleon::d3d12_root_signature_metadata::Store(reinterpret_cast<ID3D12RootSignature*>(handle.handle),metadata);
    if(FAILED(status))throw std::runtime_error("D3D12 public root metadata storage failed: "+std::to_string(static_cast<unsigned>(status)));
}
}
