#include "d3d12_jitter_observer.hpp"
#include "jitter_descriptor_copy.hpp"
#include "jitter_session_policy.hpp"
#include "../../discovery/d3d12_action_hook_state.hpp"
#include <reshade.hpp>
#include <map>
#include <mutex>
#include <tuple>

namespace twinmeleon
{
namespace
{
using namespace reshade;
jitter_session_policy session;
bool callbacks_registered=false;
struct parameter
{
    UINT constants=0;
    std::vector<api::descriptor_range> cbvs;
};
struct device_state
{
    std::map<UINT64,std::vector<parameter>> layouts;
    detail::jitter_descriptor_cache descriptors;
};
std::mutex observer_mutex;
std::map<api::device *,device_state> devices;
std::map<std::tuple<UINT64,UINT64,UINT,UINT>,std::vector<UINT>> root_values;
bool dx12(api::device *device) { return device && device->get_api()==api::device_api::d3d12; }
std::pair<UINT64,UINT> key(api::device *device,api::descriptor_table table,UINT binding)
{
    api::descriptor_heap heap={}; UINT offset=0;
    device->get_descriptor_heap_offset(table,binding,0,&heap,&offset);
    return {heap.handle,offset};
}
UINT stage(api::shader_stage stages)
{ return (static_cast<UINT>(stages)&static_cast<UINT>(api::shader_stage::compute))!=0?1U:0U; }
bool observation_enabled()
{
    if(!session.active()) return false;
    const auto *recorder=active_recorder.load(std::memory_order_acquire);
    return recorder && recorder->observation_enabled() && recorder->jitter_enabled();
}
UINT slot(UINT root,UINT offset,UINT kind)
{
    // Root parameter (6 bits), descriptor-table offset (22 bits), source kind.
    // Unlike DX11, a DX12 CBV belongs to a root binding, not a per-stage b-slot.
    return (root<<24)|(offset<<2)|kind;
}
void emit(api::command_list *list,api::shader_stage stages,UINT root,UINT offset,UINT kind,
    const api::buffer_range &range)
{
    if(!session.active()) return;
    auto *recorder=active_recorder.load(std::memory_order_acquire);
    if(!recorder || !range.buffer.handle || root>=64 || offset>=0x400000) return;
    auto *buffer=reinterpret_cast<ID3D12Resource *>(range.buffer.handle);
    const auto desc=buffer->GetDesc();
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER || range.offset>=desc.Width) return;
    const auto bytes=static_cast<UINT>(std::min<UINT64>(
        std::min(range.size,desc.Width-range.offset),65536));
    recorder->observe_jitter_binding(reinterpret_cast<ID3D12GraphicsCommandList *>(list->get_native()),
        stage(stages),slot(root,offset,kind),buffer,range.offset,bytes);
}
void init_layout(api::device *device,UINT count,const api::pipeline_layout_param *params,api::pipeline_layout layout)
{
    if(!session.active() || suppress_device_observation || !dx12(device)) return;
    std::scoped_lock lock(observer_mutex);
    if(!session.active()) return;
    auto &out=devices[device].layouts[layout.handle]; out.resize(count);
    for(UINT p=0;p<count;++p)
    {
        const auto &v=params[p];
        if(v.type==api::pipeline_layout_param_type::push_constants) out[p].constants=v.push_constants.count;
        if(v.type==api::pipeline_layout_param_type::descriptor_table)
            for(UINT r=0;r<v.descriptor_table.count;++r)
                if(v.descriptor_table.ranges[r].type==api::descriptor_type::constant_buffer)
                    out[p].cbvs.push_back(v.descriptor_table.ranges[r]);
        if(v.type==api::pipeline_layout_param_type::descriptor_table_with_flags)
            for(UINT r=0;r<v.descriptor_table_with_flags.count;++r)
                if(v.descriptor_table_with_flags.ranges[r].type==api::descriptor_type::constant_buffer)
                    out[p].cbvs.push_back(v.descriptor_table_with_flags.ranges[r]);
    }
}
void destroy_layout(api::device *device,api::pipeline_layout layout)
{
    if(!session.active() || !dx12(device)) return;
    std::scoped_lock lock(observer_mutex);
    if(!session.active()) return;
    devices[device].layouts.erase(layout.handle);
    std::erase_if(root_values,[&](const auto &v) { return std::get<1>(v.first)==layout.handle; });
}
void destroy_device(api::device *device)
{
    if(!session.active()) return;
    std::scoped_lock lock(observer_mutex); devices.erase(device);
}
void destroy_resource(api::device *device,api::resource resource)
{
    if(!session.active() || !dx12(device)) return;
    std::scoped_lock lock(observer_mutex);
    if(!session.active()) return;
    const auto state=devices.find(device);
    if(state!=devices.end())state->second.descriptors.destroy_resource(resource);
}
bool update(api::device *device,UINT count,const api::descriptor_table_update *updates)
{
    if(!session.active() || suppress_device_observation || !dx12(device)) return false;
    std::scoped_lock lock(observer_mutex);
    if(!session.active()) return false;
    auto &descriptors=devices[device].descriptors;
    for(UINT u=0;u<count;++u)
    {
        const auto &v=updates[u];
        if(!v.count) continue;
        // Preserve only CBVs for this enabled session. An SRV/UAV write
        // only invalidates old CBVs in that range; never walk its every slot.
        if(v.type!=api::descriptor_type::constant_buffer && descriptors.values().empty()) continue;
        const auto first=key(device,v.table,v.binding+v.array_offset);
        if(v.type!=api::descriptor_type::constant_buffer) {
            descriptors.erase_range(first,v.count);
            continue;
        }
        const auto *ranges=static_cast<const api::buffer_range *>(v.descriptors);
        for(UINT i=0;i<v.count;++i)
            descriptors.update({first.first,first.second+i},ranges[i]);
    }
    return false; // Observation must not suppress the game's descriptor write.
}
bool copy(api::device *device,UINT count,const api::descriptor_table_copy *copies)
{
    if(!session.active() || suppress_device_observation || !dx12(device)) return false;
    std::scoped_lock lock(observer_mutex);
    if(!session.active()) return false;
    auto &descriptors=devices[device].descriptors;
    if(descriptors.values().empty()) return false;
    for(UINT c=0;c<count;++c)
    {
        const auto &v=copies[c];
        if(!v.count) continue;
        // D3D12 descriptor tables are contiguous: resolve each range once,
        // then visit only cached CBVs rather than every copied SRV/UAV slot.
        descriptors.copy(
            key(device,v.source_table,v.source_binding+v.source_array_offset),
            key(device,v.dest_table,v.dest_binding+v.dest_array_offset),v.count);
    }
    return false;
}
void push(api::command_list *list,api::shader_stage stages,api::pipeline_layout,UINT root,
    const api::descriptor_table_update &v)
{
    if(suppress_device_observation || !observation_enabled() || !dx12(list->get_device()) || v.type!=api::descriptor_type::constant_buffer) return;
    const auto *ranges=static_cast<const api::buffer_range *>(v.descriptors);
    for(UINT i=0;i<v.count;++i) emit(list,stages,root,v.binding+i,1,ranges[i]);
}
void bind(api::command_list *list,api::shader_stage stages,api::pipeline_layout layout,
    UINT first,UINT count,const api::descriptor_table *tables,UINT,const UINT *)
{
    auto *device=list->get_device(); if(suppress_device_observation || !observation_enabled() || !dx12(device)) return;
    std::unique_lock lock(observer_mutex);
    if(!session.active()) return;
    std::vector<std::tuple<UINT,UINT,api::buffer_range>> observed;
    auto &state=devices[device]; auto layout_it=state.layouts.find(layout.handle);
    if(layout_it==state.layouts.end()) return;
    for(UINT i=0;i<count && first+i<layout_it->second.size();++i)
        for(const auto &r:layout_it->second[first+i].cbvs)
        {
            const auto base=key(device,tables[i],0);
            const auto& descriptors=state.descriptors.values();
            auto it=descriptors.lower_bound({base.first,base.second+r.binding});
            while(it!=descriptors.end() && it->first.first==base.first)
            {
                const UINT offset=it->first.second-base.second;
                if(r.count!=UINT32_MAX && static_cast<UINT64>(offset)>=static_cast<UINT64>(r.binding)+r.count) break;
                observed.emplace_back(first+i,offset,it->second); ++it;
            }
        }
    lock.unlock();
    for(const auto &[root,offset,range]:observed) emit(list,stages,root,offset,2,range);
}
void constants(api::command_list *list,api::shader_stage stages,api::pipeline_layout layout,
    UINT root,UINT first,UINT count,const void *values)
{
    auto *device=list->get_device(); if(suppress_device_observation || !observation_enabled() || !dx12(device)) return;
    std::unique_lock lock(observer_mutex);
    if(!session.active()) return;
    const auto it=devices[device].layouts.find(layout.handle);
    if(it==devices[device].layouts.end() || root>=it->second.size()) return;
    const UINT size=it->second[root].constants;
    if(first>size || count>size-first || size>64) return;
    auto &stored=root_values[{list->get_native(),layout.handle,root,stage(stages)}];
    if(stored.size()!=size) stored.assign(size,0x7fc00000);
    std::memcpy(stored.data()+first,values,count*4);
    const auto snapshot=stored;
    lock.unlock();
    if(auto *recorder=active_recorder.load(std::memory_order_acquire); recorder && session.active())
        recorder->observe_jitter_values(reinterpret_cast<ID3D12GraphicsCommandList *>(list->get_native()),
            stage(stages),slot(root,0,3),std::as_bytes(std::span(snapshot)));
}
void reset(api::command_list *list)
{
    if(!session.active() || !dx12(list->get_device())) return;
    std::scoped_lock lock(observer_mutex);
    std::erase_if(root_values,[&](const auto &v) { return std::get<0>(v.first)==list->get_native(); });
}
}
#define JITTER_EVENT(action,event,callback) action<addon_event::event>(callback)
bool jitter_session_enabled() { return session.active(); }
bool jitter_session_restart_required(bool requested) { return session.restart_required(requested); }
void disable_jitter_session()
{
    session.disable();
    // Drain callbacks that passed the first check, then discard their metadata.
    // Writers recheck under this same lock, so they cannot refill a disabled cache.
    std::scoped_lock lock(observer_mutex);
    devices.clear();
    root_values.clear();
}
void register_d3d12_jitter_observer(bool startup_enabled)
{
    session.start(startup_enabled);
    reshade::log::message(reshade::log::level::info,startup_enabled ?
        "Twmn jitter observation: startup enabled; callbacks registered." :
        "Twmn jitter observation: startup disabled; callbacks not registered.");
    if(!startup_enabled) return;
    callbacks_registered=true;
    JITTER_EVENT(reshade::register_event,init_pipeline_layout,init_layout);
    JITTER_EVENT(reshade::register_event,destroy_pipeline_layout,destroy_layout);
    JITTER_EVENT(reshade::register_event,destroy_device,destroy_device);
    JITTER_EVENT(reshade::register_event,destroy_resource,destroy_resource);
    JITTER_EVENT(reshade::register_event,update_descriptor_tables,update);
    JITTER_EVENT(reshade::register_event,copy_descriptor_tables,copy);
    JITTER_EVENT(reshade::register_event,push_descriptors,push);
    JITTER_EVENT(reshade::register_event,bind_descriptor_tables,bind);
    JITTER_EVENT(reshade::register_event,push_constants,constants);
    JITTER_EVENT(reshade::register_event,reset_command_list,reset);
    JITTER_EVENT(reshade::register_event,destroy_command_list,reset);
}
void unregister_d3d12_jitter_observer()
{
    if(!callbacks_registered) return;
    callbacks_registered=false;
    JITTER_EVENT(reshade::unregister_event,init_pipeline_layout,init_layout);
    JITTER_EVENT(reshade::unregister_event,destroy_pipeline_layout,destroy_layout);
    JITTER_EVENT(reshade::unregister_event,destroy_device,destroy_device);
    JITTER_EVENT(reshade::unregister_event,destroy_resource,destroy_resource);
    JITTER_EVENT(reshade::unregister_event,update_descriptor_tables,update);
    JITTER_EVENT(reshade::unregister_event,copy_descriptor_tables,copy);
    JITTER_EVENT(reshade::unregister_event,push_descriptors,push);
    JITTER_EVENT(reshade::unregister_event,bind_descriptor_tables,bind);
    JITTER_EVENT(reshade::unregister_event,push_constants,constants);
    JITTER_EVENT(reshade::unregister_event,reset_command_list,reset);
    JITTER_EVENT(reshade::unregister_event,destroy_command_list,reset);
}
#undef JITTER_EVENT
}
