#pragma once
#include "d3d12_root_signature_layout.hpp"
#include <type_traits>

// The signature owns its metadata, including signatures created before the
// lazy discovery observer. This is process-local API metadata, not disk data.
namespace twinmeleon::d3d12_root_signature_metadata {
inline constexpr GUID key{0x2dd42067,0x0ab8,0x4a1f,{0x9c,0xba,0x64,0x1f,0x53,0x2b,0x15,0xd9}};
struct Metadata {
    d3d12_root_signature_layout tables;
    UINT parameter_count=0;
    UINT64 srv_parameters=0,uav_parameters=0,cbv_parameters=0;
};
static_assert(std::is_trivially_copyable_v<Metadata>);
inline HRESULT Store(ID3D12RootSignature *signature,const Metadata &metadata) noexcept {
    return signature->SetPrivateData(key,sizeof(metadata),&metadata);
}
inline bool Read(ID3D12RootSignature *signature,Metadata &metadata) noexcept {
    if(!signature)return false;
    UINT bytes=sizeof(metadata);
    return SUCCEEDED(signature->GetPrivateData(key,&bytes,&metadata)) && bytes==sizeof(metadata);
}
inline d3d12_root_signature_layout ResolveTables(ID3D12RootSignature *signature,
    const d3d12_root_signature_layout &recorded) noexcept {
    if(recorded.state()!=d3d12_root_signature_layout::status::unavailable)return recorded;
    Metadata metadata;
    return Read(signature,metadata)?metadata.tables:recorded;
}
}
