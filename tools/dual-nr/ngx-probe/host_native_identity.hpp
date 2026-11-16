#pragma once
#include "native_call_thunk.hpp"
#include "native_entry_hook.hpp"
#include "../diagnostic_logging.hpp"
#include <MinHook.h>
#include <iostream>

namespace ngx_host::native_identity {
// Streamline's documented native-interface query. The host's public list is a
// ReShade proxy, so expose the same native identity to submission observers.
// No SL object layout, SDK implementation or plugin identity is involved.
inline constexpr GUID query={0xadec44e2,0x61f0,0x45c3,{0xad,0x9f,0x1b,0x37,0x37,0x92,0x84,0xff}};
inline IUnknown* facade=nullptr;
inline IUnknown* native=nullptr;
inline void* original=nullptr;
inline twmn_native_call::Thunk* thunk=nullptr;
inline HRESULT Accepted(){return S_OK;}
inline HRESULT InvalidOutput(){return E_POINTER;}
inline void* Select(void*,uintptr_t* arguments,uintptr_t*) {
    const auto error=GetLastError();
    struct Restore {DWORD value;~Restore(){SetLastError(value);}} restore{error};
    if(arguments[0]!=reinterpret_cast<uintptr_t>(facade) || !native || !arguments[1]
        || !IsEqualGUID(*reinterpret_cast<const GUID*>(arguments[1]),query))return original;
    if(!arguments[2])return reinterpret_cast<void*>(&InvalidOutput);
    native->AddRef();*reinterpret_cast<IUnknown**>(arguments[2])=native;
    return reinterpret_cast<void*>(&Accepted);
}
inline void Bind(IUnknown* public_list,IUnknown* native_list) {
    if(!public_list || !native_list || public_list==native_list)return;
    if(!thunk) {
        const auto target=(*reinterpret_cast<void***>(public_list))[0];
        thunk=new twmn_native_call::Thunk; // late DLL detach may still query it
        thunk->Init(nullptr,reinterpret_cast<void*>(&Select),nullptr,true);
        auto status=MH_CreateHook(target,thunk->memory,&original);
        if(status!=MH_OK)throw std::runtime_error("Native identity hook create status="+std::to_string(status));
        twmn_native_entry::Activate(target,"Native list identity");
    }
    facade=public_list;native=native_list;
    twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)
        <<"{\"event\":\"host_native_list_identity\",\"public\":"<<reinterpret_cast<uintptr_t>(facade)
        <<",\"native\":"<<reinterpret_cast<uintptr_t>(native)<<",\"scope\":\"bound_host_list\"}"<<std::endl;
}
inline void Clear(){facade=nullptr;native=nullptr;}
struct Binding {
    bool enabled;
    Binding(IUnknown* public_list,IUnknown* native_list,bool provide_query=true):enabled(provide_query){if(enabled)Bind(public_list,native_list);}
    ~Binding(){if(enabled)Clear();}
    Binding(const Binding&)=delete;
    Binding& operator=(const Binding&)=delete;
};
}
