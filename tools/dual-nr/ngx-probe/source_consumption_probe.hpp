#pragma once
#include "../../../src/diagnostics/dual_nr_cost_probe.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <vector>

// Opt-in aggregate evidence for the existing source cost probe. It holds no
// COM objects and does not change bindings, submission or GPU retirement.
namespace ngx_source_consumption {
inline constexpr unsigned slots=128;
enum Field { recorded,never_restored,restored,first_restored,inherited,superseded,field_count };
inline std::array<std::array<std::atomic<unsigned long long>,field_count>,slots> by_method{};
enum Total { recordings,unsplit_recordings,splits,clones,state_write_items,
    input_reads,diagnostic_reads,replay_reads,read_entries,lookup_calls,lookup_states,lookup_segments,
    state_new,state_equal,state_changed,total_count };
inline std::array<std::atomic<unsigned long long>,total_count> totals{};
inline std::string Summary();
inline bool Enabled() {
    if(!ngx_cost::Enabled())return false;
    // present_callback_cost is host-only; this source process has its own hook.
    static const bool installed=[] {ngx_cost::callback_summary.store(&Summary);return true;}();
    return installed;
}
inline void Add(Total key,unsigned long long value=1){totals[key].fetch_add(value,std::memory_order_relaxed);}
struct Binding {unsigned method=0,first=0,count=0;};
struct Recording {std::vector<Binding> bindings;size_t consumed=0;unsigned splits=0;};
inline void BindingAdded(Recording& state,unsigned method,unsigned first=0,unsigned count=0) {
    if(Enabled())state.bindings.push_back({method,first,count});
}
inline void Accumulate(Field field,const std::array<unsigned long long,slots>& values) {
    for(unsigned i=0;i<slots;++i)if(values[i])by_method[i][field].fetch_add(values[i],std::memory_order_relaxed);
}
inline void Reset(Recording& state) {
    if(!Enabled())return;
    Add(recordings);if(!state.splits)Add(unsplit_recordings);
    std::array<unsigned long long,slots> all{},unused{};
    for(size_t i=0;i<state.bindings.size();++i){const auto kind=state.bindings[i].method;++all.at(kind);if(i>=state.consumed)++unused.at(kind);}
    Accumulate(recorded,all);Accumulate(never_restored,unused);
    state.bindings.clear();state.consumed=0;state.splits=0;
}
inline bool ExactKey(unsigned method) {
    // Conservative final-state witnesses, not a replacement state model.
    return (method>=20 && method<=25) || method==31 || method==32 ||
        (method>=37 && method<=44) || method==46;
}
inline void Restore(Recording& state,size_t actual_count) {
    if(!Enabled())return;
    if(state.bindings.size()!=actual_count)throw std::runtime_error("Source consumer probe lost binding metadata");
    Add(splits);++state.splits;
    std::array<unsigned long long,slots> all{},fresh{},overwritten{};
    std::set<std::tuple<unsigned,unsigned,unsigned>> seen;
    for(size_t i=state.bindings.size();i>0;--i){
        const auto& b=state.bindings[i-1];++all.at(b.method);if(i-1>=state.consumed)++fresh.at(b.method);
        // Do not infer redundancy across reset/root/heaps validity boundaries.
        if(b.method==11 || b.method==28 || b.method==29 || b.method==30){seen.clear();continue;}
        if(ExactKey(b.method) && !seen.emplace(b.method,b.first,b.count).second)++overwritten.at(b.method);
    }
    Accumulate(restored,all);Accumulate(first_restored,fresh);Accumulate(superseded,overwritten);
    state.consumed=state.bindings.size();
}
inline void Clone(Recording& target,const Recording& source) {
    if(!Enabled())return;
    target=source;Add(clones);std::array<unsigned long long,slots> counts{};
    for(const auto& b:source.bindings)++counts.at(b.method);Accumulate(inherited,counts);
}
enum class ReadPurpose { input,diagnostic,replay };
struct ResourceUse {unsigned long long writes=0;bool input=false,diagnostic=false,replay=false;};
inline std::mutex use_mutex;
inline std::map<const void*,ResourceUse> uses;
inline std::array<unsigned long long,4> retired_writes{};
inline unsigned Classify(const ResourceUse& use){return use.input?0u:use.replay?1u:use.diagnostic?2u:3u;}
template<class Changes> inline void StateWrites(const Changes& changes) {
    if(!Enabled())return;
    Add(state_write_items,changes.size());std::scoped_lock lock(use_mutex);
    for(const auto& item:changes)++uses[item.resource.Get()].writes;
}
inline void StateRead(const void* resource,size_t count,ReadPurpose purpose) {
    if(!Enabled())return;
    Add(purpose==ReadPurpose::input?input_reads:purpose==ReadPurpose::diagnostic?diagnostic_reads:replay_reads);Add(read_entries,count);
    std::scoped_lock lock(use_mutex);auto& use=uses[resource];
    if(purpose==ReadPurpose::input)use.input=true;else if(purpose==ReadPurpose::diagnostic)use.diagnostic=true;else use.replay=true;
}
inline void Forget(const void* resource) {
    if(!Enabled())return;
    std::scoped_lock lock(use_mutex);auto found=uses.find(resource);if(found==uses.end())return;
    retired_writes[Classify(found->second)]+=found->second.writes;uses.erase(found);
}
inline void Lookup(size_t states,size_t segments) {
    if(!Enabled())return;Add(lookup_calls);Add(lookup_states,states);Add(lookup_segments,segments);
}
inline void StateValue(bool known,bool equal) {
    if(Enabled())Add(!known?state_new:equal?state_equal:state_changed);
}
inline std::string Summary() {
    constexpr const char* names[]={"recordings","unsplit_recordings","splits","clones","state_write_items",
        "input_state_reads","diagnostic_state_reads","replay_state_reads","read_entries","commit_lookup_calls","commit_scanned_states","commit_scanned_segments",
        "state_new_values","state_equal_values","state_changed_values"};
    constexpr const char* fields[]={"recorded","never_restored","restored","first_restored","inherited_copies","superseded_at_restore"};
    std::ostringstream out;out<<",\"source_consumption\":{";
    for(unsigned i=0;i<total_count;++i){if(i)out<<',';out<<'\"'<<names[i]<<"\":"<<totals[i].exchange(0);}
    std::array<unsigned long long,4> writes{},resources{};
    {std::scoped_lock lock(use_mutex);writes=retired_writes;retired_writes={};
        for(auto& [resource,use]:uses){const auto kind=Classify(use);writes[kind]+=use.writes;++resources[kind];use.writes=0;}}
    out<<",\"state_write_classes\":[";for(unsigned i=0;i<4;++i){if(i)out<<',';out<<writes[i];}
    out<<"],\"live_resource_classes\":[";for(unsigned i=0;i<4;++i){if(i)out<<',';out<<resources[i];}
    out<<"],\"methods\":[";bool separate=false;
    for(unsigned method=0;method<slots;++method){std::array<unsigned long long,field_count> values{};bool any=false;
        for(unsigned field=0;field<field_count;++field){values[field]=by_method[method][field].exchange(0);any|=values[field]!=0;}
        if(!any)continue;if(separate)out<<',';separate=true;out<<"{\"slot\":"<<method;
        for(unsigned field=0;field<field_count;++field)out<<",\""<<fields[field]<<"\":"<<values[field];out<<'}';}
    out<<"]}";return out.str();
}
}
