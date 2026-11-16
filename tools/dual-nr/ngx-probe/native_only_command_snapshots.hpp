#pragma once
// CPU argument ownership for native-only commands in a partial G3 recording.
// These snapshots do not implement private replay or read GPU resources.
namespace ngx_native_only {
struct Discard {
    std::optional<D3D12_DISCARD_REGION> region;
    std::vector<D3D12_RECT> rects;
    explicit Discard(const D3D12_DISCARD_REGION* value) {
        if(value){region=*value;if(value->NumRects)rects.assign(value->pRects,value->pRects+value->NumRects);region->pRects=rects.data();}
    }
    const D3D12_DISCARD_REGION* Get() const {return region?&*region:nullptr;}
};
struct Barriers {
    std::vector<D3D12_BARRIER_GROUP> groups;
    struct Contents {
        std::vector<D3D12_GLOBAL_BARRIER> global;
        std::vector<D3D12_BUFFER_BARRIER> buffers;
        std::vector<D3D12_TEXTURE_BARRIER> textures;
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> resources;
    };
    std::vector<Contents> contents;
    Barriers(UINT count,const D3D12_BARRIER_GROUP* values):groups(values,values+count),contents(count) {
        for(UINT i=0;i<count;++i) {
            auto& group=groups[i];auto& data=contents[i];
            if(group.Type==D3D12_BARRIER_TYPE_GLOBAL) {
                data.global.assign(group.pGlobalBarriers,group.pGlobalBarriers+group.NumBarriers);group.pGlobalBarriers=data.global.data();
            } else if(group.Type==D3D12_BARRIER_TYPE_BUFFER) {
                data.buffers.assign(group.pBufferBarriers,group.pBufferBarriers+group.NumBarriers);group.pBufferBarriers=data.buffers.data();
                for(const auto& value:data.buffers){data.resources.emplace_back(value.pResource);ngx_command_tape::Reference(value.pResource);}
            } else if(group.Type==D3D12_BARRIER_TYPE_TEXTURE) {
                data.textures.assign(group.pTextureBarriers,group.pTextureBarriers+group.NumBarriers);group.pTextureBarriers=data.textures.data();
                for(const auto& value:data.textures){data.resources.emplace_back(value.pResource);ngx_command_tape::Reference(value.pResource);}
            } else throw std::runtime_error("Invalid native barrier group type");
        }
    }
};
struct Graph {
    D3D12_DISPATCH_GRAPH_DESC description;
    std::vector<D3D12_NODE_CPU_INPUT> nodes;
    std::vector<std::vector<BYTE>> records;
    explicit Graph(const D3D12_DISPATCH_GRAPH_DESC& value):description(value) {
        if(value.Mode==D3D12_DISPATCH_MODE_NODE_CPU_INPUT)nodes.push_back(value.NodeCPUInput);
        else if(value.Mode==D3D12_DISPATCH_MODE_MULTI_NODE_CPU_INPUT) {
            const auto& input=value.MultiNodeCPUInput;
            for(UINT i=0;i<input.NumNodeInputs;++i) {
                D3D12_NODE_CPU_INPUT node;
                memcpy(&node,reinterpret_cast<const BYTE*>(input.pNodeInputs)+i*input.NodeInputStrideInBytes,sizeof(node));nodes.push_back(node);
            }
        }
        records.resize(nodes.size());
        for(size_t i=0;i<nodes.size();++i) {
            auto& node=nodes[i];const auto* bytes=static_cast<const BYTE*>(node.pRecords);
            const auto size=node.NumRecords*node.RecordStrideInBytes;
            if(size)records[i].assign(bytes,bytes+size);node.pRecords=records[i].data();
        }
        if(value.Mode==D3D12_DISPATCH_MODE_NODE_CPU_INPUT)description.NodeCPUInput=nodes[0];
        else if(value.Mode==D3D12_DISPATCH_MODE_MULTI_NODE_CPU_INPUT) {
            description.MultiNodeCPUInput.pNodeInputs=nodes.data();description.MultiNodeCPUInput.NodeInputStrideInBytes=sizeof(D3D12_NODE_CPU_INPUT);
        }
    }
};
}
