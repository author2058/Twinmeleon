#pragma once
#include <array>
#include <cmath>
#include <future>
#include <chrono>
#include "lane_input_contract.hpp"

namespace ngx_source {
inline bool PollStartupWork(std::future<void>& work) {
    if(!work.valid())return true;
    if(work.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
    work.get();
    return true;
}
// Readiness follows the actual public stages, never a plugin identity or NR
// switch. A split Present must finish its FX continuation before activation.
struct StartupProgress {
    unsigned lanes=0,awaiting_effects=0;
    std::array<unsigned,2> required{};
    std::array<ngx_host::LaneInputContract,2> contracts{};
    std::array<unsigned,2> completed{};
    void Reset(unsigned count,const std::array<ngx_host::LaneInputContract,2>& inputs) {
        lanes=count;contracts=inputs;required={};completed={};awaiting_effects=0;
        for(unsigned i=0;i<count;++i)required[i]=inputs[i].split_scene?6u:inputs[i].stages;
    }
    void Observe(unsigned stage) {
        const auto consumers=ngx_host::Consumers(contracts,lanes,stage,awaiting_effects);
        Observe(stage,consumers);
    }
    void Observe(unsigned stage,unsigned consumers) {
        for(unsigned i=0;i<lanes;++i)if(consumers&(1u<<i))required[i]|=1u<<stage;
    }
    bool LaneReady(unsigned lane) const {
        return lane<lanes && required[lane] && (completed[lane]&required[lane])==required[lane];
    }
    bool Ready() const {
        if(!lanes || awaiting_effects)return false;
        bool selected=false;
        for(unsigned i=0;i<lanes;++i)if(required[i]){selected=true;if(!LaneReady(i))return false;}
        return selected;
    }
    void ResetLane(unsigned lane,const ngx_host::LaneInputContract& input) {
        contracts.at(lane)=input;required[lane]=input.split_scene?6u:input.stages;
        completed[lane]=0;awaiting_effects&=~(1u<<lane);
    }
    unsigned BootstrapMask(unsigned consumers) const {
        unsigned result=0;
        for(unsigned i=0;i<lanes;++i)if((consumers&(1u<<i)) && !LaneReady(i))result|=1u<<i;
        return result;
    }
    unsigned CaptureMask(unsigned stage,unsigned available) const {
        unsigned result=0;
        for(unsigned i=0;i<lanes;++i)if(available&(1u<<i)) {
            // Do not let a completed bootstrap reclaim the lane before its
            // missing stages run. A ready peer still processes every frame.
            // Split FX remains eligible only when its real Present continuation
            // is included in the caller's available-consumer mask.
            if(LaneReady(i) || !(completed[i]&(1u<<stage)) ||
               (stage==ngx_host::effects_stage && contracts[i].split_scene))result|=1u<<i;
        }
        return result;
    }
    bool Accept(unsigned stage) const {
        return CaptureMask(stage,ngx_host::Consumers(contracts,lanes,stage,awaiting_effects))!=0;
    }
    void Completed(unsigned lane,unsigned stage) { completed.at(lane)|=1u<<stage; }
    void Consumed(unsigned stage) {
        const auto consumers=ngx_host::Consumers(contracts,lanes,stage,awaiting_effects);
        for(unsigned i=0;i<lanes;++i)if(consumers&(1u<<i))ConsumedLane(i,stage);
    }
    void ConsumedLane(unsigned i,unsigned stage) {
        const auto bit=1u<<i;
        if(contracts[i].AwaitingEffectsAfter(stage,(awaiting_effects&bit)!=0))awaiting_effects|=bit;
        else awaiting_effects&=~bit;
    }
};
inline float StartupOpacity(double seconds) {
    return static_cast<float>(0.5+0.5*std::cos(seconds*6.2831853071795864769));
}
}
