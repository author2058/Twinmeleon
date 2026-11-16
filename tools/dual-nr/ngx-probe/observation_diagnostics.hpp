#pragma once
#include "../diagnostic_logging.hpp"
#include <d3d12.h>
#include <iostream>
#include <mutex>
#include <set>
#include <tuple>

namespace ngx_observation_audit {
// Opt-in metadata only. The public object's private data follows its actual
// lifetime, including a plugin AddRef after the transport drops its own ref.
inline constexpr GUID origin_key={0x8f0fb5ee,0x31d4,0x4db5,{0xb2,0x67,0x6e,0x59,0x1d,0x4b,0xc8,0x29}};
inline constexpr GUID local_key={0xf4f5d431,0xa4df,0x4d95,{0xac,0x51,0xf6,0x81,0xca,0x72,0xf1,0x40}};
struct Origin { unsigned long long creation=0;uintptr_t resource=0; };
inline void(*source_report)(const char*,const std::string&)=nullptr;
inline std::string ScopeText(const std::wstring& scope) {
    // InputScope's generated ASCII lane/epoch text is also valid UTF-8.
    std::string result;for(wchar_t c:scope)result.push_back(static_cast<char>(c));return result;
}
inline bool Enabled() {
    static const bool selected=[] {wchar_t value[2]{};return GetEnvironmentVariableW(L"TWINMELEON_GPU_RESOURCE_AUDIT",value,2)==1 && value[0]==L'1';}();
    return selected && twmn_diagnostics::Detailed();
}
inline void OriginTag(ID3D12Resource* snapshot,ID3D12Resource* source,unsigned long long creation) {
    if(!Enabled())return;
    const Origin origin{creation,reinterpret_cast<uintptr_t>(source)};
    snapshot->SetPrivateData(origin_key,sizeof(origin),&origin);
}
inline void SourceBinding(ID3D12Resource* snapshot,unsigned long long id,const std::wstring& scope) {
    if(!Enabled() || !source_report)return;
    Origin origin;UINT size=sizeof(origin);
    const auto result=snapshot->GetPrivateData(origin_key,&size,&origin);
    // InputScope is generated ASCII (lane/epoch), not an external file path.
    source_report("source_resource_audit_copy_identity",",\"id\":"+std::to_string(id)
        +",\"creation\":"+std::to_string(origin.creation)+",\"resource\":"+std::to_string(origin.resource)
        +",\"scope\":\""+ScopeText(scope)+"\",\"tag_hresult\":"+std::to_string(result));
}
inline void HostBinding(ID3D12Resource* local,unsigned long long id,const std::wstring& scope) {
    if(!Enabled())return;
    const auto result=local->SetPrivateData(local_key,sizeof(id),&id);
    twmn_diagnostics::Record(std::cout)<<"{\"event\":\"observation_identity_host\",\"id\":"<<id
        <<",\"resource\":"<<reinterpret_cast<uintptr_t>(local)<<",\"scope\":\""<<ScopeText(scope)
        <<"\",\"tag_hresult\":"<<result<<"}\n";
}
inline void Read(ID3D12Resource* source,UINT64 offset,UINT64 bytes,const void* caller) {
    if(!Enabled())return;
    unsigned long long id=0;UINT size=sizeof(id);
    const bool tagged=SUCCEEDED(source->GetPrivateData(local_key,&size,&id));
    const auto desc=source->GetDesc();
    if(!tagged && (desc.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER || desc.Width>128
        || !(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)))return;
    static std::mutex mutex;static std::set<std::tuple<unsigned long long,uintptr_t,UINT64,UINT64>> seen;
    {std::scoped_lock lock(mutex);if(!seen.emplace(id,reinterpret_cast<uintptr_t>(source),offset,bytes).second)return;}
    HMODULE module=nullptr;uintptr_t base=0;
    if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(caller),&module))base=reinterpret_cast<uintptr_t>(module);
    twmn_diagnostics::Record(std::cout)<<"{\"event\":\""<<(tagged?"observation_identity_read":"observation_identity_unmapped_read")<<"\",\"id\":"<<id
        <<",\"resource\":"<<reinterpret_cast<uintptr_t>(source)<<",\"offset\":"<<offset<<",\"bytes\":"<<bytes
        <<",\"resource_bytes\":"<<desc.Width
        <<",\"caller_module_base\":"<<base<<",\"caller\":"<<reinterpret_cast<uintptr_t>(caller)<<"}\n";
}
}
