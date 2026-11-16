#pragma once
#include "parameter_transport.hpp"
#include "../diagnostic_logging.hpp"
#include <array>
#include <climits>
#include <iostream>

namespace ngx_host {
// Optimal-settings queries reuse Width/Height and OutWidth/OutHeight in the
// opposite direction. Their residual results are not a new SR allocation.
class FeatureDimensions {
    static constexpr std::array<const char*,4> names={"Width","Height","OutWidth","OutHeight"};
    std::array<unsigned,4> dimensions{};
    bool active=false,reported=false;
public:
    void Bind(ngx_abi::Feature feature,const ngx_parameters::Block& creation) {
        active=false;reported=false;
        if(feature!=ngx_abi::super_sampling)return;
        std::array<bool,4> found{};
        for(const auto& wire:creation.values)for(size_t i=0;i<names.size();++i)
            if(wire.value.name==names[i]) {
                if(wire.value.kind!=ngx_parameters::Kind::uint || !wire.value.bits || wire.value.bits>UINT_MAX)return;
                dimensions[i]=static_cast<unsigned>(wire.value.bits);found[i]=true;
            }
        for(const auto present:found)if(!present)return;
        active=dimensions[0]<=dimensions[2] && dimensions[1]<=dimensions[3] &&
            (dimensions[0]!=dimensions[2] || dimensions[1]!=dimensions[3]);
    }
    bool RestoreQueryResult(ngx_abi::Parameters* parameters,const D3D12_RESOURCE_DESC& output) {
        if(!active || output.Width!=dimensions[2] || output.Height!=dimensions[3])return false;
        std::array<unsigned,4> current{};
        for(size_t i=0;i<names.size();++i)if(ngx_abi::Failed(parameters->Get(names[i],&current[i])))return false;
        if(current!=std::array<unsigned,4>{dimensions[2],dimensions[3],dimensions[0],dimensions[1]})return false;
        for(const auto name:{"DLSS.Output.Subrect.Base.X","DLSS.Output.Subrect.Base.Y"}) {
            unsigned base=0;
            if(ngx_abi::Succeeded(parameters->Get(name,&base)) && base)return false;
        }
        for(size_t i=0;i<names.size();++i)parameters->Set(names[i],dimensions[i]);
        if(!reported) {
            twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)
                <<"{\"event\":\"host_sr_feature_dimensions\",\"reason\":\"optimal_query_result\""
                <<",\"width\":"<<dimensions[0]<<",\"height\":"<<dimensions[1]
                <<",\"out_width\":"<<dimensions[2]<<",\"out_height\":"<<dimensions[3]
                <<",\"render_subrect_preserved\":true,\"source_parameters_unchanged\":true}"<<std::endl;
            reported=true;
        }
        return true;
    }
};
}
