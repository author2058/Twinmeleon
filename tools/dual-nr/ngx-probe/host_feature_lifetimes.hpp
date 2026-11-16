#pragma once
#include "feature_lifetimes.hpp"
#include <utility>
#include <optional>

namespace ngx_host {
// The active object stays at a stable address for the host loop's references.
// Map nodes remain allocated while their source feature is live.
template<class State> class FeatureStates {
    State active_state;
    std::optional<unsigned long long> selected;
    std::map<unsigned long long,State> states;
    ngx_parameters::FeatureLifetimeView known;
    void Park() {
        if(!selected)return;
        using std::swap;swap(active_state,states.at(*selected));selected.reset();
    }
    bool SelectKey(unsigned long long id) {
        if(selected && id==*selected)return false;
        Park();auto [entry,created]=states.try_emplace(id);
        using std::swap;swap(active_state,entry->second);selected=id;return created;
    }
public:
    State& Active(){return active_state;}
    size_t Size() const{return states.size();}
    bool Select(unsigned long long id) {
        if(!id || !known || !std::binary_search(known->ids.begin(),known->ids.end(),id))
            throw std::runtime_error("NGX input feature has no live source lease");
        return SelectKey(id);
    }
    // The existing host-created request (no source identity) lives until host shutdown.
    bool SelectLocal(){return SelectKey(0);}
    template<class Destroy> void Sync(const ngx_parameters::FeatureLifetimeView& snapshot,Destroy destroy) {
        if(!snapshot)return;
        if(known && snapshot->generation<known->generation)throw std::runtime_error("NGX source feature lifetime generation went backwards");
        if(known && snapshot->generation==known->generation)return;
        const auto previous=selected;Park();
        for(auto i=states.begin();i!=states.end();) {
            if(i->first && !std::binary_search(snapshot->ids.begin(),snapshot->ids.end(),i->first)) {
                destroy(i->second);i=states.erase(i);
            }else ++i;
        }
        known=snapshot;
        if(previous && states.contains(*previous))SelectKey(*previous);
    }
    template<class Destroy> void Clear(Destroy destroy) {
        Park();for(auto& [id,state]:states){(void)id;destroy(state);}states.clear();known.reset();
    }
};
}
