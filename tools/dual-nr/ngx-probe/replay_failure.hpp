#pragma once
#include "replay_policy.hpp"
#include "ngx_abi.hpp"
#include <optional>

namespace ngx_replay {
// A normal provider rejection applies to this source feature, not the lane's
// scene callbacks or a later feature. Unknown exceptions never enter here.
struct RejectedCreation {
    std::optional<unsigned long long> feature;
    bool Suppresses(unsigned long long source_feature) const {return feature && *feature==source_feature;}
    bool Decline(Policy policy,bool scene_available,unsigned long long source_feature,ngx_abi::Result result,HRESULT device_status,ngx_abi::Handle* partial_feature) {
        if(policy!=Policy::automatic || !scene_available || !ngx_abi::Failed(result) || FAILED(device_status) || partial_feature)return false;
        feature=source_feature;return true;
    }
};
}
