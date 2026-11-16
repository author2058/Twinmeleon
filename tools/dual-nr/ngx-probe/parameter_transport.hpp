#pragma once
#include "parameter_values.hpp"
#include "callback_bindings.hpp"
#include "feature_lifetimes.hpp"
#include <span>
#include <limits>
#include <cstring>
#include <stdexcept>
#include <array>
#include <algorithm>
namespace ngx_parameters {
inline constexpr unsigned long long scratch_binding=~0ULL;
struct WireValue { Value value; unsigned long long binding=0; };
struct Resource { unsigned long long id=0; D3D12_RESOURCE_DESC desc{}; D3D12_RESOURCE_STATES state=D3D12_RESOURCE_STATE_COMMON; bool observation=false; };
struct Block { unsigned long long id=0,resets=0; bool prepopulated=false; std::vector<WireValue> values; };
struct Frame { ngx_abi::Feature feature{}; unsigned long long feature_id=0; Block creation,evaluation; std::vector<Resource> resources; std::string source_api_runtime; FeatureLifetimeView lifetimes; };
using ResourceLookup=ID3D12Resource*(*)(uintptr_t);
inline std::vector<ID3D12Resource*> CollectResources(const Snapshot& creation,const Snapshot& evaluation,std::span<ID3D12Resource* const> primary,std::span<ID3D12Resource* const> observed={},ResourceLookup lookup=nullptr) {
    std::vector<ID3D12Resource*> resources(primary.begin(),primary.end());
    for(const auto* block:{&creation,&evaluation}) for(const auto& value:block->values) {
        if((value.kind!=Kind::d3d12 && value.kind!=Kind::d3d11) || !value.bits || value.name=="Scratch") continue;
        const auto resource=reinterpret_cast<ID3D12Resource*>(value.bits);
        if(std::find(resources.begin(),resources.end(),resource)==resources.end()) resources.push_back(resource);
    }
    for(const auto* block:{&creation,&evaluation}) for(const auto& value:block->values) {
        if(value.kind!=Kind::pointer || !value.bits || Callback(value.name)!=LocalCallback::none) continue;
        if(std::any_of(resources.begin(),resources.end(),[&](auto resource){return reinterpret_cast<uintptr_t>(resource)==value.bits;}))continue;
        const auto match=std::find_if(observed.begin(),observed.end(),[&](auto resource){return reinterpret_cast<uintptr_t>(resource)==value.bits;});
        // A real input may have been created/used before this command segment.
        // Resolve only addresses owned by the caller's existing live registry.
        const auto resource=match!=observed.end()?*match:lookup?lookup(static_cast<uintptr_t>(value.bits)):nullptr;
        if(resource)resources.push_back(resource);
    }
    return resources;
}
inline Block Prepare(const Snapshot& snapshot,std::span<ID3D12Resource* const> resources,const char* phase="unspecified") {
    if(!snapshot.from_factory) throw std::runtime_error("NGX parameter capture began after factory return; initialization is incomplete");
    Block block{snapshot.id,snapshot.resets,snapshot.prepopulated};
    for(const auto& value:snapshot.values) {
        WireValue wire{value};
        if(static_cast<unsigned>(value.kind)>static_cast<unsigned>(Kind::integer) && value.bits) {
            if(value.kind==Kind::pointer && Callback(value.name)!=LocalCallback::none)wire.binding=CallbackBinding(Callback(value.name));
            else if((value.kind==Kind::d3d12 || value.kind==Kind::d3d11) && value.name=="Scratch") wire.binding=scratch_binding;
            else if(value.kind==Kind::d3d12 || value.kind==Kind::d3d11 || value.kind==Kind::pointer) {
                for(size_t i=0;i<resources.size();++i) if(value.bits==reinterpret_cast<uintptr_t>(resources[i])) { wire.binding=i+1; break; }
            }
            if(!wire.binding) throw std::runtime_error("NGX non-null resource or pointer has no transport binding; type="+std::string(KindName(value.kind))+" name_bytes="+NameBytes(value.name)+
                " phase="+phase+" parameter_id="+std::to_string(snapshot.id)+" pointer="+std::to_string(value.bits)+" resource_count="+std::to_string(resources.size()));
            wire.value.bits=0; // Never transport a source-process address.
        }
        block.values.push_back(std::move(wire));
    }
    return block;
}
struct Writer {
    std::vector<unsigned char> bytes;
    void U64(unsigned long long value) { for(unsigned i=0;i<8;++i) bytes.push_back(static_cast<unsigned char>(value>>(i*8))); }
    void BlockData(const Block& block) {
        U64(block.id); U64(block.resets); U64(block.prepopulated); U64(block.values.size());
        for(const auto& wire:block.values) { const auto& value=wire.value; U64(static_cast<unsigned>(value.kind)); U64(wire.binding); U64(value.bits); U64(value.name.size()); bytes.insert(bytes.end(),value.name.begin(),value.name.end()); }
    }
};
inline std::vector<unsigned char> Encode(const Frame& frame) {
    Writer writer; writer.U64(6); writer.U64(frame.feature); writer.U64(frame.feature_id); writer.U64(frame.resources.size());
    for(const auto& resource:frame.resources) {
        const auto& d=resource.desc; writer.U64(resource.id); writer.U64(d.Dimension); writer.U64(d.Alignment); writer.U64(d.Width); writer.U64(d.Height); writer.U64(d.DepthOrArraySize); writer.U64(d.MipLevels); writer.U64(d.Format); writer.U64(d.SampleDesc.Count); writer.U64(d.SampleDesc.Quality); writer.U64(d.Layout); writer.U64(d.Flags); writer.U64(resource.state);
    }
    for(const auto& resource:frame.resources)writer.U64(resource.observation);
    writer.BlockData(frame.creation); writer.BlockData(frame.evaluation);
    writer.U64(frame.source_api_runtime.size()); writer.bytes.insert(writer.bytes.end(),frame.source_api_runtime.begin(),frame.source_api_runtime.end());
    writer.U64(frame.lifetimes?frame.lifetimes->generation:0);writer.U64(frame.lifetimes?frame.lifetimes->ids.size():0);
    if(frame.lifetimes)writer.bytes.insert(writer.bytes.end(),frame.lifetimes->encoded_ids.begin(),frame.lifetimes->encoded_ids.end());
    return std::move(writer.bytes);
}
struct Reader {
    std::span<const unsigned char> bytes; size_t offset=0;
    unsigned long long U64() {
        if(bytes.size()-offset<8) throw std::runtime_error("Truncated NGX parameter transport");
        unsigned long long value=0; for(unsigned i=0;i<8;++i) value|=static_cast<unsigned long long>(bytes[offset++])<<(i*8); return value;
    }
    Block BlockData() {
        Block block; block.id=U64(); block.resets=U64(); const auto prepopulated=U64(); if(prepopulated>1) throw std::runtime_error("Invalid NGX factory metadata"); block.prepopulated=prepopulated!=0;
        const auto count=U64(); if(count>(bytes.size()-offset)/32) throw std::runtime_error("Invalid NGX parameter record count");
        for(unsigned long long i=0;i<count;++i) {
            const auto kind=U64(),binding=U64(),bits=U64(),length=U64();
            if(kind>static_cast<unsigned>(Kind::pointer) || length>bytes.size()-offset) throw std::runtime_error("Invalid NGX parameter record");
            if((kind<=static_cast<unsigned>(Kind::integer) && binding) || (kind>static_cast<unsigned>(Kind::integer) && bits)) throw std::runtime_error("NGX transport contains an unbound pointer or incompatible binding");
            Value value; value.kind=static_cast<Kind>(kind); value.bits=bits; value.name.assign(reinterpret_cast<const char*>(bytes.data()+offset),static_cast<size_t>(length)); offset+=static_cast<size_t>(length);
            if(value.name.find('\0')!=std::string::npos) throw std::runtime_error("NGX transport name contains an embedded terminator");
            block.values.push_back({std::move(value),binding});
        }
        return block;
    }
};
inline Frame Decode(std::span<const unsigned char> bytes,FeatureLifetimeView* lifetime_cache=nullptr) {
    Reader reader{bytes}; if(reader.U64()!=6) throw std::runtime_error("Unknown NGX parameter transport version");
    const auto feature=reader.U64(); if(feature>std::numeric_limits<unsigned>::max()) throw std::runtime_error("Invalid NGX feature value");
    Frame frame; frame.feature=static_cast<ngx_abi::Feature>(feature); frame.feature_id=reader.U64();
    const auto count=reader.U64(); if(count>(bytes.size()-reader.offset)/104) throw std::runtime_error("Invalid NGX resource count");
    for(unsigned long long i=0;i<count;++i) {
        Resource r; auto& d=r.desc; r.id=reader.U64(); d.Dimension=static_cast<D3D12_RESOURCE_DIMENSION>(reader.U64()); d.Alignment=reader.U64(); d.Width=reader.U64(); d.Height=static_cast<UINT>(reader.U64()); d.DepthOrArraySize=static_cast<UINT16>(reader.U64()); d.MipLevels=static_cast<UINT16>(reader.U64()); d.Format=static_cast<DXGI_FORMAT>(reader.U64()); d.SampleDesc.Count=static_cast<UINT>(reader.U64()); d.SampleDesc.Quality=static_cast<UINT>(reader.U64()); d.Layout=static_cast<D3D12_TEXTURE_LAYOUT>(reader.U64()); d.Flags=static_cast<D3D12_RESOURCE_FLAGS>(reader.U64()); r.state=static_cast<D3D12_RESOURCE_STATES>(reader.U64());
        if(!r.id) throw std::runtime_error("Invalid NGX resource identity");
        frame.resources.push_back(r);
    }
    size_t parameter_resources=0;bool observations=false;
    for(auto& resource:frame.resources) {
        const auto role=reader.U64();if(role>1 || (observations && !role))throw std::runtime_error("Invalid observation resource ordering or role");
        resource.observation=role!=0;observations|=resource.observation;if(!resource.observation)++parameter_resources;
    }
    frame.creation=reader.BlockData(); frame.evaluation=reader.BlockData();
    const auto runtime_bytes=reader.U64(); if(runtime_bytes>bytes.size()-reader.offset)throw std::runtime_error("Truncated NGX source runtime path");
    frame.source_api_runtime.assign(reinterpret_cast<const char*>(bytes.data()+reader.offset),static_cast<size_t>(runtime_bytes)); reader.offset+=static_cast<size_t>(runtime_bytes);
    if(frame.source_api_runtime.find('\0')!=std::string::npos)throw std::runtime_error("NGX source runtime path contains an embedded terminator");
    const auto lifetime_generation=reader.U64(),live_count=reader.U64();
    if(live_count>(bytes.size()-reader.offset)/8 || (!lifetime_generation && live_count))throw std::runtime_error("Invalid NGX source feature lifetime metadata");
    if(lifetime_generation) {
        if(lifetime_cache && *lifetime_cache && (*lifetime_cache)->generation==lifetime_generation) {
            if((*lifetime_cache)->ids.size()!=live_count)throw std::runtime_error("NGX feature lifetime count changed without a generation");
            frame.lifetimes=*lifetime_cache;reader.offset+=static_cast<size_t>(live_count)*8;
        }else {
            auto snapshot=std::make_shared<FeatureLifetimeSnapshot>();snapshot->generation=lifetime_generation;
            const auto encoded_begin=reader.offset;
            unsigned long long previous_id=0;
            for(unsigned long long i=0;i<live_count;++i) {
                const auto id=reader.U64();if(id<=previous_id)throw std::runtime_error("NGX source feature identities are zero, duplicated or unordered");
                snapshot->ids.push_back(id);previous_id=id;
            }
            snapshot->encoded_ids.assign(bytes.begin()+encoded_begin,bytes.begin()+reader.offset);
            frame.lifetimes=std::move(snapshot);
        }
    }
    for(const auto* block:{&frame.creation,&frame.evaluation}) for(const auto& wire:block->values) {
        if(IsCallbackBinding(wire.binding)){
            if(wire.value.kind!=Kind::pointer || CallbackBinding(Callback(wire.value.name))!=wire.binding || wire.value.bits)
                throw std::runtime_error("NGX local callback binding has an invalid contract");
        }else if(wire.binding && wire.binding!=scratch_binding && wire.binding>4+parameter_resources)throw std::runtime_error("NGX parameter resource index exceeds table");
    }
    if(reader.offset!=bytes.size()) throw std::runtime_error("Trailing NGX parameter transport bytes");
    if(lifetime_cache)*lifetime_cache=frame.lifetimes;
    return frame;
}
template<class ResourceType> inline void ApplyTyped(const Block& block,ngx_abi::Parameters* target,std::span<ResourceType* const> resources,ResourceType* scratch=nullptr,CallbackResolver callbacks=nullptr) {
    for(const auto& wire:block.values) {
        const auto& value=wire.value; const auto name=value.name.c_str();
        if(IsCallbackBinding(wire.binding)){
            if(!callbacks || value.kind!=Kind::pointer || wire.binding!=CallbackBinding(Callback(value.name)))throw std::runtime_error("NGX local callback resolver is missing or mismatched");
            const auto local=callbacks(Callback(value.name));if(!local)throw std::runtime_error("NGX local callback resolved to null");
            target->Set(name,local);continue;
        }
        ResourceType* resource=nullptr;
        if(wire.binding==scratch_binding) resource=scratch;
        else if(wire.binding) { if(wire.binding>resources.size()) throw std::runtime_error("NGX local resource index exceeds table"); resource=resources[static_cast<size_t>(wire.binding-1)]; }
        switch(value.kind) {
            case Kind::ull:target->Set(name,value.bits);break;
            case Kind::floating:target->Set(name,std::bit_cast<float>(static_cast<unsigned>(value.bits)));break;
            case Kind::real:target->Set(name,std::bit_cast<double>(value.bits));break;
            case Kind::uint:target->Set(name,static_cast<unsigned>(value.bits));break;
            case Kind::integer:target->Set(name,std::bit_cast<int>(static_cast<unsigned>(value.bits)));break;
            case Kind::d3d11:if constexpr(std::is_same_v<ResourceType,ID3D11Resource>)target->Set(name,resource);else {if(resource)throw std::runtime_error("D3D11 parameter requires a D3D11 host");target->Set(name,static_cast<ID3D11Resource*>(nullptr));}break;
            case Kind::d3d12:if constexpr(std::is_same_v<ResourceType,ID3D12Resource>)target->Set(name,resource);else {if(resource)throw std::runtime_error("D3D12 parameter requires a D3D12 host");target->Set(name,static_cast<ID3D12Resource*>(nullptr));}break;
            case Kind::pointer:target->Set(name,static_cast<void*>(resource));break;
        }
    }
}
}

namespace ngx_parameters {
inline void Apply(const Block& block,ngx_abi::Parameters* target,std::span<ID3D12Resource* const> resources,ID3D12Resource* scratch=nullptr,CallbackResolver callbacks=nullptr) {ApplyTyped(block,target,resources,scratch,callbacks);}
inline void Apply(const Block& block,ngx_abi::Parameters* target,std::span<ID3D11Resource* const> resources,ID3D11Resource* scratch=nullptr,CallbackResolver callbacks=nullptr) {ApplyTyped(block,target,resources,scratch,callbacks);}
}
