#pragma once

namespace ngx_output::driver12 {
// Published opaque NVAPI call contract. Observe the runtime's existing launch;
// never inspect kernel parameters, link the SDK or submit additional work.
using Chain=int(__cdecl*)(ID3D12GraphicsCommandList*,const void*,unsigned);
inline Chain chain=nullptr;
inline bool reported=false;
inline int __cdecl LaunchChain(ID3D12GraphicsCommandList* list,const void* kernels,unsigned count) {
    const auto result=chain(list,kernels,count);
    const auto error=GetLastError();
    {
        std::scoped_lock lock(mutex);
        // The API caller may pass the known proxy while its queue submits the
        // native list. Use that explicit pair, never just a common device or
        // the fact that some work happened during a successful NGX request.
        const bool matches=recording && ngx && (list==ngx_list || list==ngx_proxy_list);
        if(result==0 && count && matches)Write(ngx_list,64,false);
        if(!reported) {
            reported=true;
            twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)
                <<"{\"event\":\"host_driver_compute_observed\",\"api\":\"NvAPI_D3D12_LaunchCuKernelChain\""
                <<",\"list\":"<<reinterpret_cast<uintptr_t>(list)
                <<",\"contract_list\":"<<reinterpret_cast<uintptr_t>(ngx_list)
                <<",\"proxy_list\":"<<reinterpret_cast<uintptr_t>(ngx_proxy_list)
                <<",\"result\":"<<result<<",\"work_count\":"<<count
                <<",\"matched_ngx_window\":"<<(matches?"true":"false")<<"}"<<std::endl;
        }
    }
    SetLastError(error);return result;
}
inline void Install() {
    if(chain)return;
    const auto module=GetModuleHandleW(L"nvapi64.dll");if(!module)return;
    using Query=void*(__cdecl*)(unsigned);
    const auto query=reinterpret_cast<Query>(GetProcAddress(module,"nvapi_QueryInterface"));if(!query)return;
    if(auto entry=query(0x24973538))HookAddress(entry,reinterpret_cast<void*>(&LaunchChain),chain);
}
}
