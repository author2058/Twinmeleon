#pragma once
#include "../../../src/diagnostics/dual_nr_cost_probe.hpp"
#include <reshade_events.hpp>
#include <array>
#include <map>
#include <mutex>
#include <utility>

// Opt-in timing at the public registration boundary. Callback order and
// unregister identity are preserved; overflow only omits timing, never work.
namespace ngx_callback_cost {
using Function=reshade::addon_event_traits<reshade::addon_event::present>::decl;
struct Entry {
    Function original=nullptr;
    uintptr_t owner=0,address=0;
    ngx_cost::Counter elapsed,snapshot,module_walk;
    std::map<std::string,std::pair<unsigned long long,unsigned long long>> module_lookups;
};
inline thread_local Entry* executing=nullptr;
struct Registry {
    std::mutex mutex;
    std::array<Entry,32> entries;
    std::map<void*,void*> wrapped;
    unsigned used=0,untraced=0,lookups_untraced=0;
};
inline Registry& State() {
    // Add-on unregistration can run after CRT static destruction.
    static auto* state=new Registry;
    return *state;
}
inline std::string JsonName(const std::string& name) {
    std::ostringstream out;out<<'"';
    for(const unsigned char value:name){if(value=='"' || value=='\\')out<<'\\'<<static_cast<char>(value);
        else if(value<32)out<<"\\u"<<std::hex<<std::setw(4)<<std::setfill('0')<<static_cast<unsigned>(value);
        else out<<static_cast<char>(value);}
    return out.str()+'"';
}
inline void Lookup(const std::string& name,bool found) {
    auto* entry=executing;if(!entry)return;
    auto& state=State();std::scoped_lock lock(state.mutex);
    if(entry->module_lookups.size()>=32 && !entry->module_lookups.contains(name)){++state.lookups_untraced;return;}
    auto& value=entry->module_lookups[name];++value.first;if(found)++value.second;
}
template<size_t Index,class Signature> struct Thunk;
template<size_t Index,class R,class... Args> struct Thunk<Index,R(*)(Args...)> {
    static R Call(Args... args) {
        auto& entry=State().entries[Index];
        struct Sample {
            Entry& entry;
            Entry* previous=executing;
            std::chrono::steady_clock::time_point started=std::chrono::steady_clock::now();
            explicit Sample(Entry& entry):entry(entry){executing=&entry;}
            ~Sample() {
                entry.elapsed.nanoseconds.fetch_add(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count(),std::memory_order_relaxed);
                entry.elapsed.calls.fetch_add(1,std::memory_order_relaxed);
                executing=previous;
            }
        } sample{entry};
        return entry.original(args...);
    }
};
template<size_t... Indices> inline auto Functions(std::index_sequence<Indices...>) {
    return std::array<Function,sizeof...(Indices)>{&Thunk<Indices,Function>::Call...};
}
inline std::string Summary() {
    auto& state=State();std::scoped_lock lock(state.mutex);
    std::ostringstream out;out.imbue(std::locale::classic());out<<std::fixed<<std::setprecision(3);
    out<<",\"present_callbacks_untraced\":"<<state.untraced<<",\"module_lookups_untraced\":"<<state.lookups_untraced<<",\"present_callback_cost\":[";
    bool separator=false;
    for(unsigned i=0;i<state.used;++i) {
        auto& entry=state.entries[i];const auto n=entry.elapsed.calls.exchange(0),ns=entry.elapsed.nanoseconds.exchange(0);
        const auto snapshots=entry.snapshot.calls.exchange(0),snapshot_ns=entry.snapshot.nanoseconds.exchange(0);
        const auto walk_calls=entry.module_walk.calls.exchange(0),walk_ns=entry.module_walk.nanoseconds.exchange(0);
        if(!n)continue;if(separator)out<<',';separator=true;
        out<<"{\"owner\":"<<entry.owner<<",\"rva\":"<<(entry.address-entry.owner)<<",\"calls\":"<<n<<",\"sum_ms\":"<<ns/1000000.0<<",\"mean_ms\":"<<ns/(1000000.0*n)
            <<",\"module_snapshot_calls\":"<<snapshots<<",\"module_snapshot_sum_ms\":"<<snapshot_ns/1000000.0
            <<",\"module_snapshot_mean_ms\":"<<(snapshots?snapshot_ns/(1000000.0*snapshots):0.0)
            <<",\"module_walk_calls\":"<<walk_calls<<",\"module_walk_sum_ms\":"<<walk_ns/1000000.0<<",\"module_lookups\":[";
        bool lookup_separator=false;
        for(auto& [name,value]:entry.module_lookups){if(!value.first)continue;if(lookup_separator)out<<',';lookup_separator=true;
            out<<"{\"module\":"<<JsonName(name)<<",\"calls\":"<<value.first<<",\"found\":"<<value.second<<'}';value={};}
        out<<"]}";
    }
    return out.str()+']';
}
inline void* Wrap(reshade::addon_event event,void* callback) {
    if(!ngx_cost::Enabled() || event!=reshade::addon_event::present || !callback)return callback;
    HMODULE owner=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(callback),&owner)
        || owner==GetModuleHandleW(nullptr))return callback;
    auto& state=State();std::scoped_lock lock(state.mutex);
    const auto found=state.wrapped.find(callback);if(found!=state.wrapped.end())return found->second;
    if(state.used==state.entries.size()){++state.untraced;return callback;}
    static const auto functions=Functions(std::make_index_sequence<32>{});
    auto& entry=state.entries[state.used];entry.original=reinterpret_cast<Function>(callback);
    entry.owner=reinterpret_cast<uintptr_t>(owner);entry.address=reinterpret_cast<uintptr_t>(callback);
    auto* wrapped=reinterpret_cast<void*>(functions[state.used++]);state.wrapped.emplace(callback,wrapped);
    ngx_cost::callback_summary=&Summary;
    return wrapped;
}
inline void* Registered(reshade::addon_event event,void* callback) {
    if(!ngx_cost::Enabled() || event!=reshade::addon_event::present)return callback;
    auto& state=State();std::scoped_lock lock(state.mutex);
    const auto found=state.wrapped.find(callback);return found==state.wrapped.end()?callback:found->second;
}
inline void* Original(reshade::addon_event event,void* callback) {
    if(event!=reshade::addon_event::present)return callback;
    auto& state=State();std::scoped_lock lock(state.mutex);
    for(const auto& [original,forwarded]:state.wrapped)if(forwarded==callback)return original;
    return callback;
}
}
