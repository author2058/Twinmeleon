#pragma once
#include "host_contract.hpp"

namespace ngx_host {
// Resource transport generations are independent of the plugin/runtime and
// NGX feature lifetimes. Only a changed texture shape needs a private object.
struct HostResourceBank {
    std::array<ComPtr<ID3D12Resource>,3> inputs,private_inputs;
    ComPtr<ID3D12Resource> output;
    HANDLE output_handle=nullptr;
    unsigned generation=0;
    std::array<bool,3> copied{};
    ~HostResourceBank(){if(output_handle)CloseHandle(output_handle);}
    HostResourceBank()=default;
    HostResourceBank(const HostResourceBank&)=delete;
    HostResourceBank& operator=(const HostResourceBank&)=delete;

    void CopyInputs(ID3D12GraphicsCommandList* list,bool api11) {
        const auto reading=api11?D3D12_RESOURCE_STATE_COMMON:D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        for(unsigned i=0;i<inputs.size();++i) {
            if(!inputs[i])continue;
            if(copied[i] || api11) {
                const auto change=Transition(private_inputs[i].Get(),reading,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES);
                list->ResourceBarrier(1,&change);
            }
            list->CopyResource(private_inputs[i].Get(),inputs[i].Get());
            const auto change=Transition(private_inputs[i].Get(),D3D12_RESOURCE_STATE_COPY_DEST,reading,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES);
            list->ResourceBarrier(1,&change);copied[i]=true;
        }
    }

    template<class Create> bool Bind(ID3D12Device* device,unsigned pid,unsigned lane,const Shared& packet,bool api11,Create create) {
        if(output && generation==packet.input_generation)return false;
        const wchar_t* names[]={L"color",L"depth",L"motion"};
        for(unsigned i=0;i<3;++i) {
            auto desc=packet.inputs[i];
            if(desc.Dimension==D3D12_RESOURCE_DIMENSION_UNKNOWN) {
                inputs[i].Reset();private_inputs[i].Reset();copied[i]=false;continue;
            }
            inputs[i]=Open<ID3D12Resource>(device,pid,ResourceSuffix(packet,names[i]).c_str());
            desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if(api11)desc.Flags|=(D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
            if(!private_inputs[i] || !input_probe::SameShape(private_inputs[i]->GetDesc(),desc)) {
                private_inputs[i]=create(desc,false,D3D12_RESOURCE_STATE_COPY_DEST);copied[i]=false;
            }
        }
        auto desc=packet.output;
        if(api11)desc.Flags|=(D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        if(!output || !input_probe::SameShape(output->GetDesc(),desc))output=create(desc,true,D3D12_RESOURCE_STATE_COMMON);
        if(output_handle){CloseHandle(output_handle);output_handle=nullptr;}
        output_handle=Share(device,output.Get(),pid,LaneSuffix(lane,ResourceSuffix(packet,L"output-resource").c_str()).c_str());
        generation=packet.input_generation;
        return true;
    }
};
}
