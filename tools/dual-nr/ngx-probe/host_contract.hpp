#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include "ngx_abi.hpp"
#include "../gpu_shutdown_diagnostics.hpp"
#include <array>
#include <string>
#include <stdexcept>
#include <cstring>
#include <d3dcompiler.h>
#include "../input-probe/native_ui_contract.hpp"
#include "parameter_transport.hpp"
#include "lane_input_contract.hpp"

// Private, finite NGX transport. No Streamline constants or plugin-private parameters.
namespace ngx_host {
using Microsoft::WRL::ComPtr;
struct HostFailure:std::runtime_error {
    unsigned lane=2;
    explicit HostFailure(const std::string& detail):std::runtime_error(detail) {}
    HostFailure(unsigned index,const std::string& detail):std::runtime_error(detail),lane(index) {}
};
inline constexpr const char* depth_copy_shader="Texture2D<float> input:register(t0); RWTexture2D<float> output:register(u0); cbuffer Size:register(b0){uint4 size;} [numthreads(8,8,1)] void main(uint3 p:SV_DispatchThreadID){if(p.x<size.z&&p.y<size.w)output[p.xy]=input.Load(int3(p.xy,0));}";
inline constexpr const char* color_copy_shader="Texture2D<float4> input:register(t0); RWTexture2D<float4> output:register(u0); cbuffer Size:register(b0){uint4 size;} [numthreads(8,8,1)] void main(uint3 p:SV_DispatchThreadID){if(p.x<size.z&&p.y<size.w)output[p.xy]=input.Load(int3(min(p.xy*size.xy/size.zw,size.xy-1),0));}";
inline constexpr unsigned protocol=25;
inline unsigned transport_generation=0;
// Published once before a lane's input event; unchanged until that lane acks.
// UI/lifecycle state remains in Shared and is never copied back from a packet.
struct InputPacket {
    unsigned sequence=0,parameter_bytes=0,parameter_capacity=0,parameter_generation=0,input_width=0,input_height=0;
    std::array<D3D12_RESOURCE_DESC,3> inputs{};
    D3D12_RESOURCE_DESC output{};
    unsigned staged_transport=0,input_stage=0,input_generation=0,input_lane=0,input_epoch=0;
    unsigned diagnostic_pixels=0;
    unsigned long long source_sequence=0;
};
struct LaneOutput {
    // completed publishes the matching output submission. The shared host
    // fence independently owns GPU completion before any texture consumption.
    unsigned host_pid=0,completed=0,output_writes=0,submitted=0,predecessor=0;
    // Only an evaluated packet prepares additional return resources. A skipped
    // caller must not reuse the presence of an earlier packet's exports.
    unsigned additional_return_sequence=0;
    LaneInputContract input;
    unsigned awaiting_effects=0;
    unsigned epoch=1,first_sequence=1;
    volatile LONG failed=0;
    unsigned ui_requested=0;
    unsigned present_requested=0,present_completed=0,present_count=0;
    InputPacket packet;
    char error[512]{};
};
struct UiState {
    volatile LONG ui_foreground=0,phase=0;
    POINT ui_pointer{};
    unsigned input_sequence=0,target_frames=30;
    struct Size { unsigned outputWidth=0,outputHeight=0; } options;
    input_probe::OutputSlot outputs[2];
};
struct Shared : InputPacket {
    unsigned version=protocol,producer_pid=0,lane_count=1,first_sequence=1,generation=0;
    LUID adapter{}; UINT64 deadline=0;
    unsigned source_api=12;
    D3D12_RESOURCE_DESC presentation{};
    volatile LONG failed=0;
    std::array<LaneOutput,2> lanes{};
    unsigned native_ui=0;
    // One ordered stream carries both actual source boundaries. Their resource
    // banks and original source counters remain independent.
    unsigned active_consumers=0;
    UiState ui;
};
inline std::wstring InputScope(const InputPacket& packet) {
    return packet.input_epoch?L"input-lane-"+std::to_wstring(packet.input_lane)+L"-epoch-"+std::to_wstring(packet.input_epoch)+L"-":L"";
}
inline std::wstring ResourceSuffix(const InputPacket& shared,const wchar_t* suffix) {
    return InputScope(shared)+L"stage-"+std::to_wstring(shared.input_stage)+L"-"+std::to_wstring(shared.input_generation)+L"-"+suffix;
}
inline std::wstring Name(unsigned pid,const wchar_t* suffix) { return L"Local\\Twinmeleon.NgxHost."+std::to_wstring(pid)+(transport_generation?L".generation-"+std::to_wstring(transport_generation):L"")+L"."+suffix; }
inline std::wstring LaneSuffix(unsigned lane,const wchar_t* suffix,unsigned epoch=0) { return L"lane-"+std::to_wstring(lane)+(epoch?L"-epoch-"+std::to_wstring(epoch):L"")+L"-"+suffix; }
inline void Check(HRESULT result,const char* operation) { if(FAILED(result)) throw std::runtime_error(std::string(operation)+" HRESULT="+std::to_string(static_cast<unsigned>(result))); }
inline void NgxCheck(ngx_abi::Result result,const char* operation) { if(ngx_abi::Failed(result)) throw std::runtime_error(std::string(operation)+" NGX="+std::to_string(static_cast<unsigned>(result))); }
inline DWORD Remaining(UINT64 deadline) { if(!deadline) return INFINITE; const auto now=GetTickCount64(); if(now>=deadline) throw std::runtime_error("NGX transport diagnostic budget expired"); return static_cast<DWORD>(std::min<UINT64>(deadline-now,INFINITE-1)); }
inline D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after,UINT subresource=0) { D3D12_RESOURCE_BARRIER result{}; result.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; result.Transition={resource,subresource,before,after}; return result; }
inline void WaitFence(ID3D12Fence* fence,UINT64 value,HANDLE event,UINT64 deadline) {
    auto completed=fence->GetCompletedValue();
    if(completed==UINT64_MAX) {twmn_gpu_shutdown::FenceFailure(fence,value,completed,WAIT_FAILED,"before_wait");throw std::runtime_error("NGX transport device removed before GPU wait");}
    const auto setup=fence->SetEventOnCompletion(value,event);
    if(FAILED(setup)){twmn_gpu_shutdown::FenceFailure(fence,value,fence->GetCompletedValue(),WAIT_FAILED,"set_event",setup);Check(setup,"NGX transport fence event");}
    const auto result=WaitForSingleObject(event,Remaining(deadline));
    const auto wait_error=result==WAIT_FAILED?GetLastError():ERROR_SUCCESS;
    completed=fence->GetCompletedValue();
    if(result!=WAIT_OBJECT_0 || completed==UINT64_MAX || completed<value) {
        twmn_gpu_shutdown::FenceFailure(fence,value,completed,result,"after_wait",setup,wait_error);
        if(completed==UINT64_MAX)throw std::runtime_error("NGX transport device removed during GPU wait");
        throw std::runtime_error("NGX transport GPU wait result="+std::to_string(result)+" expected="+std::to_string(value)+" completed="+std::to_string(completed));
    }
}
struct ParameterBuffer {
    HANDLE mapping=nullptr; unsigned char* data=nullptr; unsigned capacity=0,generation=0;
    ngx_parameters::FeatureLifetimeView lifetime_cache;
    ~ParameterBuffer() { Close(); }
    void Close() { if(data) UnmapViewOfFile(data); if(mapping) CloseHandle(mapping); data=nullptr; mapping=nullptr; }
    void Publish(Shared& shared,const ngx_parameters::Frame& frame) {
        const auto bytes=ngx_parameters::Encode(frame);
        if(bytes.size()>std::numeric_limits<unsigned>::max()) throw std::runtime_error("NGX parameter payload exceeds mapping byte range");
        const auto size=static_cast<unsigned>(bytes.size());
        if(size>capacity) {
            Close(); ++generation; const auto suffix=InputScope(shared)+L"parameters-"+std::to_wstring(generation);
            mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,size,Name(shared.producer_pid,suffix.c_str()).c_str());
            if(!mapping || GetLastError()==ERROR_ALREADY_EXISTS) throw std::runtime_error("NGX parameter data mapping create failed");
            data=static_cast<unsigned char*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,size));
            if(!data) throw std::runtime_error("NGX parameter data map failed"); capacity=size;
        }
        std::memcpy(data,bytes.data(),bytes.size()); shared.parameter_bytes=size; shared.parameter_capacity=capacity; shared.parameter_generation=generation;
    }
    ngx_parameters::Frame Read(const Shared& shared) {
        if(!shared.parameter_bytes || !shared.parameter_generation) throw std::runtime_error("NGX parameter payload was not published");
        if(generation!=shared.parameter_generation) {
            Close(); generation=shared.parameter_generation; const auto suffix=InputScope(shared)+L"parameters-"+std::to_wstring(generation);
            mapping=OpenFileMappingW(FILE_MAP_READ,FALSE,Name(shared.producer_pid,suffix.c_str()).c_str());
            if(!mapping) throw std::runtime_error("NGX parameter data mapping open failed");
            data=static_cast<unsigned char*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,shared.parameter_capacity));
            if(!data) throw std::runtime_error("NGX parameter data view failed"); capacity=shared.parameter_capacity;
        }
        if(shared.parameter_bytes>capacity) throw std::runtime_error("NGX parameter mapping generation did not grow with payload");
        return ngx_parameters::Decode({data,shared.parameter_bytes},&lifetime_cache);
    }
};
inline ComPtr<ID3D12Resource> Texture(ID3D12Device* device,D3D12_RESOURCE_DESC desc,bool shared,D3D12_RESOURCE_STATES initial) {
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT; heap.CreationNodeMask=heap.VisibleNodeMask=1;
    ComPtr<ID3D12Resource> result; Check(device->CreateCommittedResource(&heap,shared?D3D12_HEAP_FLAG_SHARED:D3D12_HEAP_FLAG_NONE,&desc,initial,nullptr,IID_PPV_ARGS(&result)),"NGX transport texture"); return result;
}
inline HANDLE Share(ID3D12Device* device,ID3D12DeviceChild* object,unsigned pid,const wchar_t* suffix) { HANDLE result=nullptr; Check(device->CreateSharedHandle(object,nullptr,GENERIC_ALL,Name(pid,suffix).c_str(),&result),"NGX transport shared handle"); return result; }
template<class T> ComPtr<T> Open(ID3D12Device* device,unsigned pid,const wchar_t* suffix) { HANDLE handle=nullptr; Check(device->OpenSharedHandleByName(Name(pid,suffix).c_str(),GENERIC_ALL,&handle),"NGX transport handle name"); ComPtr<T> result; const auto status=device->OpenSharedHandle(handle,IID_PPV_ARGS(&result)); CloseHandle(handle); Check(status,"NGX transport handle open"); return result; }
inline HANDLE Event(unsigned pid,const wchar_t* suffix,bool create,bool manual=false) { const auto value=create?CreateEventW(nullptr,manual,FALSE,Name(pid,suffix).c_str()):OpenEventW(SYNCHRONIZE|EVENT_MODIFY_STATE,FALSE,Name(pid,suffix).c_str()); if(!value) throw std::runtime_error("NGX transport event win32="+std::to_string(GetLastError())); return value; }
template<class T> T Function(HMODULE module,const char* name) { const auto found=GetProcAddress(module,name); if(!found) throw std::runtime_error(std::string("Missing public export: ")+name); return reinterpret_cast<T>(found); }
struct Kernel {
    ComPtr<ID3D12RootSignature> root; ComPtr<ID3D12PipelineState> pipeline; ComPtr<ID3D12DescriptorHeap> heap;
    void Init(ID3D12Device* device,const char* shader) {
        ComPtr<ID3DBlob> code,error,signature; const auto status=D3DCompile(shader,strlen(shader),"Twinmeleon owned transport",nullptr,nullptr,"main","cs_5_0",0,0,&code,&error);
        if(FAILED(status)) throw std::runtime_error(error?std::string(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()):"Transport shader compile failed");
        D3D12_DESCRIPTOR_RANGE ranges[2]{}; ranges[0]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0}; ranges[1]={D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,0,0};
        D3D12_ROOT_PARAMETER parameters[3]{}; for(unsigned i=0;i<2;++i) { parameters[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; parameters[i].DescriptorTable={1,&ranges[i]}; }
        parameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; parameters[2].Constants={0,0,4};
        D3D12_ROOT_SIGNATURE_DESC desc{}; desc.NumParameters=3; desc.pParameters=parameters;
        Check(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&signature,&error),"transport root serialize");
        Check(device->CreateRootSignature(0,signature->GetBufferPointer(),signature->GetBufferSize(),IID_PPV_ARGS(&root)),"transport root");
        D3D12_COMPUTE_PIPELINE_STATE_DESC pso{}; pso.pRootSignature=root.Get(); pso.CS={code->GetBufferPointer(),code->GetBufferSize()}; Check(device->CreateComputePipelineState(&pso,IID_PPV_ARGS(&pipeline)),"transport pipeline");
        D3D12_DESCRIPTOR_HEAP_DESC descriptors{}; descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; descriptors.NumDescriptors=2; descriptors.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE; Check(device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&heap)),"transport heap");
    }
    void Draw(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* source,DXGI_FORMAT source_format,ID3D12Resource* destination,unsigned input_width,unsigned input_height,unsigned width,unsigned height,const unsigned* constants=nullptr) {
        const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); auto cpu=heap->GetCPUDescriptorHandleForHeapStart();
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{}; srv.Format=source_format; srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; srv.Texture2D.MipLevels=1; device->CreateShaderResourceView(source,&srv,cpu); cpu.ptr+=stride;
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{}; uav.Format=destination->GetDesc().Format; uav.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D; device->CreateUnorderedAccessView(destination,nullptr,&uav,cpu);
        auto heaps=heap.Get(); list->SetDescriptorHeaps(1,&heaps); list->SetPipelineState(pipeline.Get()); list->SetComputeRootSignature(root.Get()); auto gpu=heap->GetGPUDescriptorHandleForHeapStart(); list->SetComputeRootDescriptorTable(0,gpu); gpu.ptr+=stride; list->SetComputeRootDescriptorTable(1,gpu);
        const unsigned size[]={input_width,input_height,width,height}; list->SetComputeRoot32BitConstants(2,4,constants?constants:size,0); list->Dispatch((width+7)/8,(height+7)/8,1);
    }
};
}
