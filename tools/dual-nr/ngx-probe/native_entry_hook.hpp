#pragma once
#include "native_call_thunk.hpp"
#include "../gpu_shutdown_diagnostics.hpp"
#include <MinHook.h>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

namespace twmn_native_entry {
// A module export keeps one native hook owner. Capability policy, observation
// and driver-object conversion compose behind it without publishing heap code.
struct Entry {
    std::atomic<void*> head=nullptr;
    void* native=nullptr;
    twmn_native_call::Thunk dispatch;
    std::set<void*> layers;
};
static_assert(std::atomic<void*>::is_always_lock_free && sizeof(std::atomic<void*>)==sizeof(void*));
// Third-party detach may still reach these entries after CRT destruction.
inline auto& entries=*new std::map<void*,std::unique_ptr<Entry>>;
inline auto& mutex=*new std::recursive_mutex;
inline thread_local std::vector<void*>* deferred=nullptr;

inline void Activate(void* target,const char* operation) {
    if(deferred){deferred->push_back(target);return;}
    const auto started=GetTickCount64();
    const auto active=MH_EnableHook(target);
    if(active!=MH_OK)throw std::runtime_error("Native entry hook enable operation="+std::string(operation)+" status="+std::to_string(active));
    twmn_gpu_shutdown::Emit("{\"event\":\"host_native_entry_activation\",\"operation\":"+twmn_gpu_shutdown::Quote(operation)
        +",\"milliseconds\":"+std::to_string(GetTickCount64()-started)+"}");
}

// Preparation errors stay fatal; hooks are queued only after preparation ends.
// Nested preparations share one activation before the outer boundary returns.
template<class F> void Batch(const char* operation,F&& prepare) {
    const std::lock_guard lock(mutex);
    if(deferred){prepare();return;}
    std::vector<void*> targets;
    struct Scope {~Scope(){deferred=nullptr;}} scope;
    deferred=&targets;
    prepare();
    for(const auto target:targets) {
        const auto queued=MH_QueueEnableHook(target);
        if(queued!=MH_OK)throw std::runtime_error("Native entry hook queue operation="+std::string(operation)+" status="+std::to_string(queued));
    }
    if(!targets.empty()) {
        const auto started=GetTickCount64();
        const auto active=MH_ApplyQueued();
        if(active!=MH_OK)throw std::runtime_error("Native entry hook batch operation="+std::string(operation)+" status="+std::to_string(active));
        deferred=nullptr;
        twmn_gpu_shutdown::Emit("{\"event\":\"host_native_entry_batch\",\"operation\":"+twmn_gpu_shutdown::Quote(operation)
            +",\"new_targets\":"+std::to_string(targets.size())+",\"activation_calls\":1,\"milliseconds\":"+std::to_string(GetTickCount64()-started)+"}");
    }
}

inline void Install(void* target,void* replacement,void** original,const char* operation) {
    const std::lock_guard lock(mutex);
    auto& entry=entries[target];
    if(entry) {
        if(!entry->layers.insert(replacement).second)throw std::runtime_error("Duplicate native entry layer: "+std::string(operation));
        *original=entry->head.load(std::memory_order_acquire);
        entry->head.store(replacement,std::memory_order_release);
        return;
    }
    entry=std::make_unique<Entry>();
    entry->head.store(replacement,std::memory_order_relaxed);
    entry->layers.insert(replacement);
    entry->dispatch.InitForward(&entry->head);
    const auto created=MH_CreateHook(target,entry->dispatch.memory,&entry->native);
    if(created!=MH_OK)throw std::runtime_error("Native entry hook create operation="+std::string(operation)+" status="+std::to_string(created));
    *original=entry->native;
    Activate(target,operation);
}
}
