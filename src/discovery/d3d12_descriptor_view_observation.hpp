#pragma once
#include <cstdint>

namespace twinmeleon {
// A facade can translate its CPU handle and let other add-ons change the view.
// Reuse that actual native result instead of recreating the facade's inputs.
struct descriptor_view_observation {
    inline static thread_local descriptor_view_observation* current=nullptr;
    inline static thread_local unsigned native_depth=0;
    descriptor_view_observation* previous=current;
    unsigned kind;
    std::uintptr_t native_handle=0;
    bool native_observed=false;
    explicit descriptor_view_observation(unsigned value) noexcept :kind(value){current=this;}
    ~descriptor_view_observation(){current=previous;}
    descriptor_view_observation(const descriptor_view_observation&)=delete;
    descriptor_view_observation& operator=(const descriptor_view_observation&)=delete;
    template<class Fallback,class Alias> void finish(std::uintptr_t destination,Fallback fallback,Alias alias)const {
        if(!native_observed)fallback();
        else if(native_handle!=destination)alias(native_handle);
    }
    struct native_scope {
        native_scope(unsigned kind,std::uintptr_t handle) noexcept {
            if(native_depth++==0 && current && current->kind==kind) {
                current->native_handle=handle;current->native_observed=true;
            }
        }
        ~native_scope(){--native_depth;}
        native_scope(const native_scope&)=delete;
        native_scope& operator=(const native_scope&)=delete;
    };
};
}
