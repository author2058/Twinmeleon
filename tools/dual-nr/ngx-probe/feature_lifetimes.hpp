#pragma once
#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace ngx_parameters {
struct FeatureLifetimeSnapshot {
    unsigned long long generation=1;
    std::vector<unsigned long long> ids;
    std::vector<unsigned char> encoded_ids;
};
using FeatureLifetimeView=std::shared_ptr<const FeatureLifetimeSnapshot>;
struct FeatureLifetimeRegistryState;
struct FeatureLease {
    std::shared_ptr<FeatureLifetimeRegistryState> owner;
    ~FeatureLease();
};
struct FeatureLifetimeRegistryState {
    std::mutex mutex;
    std::atomic<bool> changed=false;
    std::map<unsigned long long,std::weak_ptr<const FeatureLease>> entries;
    FeatureLifetimeView published=std::make_shared<FeatureLifetimeSnapshot>();
};
inline FeatureLease::~FeatureLease(){owner->changed.store(true,std::memory_order_release);}

// A native feature and its recorded/in-flight packets share one lease. Final
// retirement only marks metadata dirty; it never allocates in a destructor.
class FeatureLifetimes {
    std::shared_ptr<FeatureLifetimeRegistryState> state=std::make_shared<FeatureLifetimeRegistryState>();
public:
    std::shared_ptr<const FeatureLease> Create(unsigned long long id) {
        if(!id)throw std::runtime_error("NGX source feature identity is zero");
        std::scoped_lock lock(state->mutex);
        if(const auto old=state->entries.find(id);old!=state->entries.end() && !old->second.expired())
            throw std::runtime_error("NGX source feature identity was reused while live");
        auto lease=std::make_shared<FeatureLease>();lease->owner=state;state->entries[id]=lease;
        state->changed.store(true,std::memory_order_release);return lease;
    }
    FeatureLifetimeView Snapshot() {
        std::scoped_lock lock(state->mutex);
        if(!state->changed.exchange(false,std::memory_order_acq_rel))return state->published;
        auto next=std::make_shared<FeatureLifetimeSnapshot>();
        for(auto i=state->entries.begin();i!=state->entries.end();) {
            if(i->second.expired())i=state->entries.erase(i);
            else {next->ids.push_back(i->first);++i;}
        }
        if(next->ids==state->published->ids)return state->published;
        next->generation=state->published->generation+1;next->encoded_ids.reserve(next->ids.size()*8);
        for(const auto id:next->ids)for(unsigned byte=0;byte<8;++byte)next->encoded_ids.push_back(static_cast<unsigned char>(id>>(byte*8)));
        state->published=std::move(next);return state->published;
    }
};
}
