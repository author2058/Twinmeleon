#pragma once
#include <d3d12.h>
#include <atomic>
#include <mutex>
#include <stdexcept>

namespace ngx_resources {
// Explicit experiment window around the observed 8-byte game UAV buffers.
// The 128-byte scope is not a product support limit or a provider allowlist.
inline bool ObservationBuffer(const D3D12_RESOURCE_DESC& desc) {
    return desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER && desc.Width && desc.Width<=128 &&
        (desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)!=0;
}
inline constexpr GUID observation_identity_key={0xb75b71b5,0xc16e,0x442a,{0x86,0x51,0x36,0xec,0xb8,0xd1,0x79,0xa4}};
inline unsigned long long ObservationIdentity(ID3D12Resource* resource) {
    // Private data dies with the public object. Reused addresses must never
    // inherit another object's mirror; no owning reference is kept here.
    static std::mutex mutex;
    static unsigned long long next=0;
    std::scoped_lock lock(mutex);
    unsigned long long identity=0;UINT bytes=sizeof(identity);
    if(SUCCEEDED(resource->GetPrivateData(observation_identity_key,&bytes,&identity)) && identity)return identity;
    identity=++next;
    if(FAILED(resource->SetPrivateData(observation_identity_key,sizeof(identity),&identity)))
        throw std::runtime_error("Observation resource identity could not be stored");
    return identity;
}
}
