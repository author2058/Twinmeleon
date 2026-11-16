#pragma once
#include "deferred_command_tape.hpp"
#include <map>
#include <set>
#include <sstream>
#include <tuple>

// Finite API-validation evidence only. No GPU readback, extra build or change
// to the game's original command is performed by these observations.
namespace ngx_raytracing_observation {
struct Buffer { ID3D12Resource* resource=nullptr; UINT64 address=0,bytes=0; UINT flags=0,state=0; };
struct Address { const char* role; UINT64 address,bytes; };
struct Build {
    UINT64 destination=0; UINT type=0,flags=0,layout=0,count=0,post_count=0;
    std::vector<Address> addresses;
    std::string origin;
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC description{};
    std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geometry;
    std::vector<const D3D12_RAYTRACING_GEOMETRY_DESC*> geometry_pointers;
    std::vector<D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC> postbuild;
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC Description() const {
        auto result=description;
        if(result.Inputs.Type==D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL) {
            if(result.Inputs.DescsLayout==D3D12_ELEMENTS_LAYOUT_ARRAY)result.Inputs.pGeometryDescs=geometry.data();
            else result.Inputs.ppGeometryDescs=geometry_pointers.data();
        }
        return result;
    }
};
inline std::mutex mutex;
inline std::map<UINT64,Buffer> buffers;
inline std::set<UINT64> acceleration_structures,recorded_builds,executed_builds;
inline std::map<SIZE_T,UINT64> acceleration_views;
inline std::set<std::tuple<std::string,UINT64,UINT>> reported_uses;
inline bool Enabled() {
    static const bool value=[](){wchar_t flag[2]{};return GetEnvironmentVariableW(L"TWINMELEON_D3D12_VALIDATION",flag,2)==1 && flag[0]==L'1';}();
    return value;
}
inline Buffer Find(UINT64 address) {
    std::scoped_lock lock(mutex);auto end=buffers.upper_bound(address);
    if(end==buffers.begin())return {};
    const auto& value=std::prev(end)->second;
    return address-value.address<value.bytes?value:Buffer{};
}
inline void Created(ID3D12Resource* resource,D3D12_RESOURCE_STATES state) {
    if(!Enabled() || !resource)return;
    const auto shape=resource->GetDesc();if(shape.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER)return;
    const auto address=resource->GetGPUVirtualAddress();
    std::scoped_lock lock(mutex);buffers[address]={resource,address,shape.Width,UINT(shape.Flags),UINT(state)};
}
inline void Forgotten(ID3D12Resource* resource) {
    if(!Enabled())return;
    std::scoped_lock lock(mutex);
    for(auto it=buffers.begin();it!=buffers.end();)if(it->second.resource==resource)it=buffers.erase(it);else ++it;
}
inline void Use(const char* kind,UINT64 address,UINT index,ID3D12GraphicsCommandList* list=nullptr) {
    if(!Enabled() || !address)return;
    {std::scoped_lock lock(mutex);if(!acceleration_structures.contains(address) || !reported_uses.emplace(kind,address,index).second)return;}
    twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::info,"{\"event\":\"g3_raytracing_address_use\",\"kind\":\""+std::string(kind)+
        "\",\"address\":"+std::to_string(address)+",\"index\":"+std::to_string(index)+",\"recording_list\":"+std::to_string(reinterpret_cast<uintptr_t>(list))+"}");
}
inline void View(const D3D12_SHADER_RESOURCE_VIEW_DESC* description,D3D12_CPU_DESCRIPTOR_HANDLE handle) {
    if(!Enabled() || !description || description->ViewDimension!=D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE)return;
    const auto address=description->RaytracingAccelerationStructure.Location;
    {std::scoped_lock lock(mutex);acceleration_views[handle.ptr]=address;}
    Use("srv_descriptor",address,0);
}
inline std::shared_ptr<Build> Capture(const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC* description,UINT count,
    const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC* post) {
    if(!description)throw std::runtime_error("Raytracing build has no description");
    auto saved=std::make_shared<Build>();const auto& input=description->Inputs;
    saved->description=*description;
    if(count)saved->postbuild.assign(post,post+count);
    saved->destination=description->DestAccelerationStructureData;saved->type=UINT(input.Type);saved->flags=UINT(input.Flags);
    saved->layout=UINT(input.DescsLayout);saved->count=input.NumDescs;saved->post_count=count;
    saved->addresses={{"destination",saved->destination,0},{"scratch",description->ScratchAccelerationStructureData,0},
        {"update_source",description->SourceAccelerationStructureData,0}};
    if(input.Type==D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL) {
        saved->addresses.push_back({"instances",input.InstanceDescs,UINT64(input.NumDescs)*(input.DescsLayout==D3D12_ELEMENTS_LAYOUT_ARRAY?sizeof(D3D12_RAYTRACING_INSTANCE_DESC):sizeof(D3D12_GPU_VIRTUAL_ADDRESS))});
    } else for(UINT i=0;i<input.NumDescs;++i) {
        const auto& geometry=input.DescsLayout==D3D12_ELEMENTS_LAYOUT_ARRAY?input.pGeometryDescs[i]:*input.ppGeometryDescs[i];
        saved->geometry.push_back(geometry);
        if(geometry.Type==D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES) {
            const auto& triangle=geometry.Triangles;
            saved->addresses.push_back({"vertices",triangle.VertexBuffer.StartAddress,UINT64(triangle.VertexCount)*triangle.VertexBuffer.StrideInBytes});
            saved->addresses.push_back({"indices",triangle.IndexBuffer,UINT64(triangle.IndexCount)*(triangle.IndexFormat==DXGI_FORMAT_R16_UINT?2:4)});
            saved->addresses.push_back({"transform",triangle.Transform3x4,48});
        } else saved->addresses.push_back({"aabbs",geometry.AABBs.AABBs.StartAddress,geometry.AABBs.AABBCount*geometry.AABBs.AABBs.StrideInBytes});
    }
    for(const auto& geometry:saved->geometry)saved->geometry_pointers.push_back(&geometry);
    for(UINT i=0;i<count;++i)saved->addresses.push_back({"postbuild",post[i].DestBuffer,0});
    if(!Enabled())return saved;
    if(ngx_command_tape::capture_origin)saved->origin=ngx_command_tape::capture_origin();
    bool first=false;std::vector<UINT64> existing_views;
    {std::scoped_lock lock(mutex);acceleration_structures.insert(saved->destination);first=recorded_builds.insert(saved->destination).second;
        for(const auto& [handle,address]:acceleration_views)if(address==saved->destination)existing_views.push_back(address);}
    for(auto address:existing_views)Use("existing_srv_descriptor",address,0);
    if(first)twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::info,"{\"event\":\"g3_raytracing_build_recorded\",\"destination\":"+
        std::to_string(saved->destination)+",\"type\":"+std::to_string(saved->type)+",\"count\":"+std::to_string(saved->count)+saved->origin+"}");
    return saved;
}
inline bool RequiresPrivateBuild(const std::shared_ptr<Build>& saved) {
    const auto depends=twinmeleon::downstream_replay::address_dependency.load(std::memory_order_acquire);
    if(!depends)return false;
    for(const auto& address:saved->addresses)if(address.address && depends(address.address))return true;
    return false;
}
inline void Executed(const std::shared_ptr<Build>& saved) {
    if(!Enabled() || !saved)return;
    {std::scoped_lock lock(mutex);if(!executed_builds.insert(saved->destination).second)return;}
    const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    std::ostringstream fields;fields<<"{\"event\":\"g3_raytracing_build_replay_boundary\",\"destination\":"<<saved->destination<<",\"type\":"<<saved->type
        <<",\"flags\":"<<saved->flags<<",\"layout\":"<<saved->layout<<",\"count\":"<<saved->count<<",\"post_count\":"<<saved->post_count
        <<",\"original_list\":"<<ngx_command_tape::replay_original<<",\"addresses\":[";
    bool comma=false;
    for(const auto& address:saved->addresses) {
        if(comma)fields<<',';comma=true;const auto buffer=address.address?Find(address.address):Buffer{};
        const bool dependent=buffer.resource && tap && tap->dependent_resource && tap->dependent_resource(buffer.resource);
        const auto describe=twinmeleon::downstream_replay::dependency_diagnostic.load(std::memory_order_acquire);
        const auto detail=dependent && describe?describe(buffer.resource):"null";
        fields<<"{\"role\":\""<<address.role<<"\",\"address\":"<<address.address<<",\"requested_bytes\":"<<address.bytes
            <<",\"resource\":"<<reinterpret_cast<uintptr_t>(buffer.resource)<<",\"base\":"<<buffer.address<<",\"bytes\":"<<buffer.bytes
            <<",\"flags\":"<<buffer.flags<<",\"initial_state\":"<<buffer.state<<",\"private_dependency\":"<<(dependent?"true":"false")<<",\"dependency_evidence\":"<<detail<<'}';
    }
    fields<<']'<<saved->origin<<'}';
    twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::info,fields.str());
}
}
