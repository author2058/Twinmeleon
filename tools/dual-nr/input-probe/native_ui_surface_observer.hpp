#pragma once
#include "../diagnostic_logging.hpp"
#include "native_ui_contract.hpp"
#include <d3dcompiler.h>
#include <iostream>

namespace input_probe {
// Coarse top-right candidates, refined on the original alpha texture. This is
// panel discovery, not arbitrary alpha connectivity or drag ownership.
class NativeUiSurfaceObserver {
    struct Coverage {
        unsigned menu_left, menu_top, menu_right, menu_bottom;
        unsigned anchor_left, anchor_top, anchor_right, anchor_bottom;
        unsigned samples, candidates, raw_candidates, cursor;
        unsigned sample_left, sample_top, sample_right, sample_bottom;
    };
    ComPtr<ID3D12RootSignature> root_;
    std::array<ComPtr<ID3D12PipelineState>,2> pipelines_;
    ComPtr<ID3D12DescriptorHeap> heap_;
    ComPtr<ID3D12Resource> groups_, stats_, readback_;
    unsigned width_=0, height_=0, columns_=0, rows_=0, group_columns_=0, group_rows_=0;
    unsigned min_width_=160, min_height_=120;
    unsigned visibility_kind_=UINT_MAX;
    UINT64 allocation_bytes_=0;
    static constexpr unsigned step=8;
    static unsigned Minimum(const wchar_t* name,unsigned fallback) {
        wchar_t value[32]{};
        const auto length=GetEnvironmentVariableW(name,value,32);
        if(!length)return fallback;
        if(length>=32)throw std::runtime_error("UI menu minimum value too long");
        if(value[0]<L'0' || value[0]>L'9')throw std::runtime_error("UI menu minimum must be an unsigned integer");
        size_t end=0;const auto parsed=std::stoul(value,&end);
        if(end!=length)throw std::runtime_error("UI menu minimum must be an unsigned integer");
        return parsed;
    }
public:
    // Storage is private to Twmn; descriptor heaps and pipelines still belong
    // to the later graphics proxy and must be created through that proxy.
    void PrepareStorage(ID3D12Device* device,unsigned width,unsigned height) {
        width_=width;height_=height;
        columns_=(width+step-1)/step+1;rows_=(height+step-1)/step+1;
        group_columns_=(columns_+7)/8;group_rows_=(rows_+7)/8;
        D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Height=1;
        buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        buffer.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        D3D12_HEAP_PROPERTIES memory{};memory.Type=D3D12_HEAP_TYPE_DEFAULT;
        buffer.Width=static_cast<UINT64>(group_columns_)*group_rows_*sizeof(Coverage);
        Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&groups_)),"UI corner groups Create");
        buffer.Width=sizeof(Coverage);
        Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&stats_)),"UI corner stats Create");
        const auto group_desc=groups_->GetDesc(),stats_desc=stats_->GetDesc();
        allocation_bytes_=device->GetResourceAllocationInfo(0,1,&group_desc).SizeInBytes+device->GetResourceAllocationInfo(0,1,&stats_desc).SizeInBytes;
        buffer.Flags=D3D12_RESOURCE_FLAG_NONE;memory.Type=D3D12_HEAP_TYPE_READBACK;
        Check(device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback_)),"UI corner readback Create");
    }
    void Init(ID3D12Device* device,unsigned width,unsigned height) {
        if(!stats_)PrepareStorage(device,width,height);
        if(width_!=width || height_!=height)throw std::runtime_error("Prepared UI storage dimensions differ from runtime swapchain: prepared="+std::to_string(width_)+"x"+std::to_string(height_)+", runtime="+std::to_string(width)+"x"+std::to_string(height));
        min_width_=Minimum(L"TWINMELEON_DUAL_NR_MENU_MIN_WIDTH",160);
        min_height_=Minimum(L"TWINMELEON_DUAL_NR_MENU_MIN_HEIGHT",120);
        static const char shader[]=R"(
Texture2D<float4> image : register(t0);
RWByteAddressBuffer groups : register(u0);
RWByteAddressBuffer stats : register(u1);
cbuffer Dimensions : register(b0) {
    uint width; uint height; uint step; uint columns;
    uint rows; uint group_columns; uint group_count; uint unused;
    uint cursor_x; uint cursor_y; uint min_width; uint min_height;
};
bool Alpha(int x,int y) {
    [branch] if(x<0 || y<0 || x>=int(width) || y>=int(height))return false;
    return image.Load(int3(x,y,0)).a>0;
}
bool Valid(uint4 box) { return box.z>box.x && box.w>box.y; }
uint4 Union(uint4 a,uint4 b) { return uint4(min(a.xy,b.xy),max(a.zw,b.zw)); }
uint4 Topmost(uint4 a,uint4 b) {
    if(!Valid(b))return a;
    if(!Valid(a))return b;
    return b.y<a.y || (b.y==a.y && (b.x<a.x || (b.x==a.x && b.z>a.z))) ? b : a;
}
bool Menu(uint4 box) {
    uint w=box.z-box.x,h=box.w-box.y;
    if(w>min_width && h>min_height)return true;
    // Saved windows can already be clipped when reopened. Judge bottom/side
    // clips on their other axis; the observed shallow top startup bar still
    // fails the height gate. Discovery has no drag-lifecycle state.
    return (box.w==height && w>min_width && h>0) ||
           ((box.x==0 || box.z==width) && h>min_height && w>0);
}
groupshared uint4 menus[64];
groupshared uint4 anchors[64];
groupshared uint4 counts[64];
groupshared uint4 samples[64];
void Merge(uint a,uint b) {
    menus[a]=Union(menus[a],menus[b]);anchors[a]=Topmost(anchors[a],anchors[b]);
    counts[a].xyz+=counts[b].xyz;counts[a].w|=counts[b].w;
    samples[a]=Union(samples[a],samples[b]);
}
[numthreads(8,8,1)] void Detect(uint3 p:SV_DispatchThreadID,uint3 group:SV_GroupID,uint index:SV_GroupIndex) {
    uint4 box=uint4(width,height,0,0),anchor=box,sample_box=box,count=0;
    if(p.x<columns && p.y<rows) {
        int x=(int(p.x)-1)*int(step),y=(int(p.y)-1)*int(step);
        int x1=x+int(step),y1=y+int(step);
        bool tl=Alpha(x,y);
        uint mask=uint(tl)|uint(Alpha(x1,y))*2|uint(Alpha(x,y1))*4|uint(Alpha(x1,y1))*8;
        if(tl) { count.x=1;sample_box=uint4(x,y,x+1,y+1); }
        if(mask==4) {
            count.z=1;
            int west=x;
            while(Alpha(west-int(step),y1))west-=int(step);
            int left=west-int(step)+1;
            while(left<=west && !Alpha(left,y1))++left;
            int south=y1;
            while(Alpha(x,south+int(step)))south+=int(step);
            int bottom=south+1;
            while(bottom<=south+int(step) && Alpha(x,bottom))++bottom;
            // Interior rays validate the panel's size. Overlapping drawings
            // can extend these bounds, so they must never reposition its corner.
            int middle_x=(left+x)/2,middle_y=(y1+bottom)/2;
            int north=y1;
            while(Alpha(middle_x,north-int(step)))north-=int(step);
            int top=north-int(step)+1;
            while(top<=north && !Alpha(middle_x,top))++top;
            int east=x;
            while(Alpha(east+int(step),middle_y))east+=int(step);
            int right=east+1;
            while(right<=east+int(step) && Alpha(right,middle_y))++right;
            uint4 candidate=uint4(left,top,right,bottom);
            if(Menu(candidate)) {
                box=candidate;count.y=1;
                // Keep both coordinates within the original four-sample cell.
                // A lower tooltip cannot inherit a higher panel's top edge.
                int corner_top=y+1;
                while(corner_top<=y1 && !Alpha(x,corner_top))++corner_top;
                int corner_right=x+1;
                while(corner_right<=x1 && Alpha(corner_right,y1))++corner_right;
                anchor=uint4(corner_right-1,corner_top,corner_right,corner_top+1);
            }
        }
    }
    menus[index]=box;anchors[index]=anchor;counts[index]=count;samples[index]=sample_box;
    GroupMemoryBarrierWithGroupSync();
    for(uint span=32;span;span/=2) {
        if(index<span)Merge(index,index+span);
        GroupMemoryBarrierWithGroupSync();
    }
    if(index==0) {
        uint offset=(group.x+group.y*group_columns)*64;
        groups.Store4(offset,menus[0]);groups.Store4(offset+16,anchors[0]);
        groups.Store4(offset+32,counts[0]);groups.Store4(offset+48,samples[0]);
    }
}
[numthreads(64,1,1)] void Reduce(uint index:SV_GroupIndex) {
    uint4 box=uint4(width,height,0,0),anchor=box,sample_box=box,count=0;
    for(uint i=index;i<group_count;i+=64) {
        uint offset=i*64;
        box=Union(box,groups.Load4(offset));anchor=Topmost(anchor,groups.Load4(offset+16));
        uint4 next=groups.Load4(offset+32);count.xyz+=next.xyz;count.w|=next.w;
        sample_box=Union(sample_box,groups.Load4(offset+48));
    }
    menus[index]=box;anchors[index]=anchor;counts[index]=count;samples[index]=sample_box;
    GroupMemoryBarrierWithGroupSync();
    for(uint span=32;span;span/=2) {
        if(index<span)Merge(index,index+span);
        GroupMemoryBarrierWithGroupSync();
    }
    if(index==0) {
        stats.Store4(0,menus[0]);stats.Store4(16,anchors[0]);
        // A covered corner must not disable the exposed part of another UI.
        // Discovery still excludes a lone OSD; an open layer uses its actual
        // pointer alpha, independent of the subset of discovered panel bounds.
        counts[0].w=uint(Alpha(int(cursor_x),int(cursor_y)));
        stats.Store4(32,counts[0]);stats.Store4(48,samples[0]);
    }
})";
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
        D3D12_ROOT_PARAMETER parameters[4]{};
        parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;parameters[0].DescriptorTable={1,&range};
        parameters[1].ParameterType=parameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
        parameters[1].Descriptor.ShaderRegister=0;parameters[2].Descriptor.ShaderRegister=1;
        parameters[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;parameters[3].Constants={0,0,12};
        D3D12_ROOT_SIGNATURE_DESC desc{4,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> signature,errors;
        Check(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&signature,&errors),"UI corner root Serialize");
        Check(device->CreateRootSignature(0,signature->GetBufferPointer(),signature->GetBufferSize(),IID_PPV_ARGS(&root_)),"UI corner root Create");
        const char* entries[]={"Detect","Reduce"};
        for(unsigned i=0;i<2;++i) {
            ComPtr<ID3DBlob> code;
            const auto hr=D3DCompile(shader,sizeof(shader)-1,"native-ui-corners",nullptr,nullptr,entries[i],"cs_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&errors);
            if(FAILED(hr)&&errors)std::cerr.write(static_cast<const char*>(errors->GetBufferPointer()),errors->GetBufferSize());
            Check(hr,"UI corner shader Compile");
            D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};pipeline.pRootSignature=root_.Get();pipeline.CS={code->GetBufferPointer(),code->GetBufferSize()};
            Check(device->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&pipelines_[i])),"UI corner pipeline Create");
        }
        D3D12_DESCRIPTOR_HEAP_DESC heap{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,1,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
        Check(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&heap_)),"UI corner heap Create");
        std::cerr << "native_ui_corner_config min_width=" << min_width_ << " min_height=" << min_height_
                  << " sample_step=" << step << " scratch_allocation_bytes=" << allocation_bytes_
                  << " stats_resource=" << reinterpret_cast<uintptr_t>(stats_.Get()) << std::endl;
    }
    void Record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* image,POINT cursor) {
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=DXGI_FORMAT_R8G8B8A8_UNORM;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.Texture2D.MipLevels=1;
        device->CreateShaderResourceView(image,&view,heap_->GetCPUDescriptorHandleForHeapStart());
        auto before=Transition(image,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);list->ResourceBarrier(1,&before);
        auto* heap=heap_.Get();list->SetDescriptorHeaps(1,&heap);list->SetComputeRootSignature(root_.Get());
        list->SetComputeRootDescriptorTable(0,heap_->GetGPUDescriptorHandleForHeapStart());
        list->SetComputeRootUnorderedAccessView(1,groups_->GetGPUVirtualAddress());list->SetComputeRootUnorderedAccessView(2,stats_->GetGPUVirtualAddress());
        const unsigned dims[]={width_,height_,step,columns_,rows_,group_columns_,group_columns_*group_rows_,0,
            static_cast<unsigned>(cursor.x),static_cast<unsigned>(cursor.y),min_width_,min_height_};
        list->SetComputeRoot32BitConstants(3,12,dims,0);
        D3D12_RESOURCE_BARRIER sync{};sync.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;
        list->SetPipelineState(pipelines_[0].Get());list->Dispatch(group_columns_,group_rows_,1);list->ResourceBarrier(1,&sync);
        list->SetPipelineState(pipelines_[1].Get());list->Dispatch(1,1,1);list->ResourceBarrier(1,&sync);
        D3D12_RESOURCE_BARRIER after[]={Transition(stats_.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE),
            Transition(image,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE)};
        list->ResourceBarrier(2,after);list->CopyBufferRegion(readback_.Get(),0,stats_.Get(),0,sizeof(Coverage));
        auto restore=Transition(stats_.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);list->ResourceBarrier(1,&restore);
    }
    // Caller has already waited for the existing UI completion fence. Only this
    // 64-byte summary is read, never the framebuffer.
    void Publish(OutputSlot& slot) {
        void* mapped=nullptr;D3D12_RANGE range{0,sizeof(Coverage)};
        Check(readback_->Map(0,&range,&mapped),"UI corner Map");
        const auto value=*static_cast<const Coverage*>(mapped);
        D3D12_RANGE empty{};readback_->Unmap(0,&empty);
        const auto sampled_width=value.sample_right>value.sample_left?value.sample_right-value.sample_left:0;
        const auto sampled_height=value.sample_bottom>value.sample_top?value.sample_bottom-value.sample_top:0;
        // A real large UI can lose every qualified corner (observed in FH6).
        // Reuse its existing coverage; sparse OSDs and shallow startup bars
        // still fail the same minimum dimensions/area without another scan.
        const auto minimum_samples=((static_cast<UINT64>(min_width_)+step-1)/step)*
            ((static_cast<UINT64>(min_height_)+step-1)/step);
        const bool visible=value.candidates || (sampled_width>min_width_ && sampled_height>min_height_ && value.samples>=minimum_samples);
        slot.ui_alpha_samples=value.samples;slot.ui_cursor_covered=value.cursor;
        slot.ui_menu_candidates=value.candidates;
        slot.ui_sample_bounds=value.samples ? RECT{static_cast<LONG>(value.sample_left),static_cast<LONG>(value.sample_top),static_cast<LONG>(value.sample_right),static_cast<LONG>(value.sample_bottom)} : RECT{};
        slot.ui_menu_bounds=value.candidates ? RECT{static_cast<LONG>(value.menu_left),static_cast<LONG>(value.menu_top),static_cast<LONG>(value.menu_right),static_cast<LONG>(value.menu_bottom)} : RECT{};
        slot.ui_badge_anchor=value.candidates ? POINT{static_cast<LONG>(value.anchor_right),static_cast<LONG>(value.anchor_top)} : POINT{};
        InterlockedExchange(&slot.ui_open,visible);
        const unsigned kind=(visible?1u:0u)|(value.candidates?2u:0u);
        if(kind!=visibility_kind_) {
            visibility_kind_=kind;
            twmn_diagnostics::Record(std::cerr,false,twinmeleon::logging::Level::info)
                <<"native_ui_visibility open="<<visible<<" candidates="<<value.candidates<<" alpha_samples="<<value.samples
                <<" sampled_width="<<sampled_width<<" sampled_height="<<sampled_height<<" coverage_without_corner="<<(kind==1)<<std::endl;
        }
        if(twmn_diagnostics::Detailed())twmn_diagnostics::Record(std::cerr) << "native_ui_coverage alpha_samples=" << value.samples
            << " sample_step=" << step << " candidates=" << value.candidates << " raw_candidates=" << value.raw_candidates
            << " menu_bounds=" << slot.ui_menu_bounds.left << ',' << slot.ui_menu_bounds.top << ',' << slot.ui_menu_bounds.right << ',' << slot.ui_menu_bounds.bottom
            << " menu_cursor=" << value.cursor << " badge_anchor=" << slot.ui_badge_anchor.x << ',' << slot.ui_badge_anchor.y
            << " metadata_bytes=" << sizeof(Coverage) << std::endl;
    }
    UINT64 AllocationBytes() const { return allocation_bytes_; }
};
}
