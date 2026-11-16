#pragma once
#include "d3d12_replay_operation_statistics.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iterator>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace twinmeleon::downstream_replay::operation_trace {
// Kind numbers are the append-only public D3D12 command-list vtable slots.
// Zero denotes a Twmn orchestration condition, not an application command.
struct operation { std::uint16_t kind=0; std::uint32_t failure=0; };
struct missing_operation { std::uint16_t kind=0; std::string reason; };
struct period_status {
    // Count source presentations, including frames that need no private replay.
    std::uint64_t frames=0,missing_frames=0;
    std::vector<missing_operation> missing;
    void clear(){frames=missing_frames=0;missing.clear();}
};
struct frame {
    std::uint64_t source=0,serial=0;
    std::vector<operation> operations;
    std::vector<std::string> failures;
    period_status period;
    void clear() { source=serial=0;operations.clear();failures.clear();period.clear(); }
};
inline std::atomic<bool> requested=false;
inline std::atomic<bool> sampling=false;
using clock=std::chrono::steady_clock;
inline clock::time_point next_sample{};
inline std::mutex frame_mutex;
inline frame pending,published;
inline period_status current_period;
inline bool frame_active=false,frame_missing=false;
inline void request(bool value) {
    if(requested.exchange(value,std::memory_order_relaxed)==value)return;
    std::scoped_lock lock(frame_mutex);sampling=false;next_sample={};frame_active=frame_missing=false;
    pending.clear();published.clear();current_period.clear();
}
inline void begin_frame(clock::time_point now={}) {
    statistics::begin();
    if(!requested.load(std::memory_order_relaxed))return;
    if(now==clock::time_point{})now=clock::now();
    std::scoped_lock lock(frame_mutex);pending.clear();frame_active=true;frame_missing=false;
    if(next_sample==clock::time_point{})next_sample=now+std::chrono::seconds(1);
    sampling=now>=next_sample;
}
inline void publish(std::uint64_t source,std::uint64_t serial) {
    statistics::publish(source,serial);
    if(!requested.load(std::memory_order_relaxed))return;
    std::scoped_lock lock(frame_mutex);
    if(!frame_active)return;
    pending.source=source;pending.serial=serial;
}
// Called once at the source overlay boundary, after private finish(). Multiple
// processing stages or no private source must not change the game frame count.
inline void present(clock::time_point now={},const std::string& failure={}) {
    if(now==clock::time_point{})now=clock::now();
    statistics::present(now,failure);
    if(!requested.load(std::memory_order_relaxed))return;
    std::scoped_lock lock(frame_mutex);
    if(!failure.empty()) {
        frame_missing=true;
        const auto same=[&](const missing_operation& value){return value.kind==0 && value.reason==failure;};
        if(std::none_of(current_period.missing.begin(),current_period.missing.end(),same))current_period.missing.push_back({0,failure});
    }
    ++current_period.frames;if(frame_missing)++current_period.missing_frames;
    if(next_sample==clock::time_point{})next_sample=now+std::chrono::seconds(1);
    if(sampling.load(std::memory_order_relaxed) || ((!frame_active || !failure.empty()) && now>=next_sample)) {
        std::swap(pending,published);published.period=current_period;current_period.clear();
        next_sample=now+std::chrono::seconds(1);
    }
    pending.clear();frame_active=frame_missing=false;sampling=false;
}
inline frame read() { std::scoped_lock lock(frame_mutex);return published; }
inline void mark_missing(std::uint16_t kind,const std::string& reason) {
    if(!requested.load(std::memory_order_relaxed))return;
    std::scoped_lock lock(frame_mutex);
    if(!frame_active)return;
    frame_missing=true;
    for(const auto& entry:current_period.missing)if(entry.kind==kind && entry.reason==reason)return;
    current_period.missing.push_back({kind,reason});
}

struct batch;
inline thread_local batch* current_batch=nullptr;
struct batch {
    batch* previous=current_batch;
    bool collecting=requested.load(std::memory_order_relaxed);
    frame values;
    batch(){current_batch=collecting?this:nullptr;}
    ~batch(){current_batch=previous;}
    void commit() {
        if(!collecting || !sampling.load(std::memory_order_relaxed) || !requested.load(std::memory_order_relaxed))return;
        std::scoped_lock lock(frame_mutex);
        const auto offset=static_cast<std::uint32_t>(pending.failures.size());
        for(auto value:values.operations){if(value.failure)value.failure+=offset;pending.operations.push_back(value);}
        pending.failures.insert(pending.failures.end(),std::make_move_iterator(values.failures.begin()),std::make_move_iterator(values.failures.end()));
    }
};
struct scope;
inline thread_local scope* current_scope=nullptr;
struct scope {
    scope* previous=current_scope;
    std::uint16_t kind;
    std::uint32_t failure=0;
    bool statistics_recorded=false;
    explicit scope(std::uint16_t value,bool native_only=false):kind(value) {
        current_scope=this;
        if(native_only && (current_batch || statistics::enabled.load(std::memory_order_relaxed)))reject("Inside an unsupported native render pass");
    }
    ~scope(){current_scope=previous;}
    void reject(const std::string& reason) {
        if(!statistics_recorded){statistics::reject(kind,reason);statistics_recorded=true;}
        mark_missing(kind,reason);
        if(!current_batch || !sampling.load(std::memory_order_relaxed))return;
        auto& failures=current_batch->values.failures;
        if(failure)failures[failure-1]=reason;
        else{failures.push_back(reason);failure=static_cast<std::uint32_t>(failures.size());}
    }
    void complete(){if(kind && current_batch && sampling.load(std::memory_order_relaxed))current_batch->values.operations.push_back({kind,failure});}
};
inline std::uint16_t current_kind() noexcept {return current_scope?current_scope->kind:0;}
inline void unsupported(const std::string& reason) {
    if(current_scope)current_scope->reject(reason);
    else {statistics::reject(0,reason);mark_missing(0,reason);}
}
inline std::string numbered(const std::string& reason) {return "#"+std::to_string(current_kind())+" "+reason;}
}
