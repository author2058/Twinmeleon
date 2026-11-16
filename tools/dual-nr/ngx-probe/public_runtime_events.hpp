#pragma once
#include <reshade_events.hpp>
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <set>
#include <vector>
#include <algorithm>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include "native_call_thunk.hpp"

namespace ngx_public_events {
using Event=reshade::addon_event;
using Runtime=reshade::api::effect_runtime;
inline bool enabled=false;
inline void(*initialized)(Runtime*)=nullptr;
inline void(*before_gui)(Runtime*)=nullptr;
inline void(*destroyed)(Runtime*)=nullptr;
inline void(*effects_finished)(Runtime*,reshade::api::command_list*,reshade::api::resource_view,reshade::api::resource_view)=nullptr;
inline std::atomic<reshade::api::device*> seen_device=nullptr;
inline std::atomic<reshade::api::command_queue*> seen_queue=nullptr;
struct Callback {void* owner;void* original;void* forwarded;};
struct RuntimeCallback {Event event{};void* original=nullptr;void* forwarded=nullptr;void* owner=nullptr;bool active=false;unsigned order=0;twmn_native_call::Thunk thunk;};
struct State {
    std::recursive_mutex mutex;
    std::set<void*> addons;
    std::array<std::atomic<std::shared_ptr<const std::vector<Callback>>>,5> native;
    std::vector<std::unique_ptr<RuntimeCallback>> callbacks;
    unsigned order=0;
    std::atomic<RuntimeCallback*> overlay_last=nullptr,destroy_last=nullptr,effects_last=nullptr;
};
inline State& Get(){static auto* state=new State;return *state;}
inline int NativeIndex(Event event) {
    switch(event){case Event::init_device:return 0;case Event::destroy_device:return 1;case Event::init_command_queue:return 2;case Event::destroy_command_queue:return 3;case Event::present:return 4;default:return -1;}
}
template<class T> void Notify(RuntimeCallback& entry,T* object) {
    auto& state=Get();
    const bool last_overlay=state.overlay_last.load()==&entry,last_destroy=state.destroy_last.load()==&entry;
    if constexpr(std::is_same_v<T,reshade::api::device>)seen_device=object;
    else if constexpr(std::is_same_v<T,reshade::api::command_queue>)seen_queue=object;
    else if(entry.event==Event::init_effect_runtime && initialized)initialized(object);
    reinterpret_cast<void(*)(T*)>(entry.original)(object);
    if constexpr(std::is_same_v<T,Runtime>) {
        if(entry.event==Event::reshade_overlay && last_overlay && before_gui)before_gui(object);
        if(entry.event==Event::destroy_effect_runtime && last_destroy && destroyed)destroyed(object);
    }
}
inline uintptr_t Forward(RuntimeCallback* entry,const uintptr_t* arguments,const uintptr_t*) {
    if(entry->event==Event::init_device)Notify(*entry,reinterpret_cast<reshade::api::device*>(arguments[0]));
    else if(entry->event==Event::init_command_queue)Notify(*entry,reinterpret_cast<reshade::api::command_queue*>(arguments[0]));
    else if(entry->event==Event::reshade_finish_effects) {
        auto* runtime=reinterpret_cast<Runtime*>(arguments[0]);auto* commands=reinterpret_cast<reshade::api::command_list*>(arguments[1]);
        const reshade::api::resource_view linear{arguments[2]},srgb{arguments[3]};const bool last=Get().effects_last.load()==entry;
        using Call=void(*)(Runtime*,reshade::api::command_list*,reshade::api::resource_view,reshade::api::resource_view);
        reinterpret_cast<Call>(entry->original)(runtime,commands,linear,srgb);
        if(last && effects_finished)effects_finished(runtime,commands,linear,srgb);
    } else Notify(*entry,reinterpret_cast<Runtime*>(arguments[0]));
    return 0;
}
inline void* Wrap(Event event,void* callback,bool registering) {
    if(!enabled || !callback || (event!=Event::init_device && event!=Event::init_command_queue && event!=Event::init_effect_runtime && event!=Event::destroy_effect_runtime && event!=Event::reshade_overlay && event!=Event::reshade_finish_effects))return callback;
    auto& state=Get();std::scoped_lock lock(state.mutex);
    auto found=std::find_if(state.callbacks.begin(),state.callbacks.end(),[&](const auto& entry){return entry->event==event && entry->original==callback;});
    if(found==state.callbacks.end()) {
        if(!registering)return callback;
        auto entry=std::make_unique<RuntimeCallback>();entry->event=event;entry->original=callback;
        entry->thunk.InitResult(entry.get(),reinterpret_cast<void*>(&Forward));entry->forwarded=entry->thunk.memory;
        state.callbacks.push_back(std::move(entry));return state.callbacks.back()->forwarded;
    }
    return (*found)->forwarded;
}
inline void* Original(Event event,void* callback) {
    auto& state=Get();std::scoped_lock lock(state.mutex);
    for(const auto& entry:state.callbacks)if(entry->event==event && entry->forwarded==callback)return entry->original;
    return callback;
}
inline void LastCallbacks(State& state) {
    RuntimeCallback* overlay=nullptr;RuntimeCallback* destroy=nullptr;RuntimeCallback* effects=nullptr;
    for(const auto& item:state.callbacks){auto& entry=*item;if(!entry.active)continue;
        if(entry.event==Event::reshade_overlay && (!overlay || entry.order>overlay->order))overlay=&entry;
        if(entry.event==Event::destroy_effect_runtime && (!destroy || entry.order>destroy->order))destroy=&entry;}
    for(const auto& item:state.callbacks){auto& entry=*item;if(entry.active && entry.event==Event::reshade_finish_effects && (!effects || entry.order>effects->order))effects=&entry;}
    state.overlay_last=overlay;state.destroy_last=destroy;state.effects_last=effects;
}
inline void Addon(void* owner,bool accepted) {if(enabled && accepted){auto& state=Get();std::scoped_lock lock(state.mutex);state.addons.insert(owner);}}
inline void Subscription(bool add,void* owner,Event event,void* original,void* forwarded) {
    if(!enabled)return;auto& state=Get();std::scoped_lock lock(state.mutex);
    if(!state.addons.contains(owner))return;
    const auto index=NativeIndex(event);
    if(index>=0) {
        auto old=state.native[index].load();
        auto next=std::make_shared<std::vector<Callback>>(old?*old:std::vector<Callback>{});
        const auto found=std::find_if(next->begin(),next->end(),[&](const auto& e){return e.owner==owner && e.original==original;});
        if(add && found==next->end())next->push_back({owner,original,forwarded});
        else if(!add && found!=next->end())next->erase(found);
        else return;
        state.native[index].store(std::shared_ptr<const std::vector<Callback>>(next));
    }
    for(const auto& item:state.callbacks){auto& entry=*item;if(entry.event!=event || entry.original!=original)continue;
        if(add && !entry.active){entry.active=true;entry.order=++state.order;entry.owner=owner;}
        else if(!add)entry.active=false;
        break;}
    LastCallbacks(state);
}
inline void RemoveAddon(void* owner) {
    if(!enabled)return;auto& state=Get();std::scoped_lock lock(state.mutex);state.addons.erase(owner);
    for(auto& slot:state.native){auto old=slot.load();if(!old)continue;auto next=std::make_shared<std::vector<Callback>>(*old);
        std::erase_if(*next,[&](const auto& entry){return entry.owner==owner;});slot.store(std::shared_ptr<const std::vector<Callback>>(next));}
    for(const auto& entry:state.callbacks)if(entry->owner==owner)entry->active=false;
    LastCallbacks(state);
}
inline void RestoreOriginals(void(*register_event)(void*,Event,void*),void(*unregister_event)(void*,Event,void*)) {
    if(!enabled)return;
    auto& state=Get();std::scoped_lock lock(state.mutex);enabled=false;
    std::vector<RuntimeCallback*> ordered;
    for(const auto& entry:state.callbacks)if(entry->active)ordered.push_back(entry.get());
    std::sort(ordered.begin(),ordered.end(),[](auto* a,auto* b){return a->order<b->order;});
    for(auto* entry:ordered) {
        unregister_event(entry->owner,entry->event,entry->forwarded);
        register_event(entry->owner,entry->event,entry->original);entry->active=false;
    }
    LastCallbacks(state);
}
template<class Function,class... Args> void Dispatch(Event event,Args... args) {
    const auto index=NativeIndex(event);if(index<0)return;
    const auto callbacks=Get().native[index].load();if(!callbacks)return;
    for(const auto& entry:*callbacks)reinterpret_cast<Function>(entry.forwarded)(args...);
}
inline bool HasOverlay(){return Get().overlay_last.load()!=nullptr;}
inline bool HasDestroy(){return Get().destroy_last.load()!=nullptr;}
}
