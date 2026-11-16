#pragma once
#include "audience_fg_ngx.hpp"
#include <chrono>

namespace twmn_audience_fg {
inline bool TimingRequested() {
    static const bool value=[] {
        int count=0;auto arguments=CommandLineToArgvW(GetCommandLineW(),&count);if(!arguments)return false;
        bool enabled=false;for(int i=1;i<count;++i)enabled|=_wcsicmp(arguments[i],L"-TwmnAudienceFGTiming")==0;
        LocalFree(arguments);return enabled;
    }();return value;
}
struct TimingTotals {
    double cpu_ms=0,prepare_gpu_ms=0,generate_gpu_ms=0;
    std::uint64_t cpu_frames=0,gpu_frames=0;
    std::string Fields()const {
        if(!TimingRequested())return {};
        return ",\"cpu_frames\":"+std::to_string(cpu_frames)+",\"cpu_mean_ms\":"+std::to_string(cpu_frames?cpu_ms/cpu_frames:0)+
            ",\"gpu_frames\":"+std::to_string(gpu_frames)+",\"prepare_gpu_mean_ms\":"+std::to_string(gpu_frames?prepare_gpu_ms/gpu_frames:0)+
            ",\"generate_gpu_mean_ms\":"+std::to_string(gpu_frames?generate_gpu_ms/gpu_frames:0);
    }
};
// Four timestamp values, read only after the bank's existing GPU completion.
// This diagnostic reads timing metadata, never image pixels and never waits.
class GpuTiming {
    ComPtr<ID3D12QueryHeap> queries;
    ComPtr<ID3D12Resource> readback;
    UINT64 frequency=0;
    bool pending=false;
public:
    void Stamp(ID3D12Device* device,ID3D12CommandQueue* queue,ID3D12GraphicsCommandList* list,unsigned index) {
        if(!TimingRequested())return;
        if(!queries) {
            D3D12_QUERY_HEAP_DESC query{};query.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP;query.Count=4;
            CheckFg(device->CreateQueryHeap(&query,IID_PPV_ARGS(&queries)),"Audience FG timing query");
            D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=32;
            desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            CheckFg(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)),"Audience FG timing readback");
            CheckFg(queue->GetTimestampFrequency(&frequency),"Audience FG timing frequency");
        }
        list->EndQuery(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,index);
        if(index==3){list->ResolveQueryData(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,4,readback.Get(),0);pending=true;}
    }
    void Read(TimingTotals& totals) {
        if(!pending)return;
        UINT64* values=nullptr;const D3D12_RANGE range{0,32};
        CheckFg(readback->Map(0,&range,reinterpret_cast<void**>(&values)),"Audience FG timing map");
        totals.prepare_gpu_ms+=(values[1]-values[0])*1000.0/frequency;
        totals.generate_gpu_ms+=(values[3]-values[2])*1000.0/frequency;
        const D3D12_RANGE empty{};readback->Unmap(0,&empty);++totals.gpu_frames;pending=false;
    }
};
}
