#pragma once
#include <array>
#include <stdexcept>

namespace ngx_host {
inline constexpr unsigned ngx_stage=0,present_stage=1,effects_stage=2;
struct LaneInputContract {
    unsigned stages=1u<<ngx_stage;
    bool split_scene=false;
    bool replay_ngx=true;
    bool Consumes(unsigned stage) const { return stage<3 && (stages&(1u<<stage)); }
    bool Joint() const { return split_scene; }
    bool AwaitingEffectsAfter(unsigned stage,bool awaiting) const {
        if(!split_scene)return false;
        if(stage==present_stage)return true;
        if(stage==effects_stage)return false;
        return awaiting;
    }
    bool UsesReturnedOutput(unsigned stage,unsigned writes) const {
        return writes || (stage==ngx_stage && !Joint() && replay_ngx);
    }
    unsigned ImageInputAfterReturn(unsigned producing_stages,unsigned stage,unsigned writes) const {
        return UsesReturnedOutput(stage,writes)?1u<<stage:producing_stages;
    }
    // Status only: confirmed image production narrows the relevant route.
    // Before the first image, a notification on one route does not establish
    // that other offered routes have arrived. This never gates processing.
    unsigned ImageInputStages(unsigned producing_stages) const {
        return producing_stages?producing_stages:stages;
    }
    bool ImageInputObserved(unsigned observed,unsigned producing_stages) const {
        const auto expected=ImageInputStages(producing_stages);
        return expected && (observed&expected)==expected;
    }
    static LaneInputContract Ngx() { return {}; }
    static LaneInputContract Effects(bool staged_transport) {
        return {1u<<(staged_transport?effects_stage:present_stage),false};
    }
    static LaneInputContract Combined() { return {7u,true}; }
};
// Stage-0 can return the base upscale even when a lane's comparison image
// comes from a later stage. Latch the completed scene, including a Present
// write that the same lane's FX pass only passes through.
class ComparisonOutputStages {
    unsigned next_ngx_=0,scene_ngx_=0,scene_present_=0,last_late_=0;
public:
    void ResetLane(unsigned lane) {
        const auto keep=~(1u<<lane);
        next_ngx_&=keep;scene_ngx_&=keep;scene_present_&=keep;last_late_&=keep;
    }
    bool NeedsNgxLayout(unsigned returned,unsigned compared) const {
        return (returned&compared&~last_late_)!=0;
    }
    void NgxReturned(unsigned lanes) {next_ngx_|=lanes;}
    void BeginScene() {
        scene_ngx_=next_ngx_;next_ngx_=0;scene_present_=0;
    }
    void PresentReturned(unsigned lanes) {scene_present_=lanes;}
    void CompleteScene(unsigned effects) {
        last_late_=(last_late_&~scene_ngx_)|scene_present_|effects;
    }
};
inline unsigned Consumers(const std::array<LaneInputContract,2>& contracts,unsigned lanes,unsigned stage,unsigned awaiting_effects=0) {
    unsigned mask=0;
    for(unsigned i=0;i<lanes;++i) {
        const auto& contract=contracts.at(i);
        if(!contract.Consumes(stage))continue;
        // NGX belongs to the game's render timeline. Frame generation may
        // advance it while a prior Present is paused at its FX continuation.
        if(contract.split_scene && stage!=ngx_stage && ((awaiting_effects&(1u<<i))?stage!=effects_stage:stage==effects_stage))continue;
        mask|=1u<<i;
    }
    return mask;
}
// Transport fence values may skip another lane's work. The explicit predecessor
// still rejects duplicate, missing or reordered notifications for this lane.
inline void ValidateLaneSequence(unsigned sequence,unsigned submitted,unsigned predecessor,unsigned previous) {
    if(sequence!=submitted || predecessor!=previous || sequence<=previous)
        throw std::runtime_error("NGX host lane input sequence mismatch");
}
}
