#pragma once
#include "parameter_values.hpp"
#include "dlss_evaluation_parameters.hpp"
#include <algorithm>
namespace ngx_parameters {
// Game-side FG consumes the completed game image; it is not an SR/NR input
// to duplicate in a private host. Keep its native parameters and lifetime.
inline constexpr bool ReplayedAtSource(ngx_abi::Feature feature) {
    return feature!=ngx_abi::frame_generation;
}
inline Snapshot CreationInputs(ngx_abi::Feature feature,Snapshot captured) {
    if(!ReplayedAtSource(feature))return {};
    std::erase_if(captured.values,[feature](const auto& value) {
        // Public per-evaluation inputs are not feature-allocation arguments.
        // The application may leave expired frame addresses in a reused block.
        // Phase follows the name; evaluation retains the actual Set overload.
        return NativePresentationParameter(value.name) ||
            (feature==ngx_abi::super_sampling && DlssEvaluationInput(value.name));
    });
    return captured;
}
}
