#pragma once
#include "d3d12_replay_operation_names.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iterator>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace twinmeleon::downstream_replay::operation_trace::statistics {
using clock=std::chrono::steady_clock;
struct missing_count {
    std::uint16_t kind=0;
    std::string reason;
    std::uint64_t frames=0,calls=0,last_frame=UINT64_MAX;
};
struct period {
    std::uint64_t elapsed_ms=0,frames=0,replayed_frames=0,missing_frames=0,failure_frames=0,missing_calls=0;
    std::uint64_t first_source=0,last_source=0,last_serial=0;
    std::vector<missing_count> missing;
};
class accumulator {
    clock::time_point started;
    period current;
    std::uint64_t frame_id=0;
    bool active=false,replayed=false,missing=false;
public:
    explicit accumulator(clock::time_point now={}):started(now) {}
    void begin(){active=true;}
    void publish(std::uint64_t source,std::uint64_t serial) {
        replayed=true;
        if(!current.replayed_frames && !current.first_source)current.first_source=source;
        current.last_source=source;current.last_serial=serial;
    }
    void reject(std::uint16_t kind,const std::string& reason) {
        if(!active)return;
        missing=true;++current.missing_calls;
        auto found=std::find_if(current.missing.begin(),current.missing.end(),[&](const auto& value){return value.kind==kind && value.reason==reason;});
        if(found==current.missing.end()){current.missing.push_back({kind,reason});found=std::prev(current.missing.end());}
        ++found->calls;
        if(found->last_frame!=frame_id){++found->frames;found->last_frame=frame_id;}
    }
    std::optional<period> present(clock::time_point now,const std::string& failure) {
        if(!failure.empty()){active=true;reject(0,failure);++current.failure_frames;}
        ++current.frames;if(replayed)++current.replayed_frames;if(missing)++current.missing_frames;
        ++frame_id;active=replayed=missing=false;
        const auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(now-started).count();
        if(elapsed<10000)return std::nullopt;
        current.elapsed_ms=static_cast<std::uint64_t>(elapsed);
        auto result=std::move(current);current={};started=now;return result;
    }
};
using sink=void(*)(const period&);
inline std::atomic<bool> enabled=false;
inline std::mutex mutex;
inline accumulator counters;
inline sink output=nullptr;
inline void configure(bool value,sink emit=nullptr,clock::time_point now=clock::now()) {
    if(enabled.load(std::memory_order_relaxed)==value)return;
    std::scoped_lock lock(mutex);
    if(enabled.load(std::memory_order_relaxed)==value)return;
    counters=accumulator(now);output=emit;enabled.store(value,std::memory_order_relaxed);
}
inline void begin() {if(enabled.load(std::memory_order_relaxed)){std::scoped_lock lock(mutex);counters.begin();}}
inline void publish(std::uint64_t source,std::uint64_t serial) {if(enabled.load(std::memory_order_relaxed)){std::scoped_lock lock(mutex);counters.publish(source,serial);}}
inline void reject(std::uint16_t kind,const std::string& reason) {if(enabled.load(std::memory_order_relaxed)){std::scoped_lock lock(mutex);counters.reject(kind,reason);}}
inline void present(clock::time_point now,const std::string& failure) {
    if(!enabled.load(std::memory_order_relaxed))return;
    std::optional<period> ready;sink emit=nullptr;
    {std::scoped_lock lock(mutex);ready=counters.present(now,failure);emit=output;}
    if(ready && emit)emit(*ready);
}
inline void quote(std::ostream& out,std::string_view text) {
    constexpr char hex[]="0123456789abcdef";out<<'"';
    for(const unsigned char value:text) {
        if(value=='"' || value=='\\')out<<'\\'<<static_cast<char>(value);
        else if(value<32)out<<"\\u00"<<hex[value>>4]<<hex[value&15];
        else out<<static_cast<char>(value);
    }
    out<<'"';
}
inline std::string json(const period& value) {
    std::ostringstream out;
    out<<"{\"event\":\"downstream_operation_period\",\"period_ms\":"<<value.elapsed_ms
        <<",\"frames\":"<<value.frames<<",\"replayed_frames\":"<<value.replayed_frames
        <<",\"missing_frames\":"<<value.missing_frames<<",\"failure_frames\":"<<value.failure_frames
        <<",\"missing_calls\":"<<value.missing_calls<<",\"first_source\":"<<value.first_source
        <<",\"last_source\":"<<value.last_source<<",\"last_serial\":"<<value.last_serial
        <<",\"call_unit\":\"recorded_operation_or_condition\",\"missing\":[";
    bool first=true;for(const auto& item:value.missing) {
        if(!first)out<<',';first=false;
        out<<"{\"kind\":"<<item.kind<<",\"name\":";quote(out,name(item.kind));
        out<<",\"frames\":"<<item.frames<<",\"calls\":"<<item.calls<<",\"reason\":";quote(out,item.reason);out<<'}';
    }
    return out.str()+"]}";
}
}
