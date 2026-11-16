#pragma once
#include <d3d12.h>
#include <map>
#include <vector>
#include <stdexcept>
#include <string>
#include <algorithm>

namespace twinmeleon::d3d12_replay_resource_parts {
using States=std::map<UINT,D3D12_RESOURCE_STATES>;
inline States writable_range(const D3D12_RESOURCE_DESC& shape,UINT mip,UINT first,UINT count,
    UINT plane,D3D12_RESOURCE_STATES state) {
    if(shape.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER)return {{0,state}};
    const UINT arrays=shape.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE3D?1:shape.DepthOrArraySize;
    if(first<arrays && count==UINT_MAX)count=arrays-first;
    // Validate against the actual resource before allocating one entry per
    // slice. An unchecked view count can otherwise expand billions of nodes.
    if(mip>=shape.MipLevels || first>=arrays || count>arrays-first)
        throw std::runtime_error("Downstream writable view range exceeds resource: dimension="+
            std::to_string(shape.Dimension)+" mips="+std::to_string(shape.MipLevels)+
            " arrays="+std::to_string(arrays)+" mip="+std::to_string(mip)+
            " first="+std::to_string(first)+" count="+std::to_string(count)+" plane="+std::to_string(plane));
    States result;
    for(UINT offset=0;offset<count;++offset)
        result[mip+(first+offset)*shape.MipLevels+plane*shape.MipLevels*arrays]=state;
    return result;
}
inline bool cpu_readback(ID3D12Resource* resource,unsigned copy_dependency=UINT_MAX) {
    D3D12_HEAP_PROPERTIES heap{};D3D12_HEAP_FLAGS flags{};
    const auto result=resource->GetHeapProperties(&heap,&flags);
    if(FAILED(result)) {
        const auto shape=resource->GetDesc();
        throw std::runtime_error("Downstream resource heap properties are unavailable: hresult="+
            std::to_string(static_cast<UINT>(result))+" resource="+std::to_string(reinterpret_cast<uintptr_t>(resource))+
            " dimension="+std::to_string(shape.Dimension)+" width="+std::to_string(shape.Width)+
            " height="+std::to_string(shape.Height)+" flags="+std::to_string(shape.Flags)+
            " copy_dependency="+std::to_string(copy_dependency));
    }
    return heap.Type==D3D12_HEAP_TYPE_READBACK;
}
inline void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,UINT part,
    D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
    if(before==after)return;
    D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={resource,part,before,after};list->ResourceBarrier(1,&barrier);
}
// Other subresources can have an initial state supplied by a later-recorded
// engine prologue. Do not touch them when copying one view's actual footprint.
inline void copy(ID3D12GraphicsCommandList* list,ID3D12Resource* original,ID3D12Resource* shadow,
    D3D12_RESOURCE_STATES shadow_base,States& shadow_parts,const States& selected) {
    const bool buffer=original->GetDesc().Dimension==D3D12_RESOURCE_DIMENSION_BUFFER;
    for(const auto& [part,value]:selected) {
        const auto prior=shadow_parts.contains(part)?shadow_parts.at(part):shadow_base;
        transition(list,shadow,part,prior,D3D12_RESOURCE_STATE_COPY_DEST);
        transition(list,original,part,value,D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(buffer)list->CopyResource(shadow,original);
        else {
            D3D12_TEXTURE_COPY_LOCATION from{},to{};
            from.pResource=original;to.pResource=shadow;
            from.Type=to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            from.SubresourceIndex=to.SubresourceIndex=part;
            list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        }
        transition(list,original,part,D3D12_RESOURCE_STATE_COPY_SOURCE,value);
        transition(list,shadow,part,D3D12_RESOURCE_STATE_COPY_DEST,value);
        shadow_parts[part]=value;
    }
}
inline std::vector<UINT> reads(const D3D12_RESOURCE_DESC& shape,const D3D12_SHADER_RESOURCE_VIEW_DESC* view,UINT total) {
    std::vector<UINT> result;
    if(!view){for(UINT part=0;part<total;++part)result.push_back(part);return result;}
    if(shape.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER)return {0};
    UINT mip=0,levels=1,first=0,layers=1,plane=0;
    switch(view->ViewDimension) {
    case D3D12_SRV_DIMENSION_TEXTURE1D:mip=view->Texture1D.MostDetailedMip;levels=view->Texture1D.MipLevels;break;
    case D3D12_SRV_DIMENSION_TEXTURE1DARRAY:mip=view->Texture1DArray.MostDetailedMip;levels=view->Texture1DArray.MipLevels;first=view->Texture1DArray.FirstArraySlice;layers=view->Texture1DArray.ArraySize;break;
    case D3D12_SRV_DIMENSION_TEXTURE2D:mip=view->Texture2D.MostDetailedMip;levels=view->Texture2D.MipLevels;plane=view->Texture2D.PlaneSlice;break;
    case D3D12_SRV_DIMENSION_TEXTURE2DARRAY:mip=view->Texture2DArray.MostDetailedMip;levels=view->Texture2DArray.MipLevels;first=view->Texture2DArray.FirstArraySlice;layers=view->Texture2DArray.ArraySize;plane=view->Texture2DArray.PlaneSlice;break;
    case D3D12_SRV_DIMENSION_TEXTURE2DMS:break;
    case D3D12_SRV_DIMENSION_TEXTURE2DMSARRAY:first=view->Texture2DMSArray.FirstArraySlice;layers=view->Texture2DMSArray.ArraySize;break;
    case D3D12_SRV_DIMENSION_TEXTURE3D:mip=view->Texture3D.MostDetailedMip;levels=view->Texture3D.MipLevels;break;
    case D3D12_SRV_DIMENSION_TEXTURECUBE:mip=view->TextureCube.MostDetailedMip;levels=view->TextureCube.MipLevels;layers=6;break;
    case D3D12_SRV_DIMENSION_TEXTURECUBEARRAY:mip=view->TextureCubeArray.MostDetailedMip;levels=view->TextureCubeArray.MipLevels;first=view->TextureCubeArray.First2DArrayFace;layers=view->TextureCubeArray.NumCubes==UINT_MAX?UINT_MAX:view->TextureCubeArray.NumCubes*6;break;
    default:throw std::runtime_error("Downstream SRV footprint type is unsupported");
    }
    const UINT arrays=shape.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE3D?1:shape.DepthOrArraySize;
    if(mip>=shape.MipLevels || first>=arrays)throw std::runtime_error("Downstream SRV footprint exceeds resource");
    if(levels==UINT_MAX)levels=shape.MipLevels-mip;
    if(layers==UINT_MAX)layers=arrays-first;
    if(UINT64(mip)+levels>shape.MipLevels || UINT64(first)+layers>arrays)throw std::runtime_error("Downstream SRV range exceeds resource");
    for(UINT layer=first;layer<first+layers;++layer)for(UINT level=mip;level<mip+levels;++level) {
        const UINT part=level+layer*shape.MipLevels+plane*shape.MipLevels*arrays;
        if(part>=total)throw std::runtime_error("Downstream SRV plane exceeds resource");
        result.push_back(part);
    }
    return result;
}
}
