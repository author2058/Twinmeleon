#pragma once
#include <reshade.hpp>
#include "../../../src/discovery/d3d12_shader_usage.hpp"
#include "../../../src/discovery/d3d12_downstream_replay.hpp"
#include "../../../src/diagnostics/dual_nr_cost_probe.hpp"

namespace ngx_source_shader_usage {
inline void Created(reshade::api::device* device,reshade::api::pipeline_layout,
    uint32_t count,const reshade::api::pipeline_subobject* objects,reshade::api::pipeline handle) {
    if(device->get_api()!=reshade::api::device_api::d3d12 || !handle.handle ||
       (!twinmeleon::downstream_replay::enabled() &&
        !twinmeleon::downstream_replay::retain_cpu_metadata.load(std::memory_order_relaxed)))return;
    ngx_cost::Scope idle_cost(ngx_cost::postfx_idle_metadata,!twinmeleon::downstream_replay::enabled());
    auto* pipeline=reinterpret_cast<ID3D12PipelineState*>(handle.handle);
    if(twinmeleon::d3d12_shader_usage::Get(pipeline))return;
    Microsoft::WRL::ComPtr<twinmeleon::d3d12_shader_usage::Usage> usage;
    usage.Attach(new twinmeleon::d3d12_shader_usage::Usage);
    bool shader=false;
    for(uint32_t i=0;i<count;++i) {
        D3D12_SHADER_VISIBILITY visibility;
        switch(objects[i].type) {
        case reshade::api::pipeline_subobject_type::vertex_shader:visibility=D3D12_SHADER_VISIBILITY_VERTEX;break;
        case reshade::api::pipeline_subobject_type::pixel_shader:visibility=D3D12_SHADER_VISIBILITY_PIXEL;break;
        case reshade::api::pipeline_subobject_type::hull_shader:visibility=D3D12_SHADER_VISIBILITY_HULL;break;
        case reshade::api::pipeline_subobject_type::domain_shader:visibility=D3D12_SHADER_VISIBILITY_DOMAIN;break;
        case reshade::api::pipeline_subobject_type::geometry_shader:visibility=D3D12_SHADER_VISIBILITY_GEOMETRY;break;
        case reshade::api::pipeline_subobject_type::compute_shader:visibility=D3D12_SHADER_VISIBILITY_ALL;break;
        default:continue;
        }
        const auto* descriptions=static_cast<const reshade::api::shader_desc*>(objects[i].data);
        for(uint32_t j=0;j<objects[i].count;++j) {
            if(!descriptions[j].code_size)continue;
            shader=true;
            twinmeleon::d3d12_shader_usage::Reflect(*usage.Get(),
                {descriptions[j].code,descriptions[j].code_size},visibility);
        }
    }
    if(shader)pipeline->SetPrivateDataInterface(twinmeleon::d3d12_shader_usage::key,usage.Get());
}
}
