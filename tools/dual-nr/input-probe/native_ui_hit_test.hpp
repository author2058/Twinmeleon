#pragma once
#include "native_ui_contract.hpp"
#include "native_ui_hit_bytecode.hpp"
#include <cassert>
#include <utility>

namespace input_probe {
// Click-time query against the displayed UI caches. Only two bit masks cross
// the GPU/CPU boundary, never framebuffer pixels. Nothing runs on mouse move.
class NativeUiHitTest {
    ComPtr<ID3D12RootSignature> root_;
    ComPtr<ID3D12PipelineState> pipeline_;
    ComPtr<ID3D12DescriptorHeap> heap_;
    ComPtr<ID3D12Resource> result_, readback_;
    void CreateResources(ID3D12Device* device) {
        ComPtr<ID3DBlob> signature;
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0};
        D3D12_ROOT_PARAMETER parameters[3]{};
        parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[0].DescriptorTable={1,&range};
        parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
        parameters[1].Descriptor.ShaderRegister=0;
        parameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[2].Constants={0,0,2};
        D3D12_ROOT_SIGNATURE_DESC desc{3,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        Check(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&signature,nullptr),"UI hit root Serialize");
        Check(device->CreateRootSignature(0,signature->GetBufferPointer(),signature->GetBufferSize(),IID_PPV_ARGS(&root_)),"UI hit root Create");
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature=root_.Get(); pipeline.CS={native_ui_hit_bytecode,sizeof(native_ui_hit_bytecode)};
        Check(device->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&pipeline_)),"UI hit pipeline Create");
        D3D12_DESCRIPTOR_HEAP_DESC heap{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,2,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
        Check(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&heap_)),"UI hit heap Create");
        D3D12_RESOURCE_DESC buffer{};
        buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=sizeof(NativeUiHitResult); buffer.Height=1;
        buffer.DepthOrArraySize=buffer.MipLevels=1; buffer.SampleDesc.Count=1;
        buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; buffer.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        D3D12_HEAP_PROPERTIES memory{}; memory.Type=D3D12_HEAP_TYPE_DEFAULT;
        Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&result_)),"UI hit result Create");
        memory.Type=D3D12_HEAP_TYPE_READBACK; buffer.Flags=D3D12_RESOURCE_FLAG_NONE;
        Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback_)),"UI hit readback Create");
    }
public:
    NativeUiHitResult observed{};
    void Prepare(ID3D12Device* device) {
        if (root_) return;
        NativeUiHitTest prepared;
        prepared.CreateResources(device);
        *this = std::move(prepared);
    }
    void Record(ID3D12Device* device, ID3D12GraphicsCommandList* list, ID3D12Resource* a, ID3D12Resource* b, POINT point) noexcept {
        assert(root_);
        ID3D12Resource* images[]={a,b};
        auto handle=heap_->GetCPUDescriptorHandleForHeapStart();
        const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format=DXGI_FORMAT_R8G8B8A8_UNORM; view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; view.Texture2D.MipLevels=1;
        for (auto* image:images) { device->CreateShaderResourceView(image,&view,handle); handle.ptr+=stride; }
        // The test may bind the same texture twice; transition each identity once.
        auto before=Transition(a,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1,&before);
        if (b!=a) { before=Transition(b,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE); list->ResourceBarrier(1,&before); }
        auto* heap=heap_.Get(); list->SetDescriptorHeaps(1,&heap);
        list->SetComputeRootSignature(root_.Get()); list->SetPipelineState(pipeline_.Get());
        list->SetComputeRootDescriptorTable(0,heap_->GetGPUDescriptorHandleForHeapStart());
        list->SetComputeRootUnorderedAccessView(1,result_->GetGPUVirtualAddress());
        const unsigned coordinates[]={static_cast<unsigned>(point.x),static_cast<unsigned>(point.y)};
        list->SetComputeRoot32BitConstants(2,2,coordinates,0); list->Dispatch(1,1,1);
        auto result=Transition(result_.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->ResourceBarrier(1,&result); list->CopyBufferRegion(readback_.Get(),0,result_.Get(),0,sizeof(NativeUiHitResult));
        result=Transition(result_.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        list->ResourceBarrier(1,&result);
        auto after=Transition(a,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON); list->ResourceBarrier(1,&after);
        if (b!=a) { after=Transition(b,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON); list->ResourceBarrier(1,&after); }
    }
    NativeUiHitResult Read() {
        void* mapped=nullptr; D3D12_RANGE range{0,sizeof(NativeUiHitResult)};
        Check(readback_->Map(0,&range,&mapped),"UI hit Map"); std::memcpy(&observed,mapped,sizeof(observed));
        D3D12_RANGE empty{}; readback_->Unmap(0,&empty); return observed;
    }
};
}
