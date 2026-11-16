#pragma once
#include "../../../src/diagnostics/dual_nr_cost_probe.hpp"
#include <d3d12.h>
#include <wrl/client.h>
#include <stdexcept>

namespace ngx_cost {
// Diagnostic timestamps exclude queue waits preceding this command list.
// Read only after the caller's existing completion fence; no additional wait.
class GpuSpan {
    Microsoft::WRL::ComPtr<ID3D12QueryHeap> queries_;
    Microsoft::WRL::ComPtr<ID3D12Resource> readback_;
    UINT64 frequency_=0;
    UINT64 calibrated_gpu_=0,calibrated_cpu_=0;
    LARGE_INTEGER submitted_{},cpu_frequency_{};
    bool pending_=false;
    ID3D12CommandQueue* timeline_queue_=nullptr;
    twinmeleon::frame_timeline::Context timeline_context_;
    static void CheckResult(HRESULT result) {
        if(FAILED(result))throw std::runtime_error("GPU cost query failed HRESULT="+std::to_string(result));
    }
public:
    void Begin(ID3D12Device* device,ID3D12CommandQueue* queue,ID3D12GraphicsCommandList* list) {
        if(!Enabled())return;
        if(!queries_) {
            D3D12_QUERY_HEAP_DESC query{};query.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP;query.Count=2;
            CheckResult(device->CreateQueryHeap(&query,IID_PPV_ARGS(&queries_)));
            D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=16;
            desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            CheckResult(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback_)));
            CheckResult(queue->GetTimestampFrequency(&frequency_));
            QueryPerformanceFrequency(&cpu_frequency_);
        }
        CheckResult(queue->GetClockCalibration(&calibrated_gpu_,&calibrated_cpu_));
        timeline_queue_=queue;timeline_context_=twinmeleon::frame_timeline::context;
        list->EndQuery(queries_.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0);
    }
    void End(ID3D12GraphicsCommandList* list) {
        if(!queries_)return;
        list->EndQuery(queries_.Get(),D3D12_QUERY_TYPE_TIMESTAMP,1);
        list->ResolveQueryData(queries_.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,2,readback_.Get(),0);
        QueryPerformanceCounter(&submitted_);
        pending_=true;
    }
    void Read(Metric metric,Metric queue_lag=host_packet_queue_lag) {
        if(!queries_ || !pending_)return;
        pending_=false;
        UINT64* ticks=nullptr;const D3D12_RANGE range{0,16};
        CheckResult(readback_->Map(0,&range,reinterpret_cast<void**>(&ticks)));
        const auto started=ticks[0],ended=ticks[1],elapsed=ended-started;const D3D12_RANGE empty{};readback_->Unmap(0,&empty);
        Add(metric,static_cast<unsigned long long>(elapsed*1000000000.0/frequency_));
        const auto gpu_start_cpu=calibrated_cpu_+static_cast<double>(started-calibrated_gpu_)*cpu_frequency_.QuadPart/frequency_;
        const auto lag_ns=(gpu_start_cpu-submitted_.QuadPart)*1000000000.0/cpu_frequency_.QuadPart;
        if(lag_ns>=0 && queue_lag!=count)Add(queue_lag,static_cast<unsigned long long>(lag_ns));
        if(twinmeleon::frame_timeline::Active()){
            const auto convert=[&](UINT64 tick){return static_cast<double>(calibrated_cpu_)+(static_cast<double>(tick)-calibrated_gpu_)*cpu_frequency_.QuadPart/frequency_;};
            twinmeleon::frame_timeline::Gpu(names[metric],convert(started),convert(ended),reinterpret_cast<uint64_t>(timeline_queue_),timeline_context_);
        }
    }
};
}
