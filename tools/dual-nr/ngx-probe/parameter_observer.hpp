#pragma once
#include <windows.h>
#include "parameter_values.hpp"
#include <array>
#include <bit>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <algorithm>
#include <stdexcept>

// Observe the public C++ parameter ABI without replacing parameter identities.
// Slot positions come from our compiler's interface, never a vendor RVA.
namespace ngx_parameters {
#define TWMN_PARAMETER_TYPES(X) \
    X(ull,unsigned long long) X(floating,float) X(real,double) X(uint,unsigned) \
    X(integer,int) X(d3d11,ID3D11Resource*) X(d3d12,ID3D12Resource*) X(pointer,void*)
struct Layout : ngx_abi::Parameters {
#define TWMN_LAYOUT(kind,type) void Set(const char*,type) override {} ngx_abi::Result Get(const char*,type*) const override { return ngx_abi::success; }
    TWMN_PARAMETER_TYPES(TWMN_LAYOUT)
#undef TWMN_LAYOUT
    void Reset() override {}
};
inline constexpr size_t methods=17; // Eight Set, eight Get, Reset in the public ABI.
inline thread_local bool slot_called=false;
template<class T> void SlotMarker(ngx_abi::Parameters*,const char*,T) { slot_called=true; }
template<class T> __declspec(noinline) void DispatchSet(ngx_abi::Parameters* object,const char* name,T value) { object->Set(name,value); }
template<class T> size_t LocateSet() {
    Layout object; auto original=*reinterpret_cast<void***>(&object);
    std::array<void*,methods+1> copy;
    std::copy_n(original-1,copy.size(),copy.begin()); // Preserve MSVC RTTI prefix.
    for(size_t i=0;i<methods;++i) {
        copy[i+1]=reinterpret_cast<void*>(&SlotMarker<T>);
        *reinterpret_cast<void***>(&object)=copy.data()+1; slot_called=false;
        DispatchSet(&object,"layout",T{});
        *reinterpret_cast<void***>(&object)=original; copy[i+1]=original[i];
        if(slot_called) return i;
    }
    throw std::runtime_error("Public NGX Set slot was not found in compiler interface");
}
template<class T> size_t SetSlot() { static const auto slot=LocateSet<T>(); return slot; }
struct Entry {
    void** original=nullptr;
    std::array<void*,methods+1> table{};
    Snapshot state;
    std::map<std::string,Value> values;
    std::recursive_mutex mutex;
};
inline std::mutex registry_mutex;
inline std::map<ngx_abi::Parameters*,std::shared_ptr<Entry>> registry;
inline unsigned long long next_id=0;
inline void(*report)(const char*,ngx_abi::Parameters*,const Snapshot&,const Value*)=nullptr;
inline std::shared_ptr<Entry> Find(ngx_abi::Parameters* object) {
    std::scoped_lock lock(registry_mutex); return registry.at(object);
}
template<class T> void ObserveSet(ngx_abi::Parameters* object,const char* name,T value) {
    const auto entry=Find(object); std::scoped_lock lock(entry->mutex);
    using Call=void(*)(ngx_abi::Parameters*,const char*,T);
    reinterpret_cast<Call>(entry->original[SetSlot<T>()])(object,name,value);
    if(!name) throw std::runtime_error("NGX Set returned with a null parameter name");
    Value captured{std::string(name),Type<T>::value,Bits(value),++entry->state.sets};
    entry->values[captured.name]=captured;
    if(report) report("parameter_set",object,entry->state,&captured);
}
inline void ObserveReset(ngx_abi::Parameters* object) {
    const auto entry=Find(object); std::scoped_lock lock(entry->mutex);
    ++entry->state.resets; entry->values.clear();
    reinterpret_cast<void(*)(ngx_abi::Parameters*)>(entry->original[16])(object);
    if(report) report("parameter_reset",object,entry->state,nullptr);
}
inline bool Attach(ngx_abi::Parameters* object,bool from_factory,bool prepopulated) {
    if(!object) throw std::runtime_error("Cannot observe null NGX parameters");
    std::scoped_lock lock(registry_mutex);
    if(auto found=registry.find(object);found!=registry.end() && *reinterpret_cast<void***>(object)==found->second->table.data()+1) { found->second->state.prepopulated|=from_factory && prepopulated; return false; }
    const auto entry=std::make_shared<Entry>(); entry->original=*reinterpret_cast<void***>(object);
    std::copy_n(entry->original-1,entry->table.size(),entry->table.begin());
    entry->state.id=++next_id; entry->state.from_factory=from_factory; entry->state.prepopulated=prepopulated;
#define TWMN_HOOK(kind,type) entry->table[SetSlot<type>()+1]=reinterpret_cast<void*>(&ObserveSet<type>);
    TWMN_PARAMETER_TYPES(TWMN_HOOK)
#undef TWMN_HOOK
    entry->table[17]=reinterpret_cast<void*>(&ObserveReset);
    registry[object]=entry;
    InterlockedExchangePointer(reinterpret_cast<void**>(object),entry->table.data()+1);
    if(report) report("parameter_observed",object,entry->state,nullptr);
    return true;
}
inline Snapshot Capture(ngx_abi::Parameters* object,CaptureScope scope=CaptureScope::all) {
    const auto entry=Find(object); std::scoped_lock lock(entry->mutex);
    auto snapshot=entry->state;
    for(const auto& [name,value]:entry->values)
        if(scope==CaptureScope::all || !NativePresentationParameter(name))snapshot.values.push_back(value);
    std::sort(snapshot.values.begin(),snapshot.values.end(),[](const Value& a,const Value& b){return a.order<b.order;});
    return snapshot;
}
inline void Detach(ngx_abi::Parameters* object) {
    std::shared_ptr<Entry> entry;
    { std::scoped_lock lock(registry_mutex); const auto found=registry.find(object); if(found==registry.end()) return; entry=found->second; registry.erase(found); }
    std::scoped_lock lock(entry->mutex);
    InterlockedExchangePointer(reinterpret_cast<void**>(object),entry->original);
    if(report) report("parameter_destroy",object,entry->state,nullptr);
}
#undef TWMN_PARAMETER_TYPES
}
