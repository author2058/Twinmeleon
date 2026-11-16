#pragma once
#include "native_ui_contract.hpp"
#include <d3dcompiler.h>

namespace input_probe {
// Experimental rectangular-panel anchor, not a connected-component replacement.
// Coordinates stay on the GPU through Stamp; Read exists only for the fixture.
class NativeUiCornerProbe {
public:
    struct Result { unsigned left, top, right, bottom, candidates, raw_candidates, stamped, reserved; };
private:
    ComPtr<ID3D12RootSignature> root_;
    std::array<ComPtr<ID3D12PipelineState>,3> pipelines_;
    ComPtr<ID3D12DescriptorHeap> heap_;
    ComPtr<ID3D12Resource> groups_, result_, readback_, canvas_, pixel_;
    unsigned width_, height_, step_, columns_, rows_, group_columns_, group_rows_, mode_;
    UINT64 allocation_bytes_=0;
public:
    void Init(ID3D12Device* device,unsigned width,unsigned height,unsigned step=8,unsigned mode=0) {
        width_=width; height_=height; step_=step;mode_=mode;
        columns_=(width+step-1)/step+1; rows_=(height+step-1)/step+1;
        group_columns_=(columns_+7)/8; group_rows_=(rows_+7)/8;
        static const char shader[]=R"(
Texture2D<float4> image : register(t0);
RWByteAddressBuffer groups : register(u0);
RWByteAddressBuffer result : register(u1);
RWTexture2D<float4> canvas : register(u2);
cbuffer Dimensions : register(b0) { uint width; uint height; uint step; uint columns; uint rows; uint group_columns; uint group_count; uint mode; };
bool Alpha(int x,int y) { return x>=0 && y>=0 && x<int(width) && y<int(height) ? image.Load(int3(x,y,0)).a>0 : false; }
uint Area(uint4 box) { return box.z>box.x && box.w>box.y ? (box.z-box.x)*(box.w-box.y) : 0; }
uint4 Select(uint4 a,uint4 b) {
    uint aa=Area(a),ba=Area(b);
    return ba>aa || (ba==aa && (b.y<a.y || (b.y==a.y && b.z>a.z))) ? b : a;
}
groupshared uint4 boxes[64];
groupshared uint2 counts[64];
[numthreads(8,8,1)] void Detect(uint3 p:SV_DispatchThreadID,uint3 group:SV_GroupID,uint index:SV_GroupIndex) {
    uint4 box=uint4(width,height,0,0); uint2 count=0;
    if(p.x<columns && p.y<rows) {
        int x=(int(p.x)-1)*int(step),y=(int(p.y)-1)*int(step);
        int x1=x+int(step),y1=y+int(step);
        uint mask=uint(Alpha(x,y))|uint(Alpha(x1,y))*2|uint(Alpha(x,y1))*4|uint(Alpha(x1,y1))*8;
        if(mask==4) {
            count.y=1;
            int top=y+1,right=x+1;
            while(top<=y1 && !Alpha(x,top)) ++top;
            while(right<=x1 && Alpha(right,y1)) ++right;
            int west=x;
            while(Alpha(west-int(step),y1)) west-=int(step);
            int left=west-int(step)+1;
            while(left<=west && !Alpha(left,y1)) ++left;
            int south=y1;
            while(Alpha(x,south+int(step))) south+=int(step);
            int bottom=south+1;
            while(bottom<=south+int(step) && Alpha(x,bottom)) ++bottom;
            if(mode==1) {
                // Move the two refinement rays away from a rounded corner.
                // This assumes a filled panel; it does not prove connectivity.
                int middle_x=(left+x)/2,middle_y=(y1+bottom)/2;
                int north=y1;
                while(Alpha(middle_x,north-int(step)))north-=int(step);
                top=north-int(step)+1;
                while(top<=north && !Alpha(middle_x,top))++top;
                int east=x;
                while(Alpha(east+int(step),middle_y))east+=int(step);
                right=east+1;
                while(right<=east+int(step) && Alpha(right,middle_y))++right;
            }
            if(right-left>160 && bottom-top>120) { box=uint4(left,top,right,bottom);count.x=1; }
        }
    }
    boxes[index]=box; counts[index]=count; GroupMemoryBarrierWithGroupSync();
    for(uint span=32;span;span/=2) {
        if(index<span) {
            boxes[index]=Select(boxes[index],boxes[index+span]);
            counts[index]+=counts[index+span];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if(index==0) { uint offset=(group.x+group.y*group_columns)*32; groups.Store4(offset,boxes[0]);groups.Store4(offset+16,uint4(counts[0],0,0)); }
}
[numthreads(64,1,1)] void Reduce(uint index:SV_GroupIndex) {
    uint4 box=uint4(width,height,0,0);uint2 count=0;
    for(uint i=index;i<group_count;i+=64) { box=Select(box,groups.Load4(i*32));count+=groups.Load2(i*32+16); }
    boxes[index]=box;counts[index]=count;GroupMemoryBarrierWithGroupSync();
    for(uint span=32;span;span/=2) {
        if(index<span) { boxes[index]=Select(boxes[index],boxes[index+span]);counts[index]+=counts[index+span]; }
        GroupMemoryBarrierWithGroupSync();
    }
    if(index==0) { result.Store4(0,boxes[0]);result.Store4(16,uint4(counts[0],0,0)); }
}
[numthreads(8,8,1)] void Stamp(uint3 p:SV_DispatchThreadID) {
    if(result.Load(16)==0)return;
    uint4 box=result.Load4(0);
    uint2 position=uint2(box.z-8,box.y+8)+p.xy;
    if(position.x<width && position.y<height)canvas[position]=float4(0.25,0.75,1,1);
    if(p.x==0 && p.y==0)result.Store(24,1);
}
)";
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,2,0,1}};
        D3D12_ROOT_PARAMETER parameters[5]{};
        parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;parameters[0].DescriptorTable={1,&ranges[0]};
        parameters[1].ParameterType=parameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
        parameters[1].Descriptor.ShaderRegister=0;parameters[2].Descriptor.ShaderRegister=1;
        parameters[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;parameters[3].Constants={0,0,8};
        parameters[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;parameters[4].DescriptorTable={1,&ranges[1]};
        D3D12_ROOT_SIGNATURE_DESC root{5,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> signature,errors;
        Check(D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&signature,&errors),"corner root Serialize");
        Check(device->CreateRootSignature(0,signature->GetBufferPointer(),signature->GetBufferSize(),IID_PPV_ARGS(&root_)),"corner root Create");
        const char* entries[]={"Detect","Reduce","Stamp"};
        for(unsigned i=0;i<3;++i) {
            ComPtr<ID3DBlob> code;
            const auto hr=D3DCompile(shader,sizeof(shader)-1,"native-ui-corner",nullptr,nullptr,entries[i],"cs_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&errors);
            if(FAILED(hr)&&errors)std::fwrite(errors->GetBufferPointer(),1,errors->GetBufferSize(),stderr);
            Check(hr,"corner shader Compile");
            D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};pipeline.pRootSignature=root_.Get();pipeline.CS={code->GetBufferPointer(),code->GetBufferSize()};
            Check(device->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&pipelines_[i])),"corner pipeline Create");
        }
        D3D12_DESCRIPTOR_HEAP_DESC heap{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,2,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
        Check(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&heap_)),"corner heap Create");
        D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Height=1;buffer.DepthOrArraySize=buffer.MipLevels=1;
        buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;buffer.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_DEFAULT;
        buffer.Width=group_columns_*group_rows_*32;
        Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&groups_)),"corner groups Create");
        buffer.Width=sizeof(Result);
        Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&result_)),"corner result Create");
        const auto group_desc=groups_->GetDesc(),result_desc=result_->GetDesc();
        allocation_bytes_=device->GetResourceAllocationInfo(0,1,&group_desc).SizeInBytes+device->GetResourceAllocationInfo(0,1,&result_desc).SizeInBytes;
        buffer.Flags=D3D12_RESOURCE_FLAG_NONE;memory.Type=D3D12_HEAP_TYPE_READBACK;
        Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback_)),"corner readback Create");
        buffer.Width=D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
        Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&pixel_)),"corner pixel Create");
        D3D12_RESOURCE_DESC texture{};texture.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;texture.Width=width;texture.Height=height;
        texture.DepthOrArraySize=texture.MipLevels=1;texture.SampleDesc.Count=1;texture.Format=DXGI_FORMAT_R8G8B8A8_UNORM;texture.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        memory.Type=D3D12_HEAP_TYPE_DEFAULT;
        Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&texture,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&canvas_)),"corner canvas Create");
        auto handle=heap_->GetCPUDescriptorHandleForHeapStart();handle.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_UNORDERED_ACCESS_VIEW_DESC view{};view.Format=texture.Format;view.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
        device->CreateUnorderedAccessView(canvas_.Get(),nullptr,&view,handle);
    }
    void Record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* image) {
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=DXGI_FORMAT_R8G8B8A8_UNORM;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.Texture2D.MipLevels=1;
        device->CreateShaderResourceView(image,&view,heap_->GetCPUDescriptorHandleForHeapStart());
        auto before=Transition(image,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);list->ResourceBarrier(1,&before);
        auto* heap=heap_.Get();list->SetDescriptorHeaps(1,&heap);list->SetComputeRootSignature(root_.Get());
        list->SetComputeRootDescriptorTable(0,heap_->GetGPUDescriptorHandleForHeapStart());
        list->SetComputeRootUnorderedAccessView(1,groups_->GetGPUVirtualAddress());list->SetComputeRootUnorderedAccessView(2,result_->GetGPUVirtualAddress());
        const unsigned dims[]={width_,height_,step_,columns_,rows_,group_columns_,group_columns_*group_rows_,mode_};list->SetComputeRoot32BitConstants(3,8,dims,0);
        list->SetComputeRootDescriptorTable(4,heap_->GetGPUDescriptorHandleForHeapStart());
        D3D12_RESOURCE_BARRIER sync{};sync.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;
        list->SetPipelineState(pipelines_[0].Get());list->Dispatch(group_columns_,group_rows_,1);list->ResourceBarrier(1,&sync);
        list->SetPipelineState(pipelines_[1].Get());list->Dispatch(1,1,1);list->ResourceBarrier(1,&sync);
        auto after=Transition(image,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);list->ResourceBarrier(1,&after);
    }
    void StampAndCopy(ID3D12Device* device,ID3D12GraphicsCommandList* list,POINT expected_pixel) {
        const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        auto cpu=heap_->GetCPUDescriptorHandleForHeapStart();cpu.ptr+=stride;
        auto gpu=heap_->GetGPUDescriptorHandleForHeapStart();gpu.ptr+=stride;
        const float clear[4]{};list->ClearUnorderedAccessViewFloat(gpu,cpu,canvas_.Get(),clear,0,nullptr);
        D3D12_RESOURCE_BARRIER sync{};sync.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;list->ResourceBarrier(1,&sync);
        list->SetPipelineState(pipelines_[2].Get());list->Dispatch(1,1,1);list->ResourceBarrier(1,&sync);
        D3D12_RESOURCE_BARRIER before[]={Transition(result_.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE),Transition(canvas_.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE)};
        list->ResourceBarrier(2,before);list->CopyBufferRegion(readback_.Get(),0,result_.Get(),0,sizeof(Result));
        D3D12_TEXTURE_COPY_LOCATION source{};source.pResource=canvas_.Get();source.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION target{};target.pResource=pixel_.Get();target.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        target.PlacedFootprint.Footprint={DXGI_FORMAT_R8G8B8A8_UNORM,1,1,1,D3D12_TEXTURE_DATA_PITCH_ALIGNMENT};
        const auto x=static_cast<unsigned>(expected_pixel.x),y=static_cast<unsigned>(expected_pixel.y);
        const D3D12_BOX box{x,y,0,x+1,y+1,1};list->CopyTextureRegion(&target,0,0,0,&source,&box);
        D3D12_RESOURCE_BARRIER after[]={Transition(result_.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS),Transition(canvas_.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS)};list->ResourceBarrier(2,after);
    }
    Result Read() {
        void* mapped=nullptr;D3D12_RANGE range{0,sizeof(Result)};Check(readback_->Map(0,&range,&mapped),"corner result Map");
        const auto value=*static_cast<Result*>(mapped);D3D12_RANGE empty{};readback_->Unmap(0,&empty);return value;
    }
    unsigned Pixel() {
        void* mapped=nullptr;D3D12_RANGE range{0,4};Check(pixel_->Map(0,&range,&mapped),"corner pixel Map");
        const auto value=*static_cast<unsigned*>(mapped);D3D12_RANGE empty{};pixel_->Unmap(0,&empty);return value;
    }
    UINT64 ScratchBytes() const { return groups_->GetDesc().Width+result_->GetDesc().Width; }
    UINT64 AllocationBytes() const { return allocation_bytes_; }
};
}
