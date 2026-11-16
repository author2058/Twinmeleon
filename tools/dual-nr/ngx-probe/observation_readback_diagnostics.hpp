#pragma once
#include "../diagnostic_logging.hpp"
#include <reshade_events.hpp>
#include <d3d12.h>
#include <map>
#include <mutex>
#include <cstring>
#include <iostream>

namespace ngx_readback_audit {
// Observe existing small-buffer copies and the consumer's own CPU mapping.
// No new GPU readback, fence, owning resource reference or plugin-specific filter.
inline bool Enabled() {
    static const bool selected=[] {wchar_t value[2]{};return GetEnvironmentVariableW(L"TWINMELEON_OBSERVATION_VALUES",value,2)==1 && value[0]==L'1';}();
    return selected && twmn_diagnostics::Detailed();
}
inline void(*emit)(const char*,const std::string&)=nullptr;
struct Sample { uint64_t source=0,offset=0,bytes=0,recorded_tick=0,copy=0,maps=0,value=0;bool sampled=false; };
inline std::mutex mutex;
inline std::map<uint64_t,std::map<uint64_t,Sample>> buffers;
inline bool Copy(reshade::api::command_list* commands,reshade::api::resource source,uint64_t offset,
    reshade::api::resource destination,uint64_t destination_offset,uint64_t bytes) {
    if(!Enabled() || commands->get_device()->get_api()!=reshade::api::device_api::d3d12
        || !source.handle || !destination.handle || !bytes || bytes>8)return false;
    const auto resource=reinterpret_cast<ID3D12Resource*>(source.handle);
    const auto desc=resource->GetDesc();
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER || desc.Width>128 || !(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS))return false;
    auto* target=reinterpret_cast<ID3D12Resource*>(destination.handle);
    D3D12_HEAP_PROPERTIES heap{};D3D12_HEAP_FLAGS flags{};
    if(FAILED(target->GetHeapProperties(&heap,&flags)) || heap.Type!=D3D12_HEAP_TYPE_READBACK)return false;
    std::scoped_lock lock(mutex);auto& item=buffers[destination.handle][destination_offset];
    if(item.source!=source.handle || item.offset!=offset || item.bytes!=bytes)item={};
    item.source=source.handle;item.offset=offset;item.bytes=bytes;item.recorded_tick=GetTickCount64();++item.copy;
    return false;
}
inline void Map(reshade::api::device* device,reshade::api::resource resource,uint64_t offset,uint64_t bytes,reshade::api::map_access access,void** data) {
    if(!Enabled() || device->get_api()!=reshade::api::device_api::d3d12 || !data || !*data || access==reshade::api::map_access::write_only)return;
    std::scoped_lock lock(mutex);const auto found=buffers.find(resource.handle);if(found==buffers.end())return;
    const auto width=reinterpret_cast<ID3D12Resource*>(resource.handle)->GetDesc().Width;
    for(auto& [at,item]:found->second) {
        if(at<offset || at>width || item.bytes>width-at || at-offset>bytes || item.bytes>bytes-(at-offset))continue;
        uint64_t value=0;std::memcpy(&value,static_cast<const unsigned char*>(*data)+(at-offset),static_cast<size_t>(item.bytes));
        ++item.maps;const bool report=!item.sampled || value!=item.value || (item.maps&(item.maps-1))==0;
        item.sampled=true;item.value=value;if(!report)continue;
        const auto fields=",\"source\":"+std::to_string(item.source)+",\"source_offset\":"+std::to_string(item.offset)
            +",\"destination\":"+std::to_string(resource.handle)+",\"destination_offset\":"+std::to_string(at)
            +",\"bytes\":"+std::to_string(item.bytes)+",\"value_bits\":"+std::to_string(value)
            +",\"copy_recorded_tick\":"+std::to_string(item.recorded_tick)+",\"map_tick\":"+std::to_string(GetTickCount64())
            +",\"copies\":"+std::to_string(item.copy)+",\"maps\":"+std::to_string(item.maps);
        if(emit)emit("source_resource_audit_readback_value",fields);
        else twmn_diagnostics::Record(std::cout)<<"{\"event\":\"observation_readback_value\""<<fields<<"}\n";
    }
}
inline void Destroy(reshade::api::device*,reshade::api::resource resource) {
    std::scoped_lock lock(mutex);buffers.erase(resource.handle);
}
}
