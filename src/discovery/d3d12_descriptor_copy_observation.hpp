#pragma once

namespace twinmeleon {
// Native copies are the authoritative effect. Facade hooks remain a fallback
// for an implementation whose native method is not observed by this source.
struct descriptor_copy_observation {
    inline static thread_local descriptor_copy_observation* current=nullptr;
    descriptor_copy_observation* previous=current;
    bool native_observed=false;
    descriptor_copy_observation() noexcept {current=this;}
    ~descriptor_copy_observation(){current=previous;}
    descriptor_copy_observation(const descriptor_copy_observation&)=delete;
    descriptor_copy_observation& operator=(const descriptor_copy_observation&)=delete;
    static void native_copy() noexcept {
        for(auto* scope=current;scope;scope=scope->previous)scope->native_observed=true;
    }
};
}
