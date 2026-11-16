#pragma once
#include "driver_mapping.hpp"
#include "ngx_abi.hpp"
#include "driver_shutdown_result.hpp"
#include "native_entry_hook.hpp"
#include <MinHook.h>

namespace ngx_driver::shutdown_adapter {
inline ngx_abi::DriverShutdown original=nullptr;
// The declared caller uses the one-device interface. The driver core export
// also requires a writable result. Keep feature/core ownership with the caller.
inline ngx_abi::Result __cdecl Shutdown(ID3D12Device* device) {
    unsigned output=0;
    auto* destination=shutdown_result::Destination(&output);
    shutdown_result::Scope capture(destination);
    const auto result=original(device,destination);
    std::cout<<"{\"event\":\"host_driver_shutdown_adapter\",\"result\":"<<result<<",\"driver_output\":"<<*destination<<"}"<<std::endl;
    return result;
}
inline void Install(HMODULE runtime,const std::filesystem::path& map) {
    const auto selection=Select(runtime,map); Print(selection);
    const auto target=reinterpret_cast<void*>(GetProcAddress(runtime,"NVSDK_NGX_D3D12_Shutdown1"));
    if(!target) throw std::runtime_error("Driver shutdown adapter export missing");
    twmn_native_entry::Install(target,reinterpret_cast<void*>(&Shutdown),reinterpret_cast<void**>(&original),"driver shutdown adapter");
    std::cout<<"{\"event\":\"host_driver_shutdown_contract\",\"caller_abi\":\"device-only\",\"driver_abi\":"<<std::quoted(selection.abi)<<",\"export\":\"NVSDK_NGX_D3D12_Shutdown1\"}"<<std::endl;
    // Same process lifetime as the input hooks: plugins can call during teardown.
}
}
