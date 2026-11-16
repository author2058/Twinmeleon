#pragma once
#include <d3d11_4.h>
#include <dxgi1_2.h>
#include "../../../src/ui/dual_nr_ui_bridge.hpp"
#include "audience_selection.hpp"
#include "audience_producer_fence.hpp"

namespace ngx_source {
using namespace ngx_host;
inline std::uint64_t audience_generation=0;
// Same NT shared-texture transport as the existing generic D3D12 output.
// Both game APIs consume through the product's existing D3D11 compositor.
struct AudiencePair {
    ComPtr<ID3D11Device> consumer;
    ComPtr<ID3D11DeviceContext4> context;
    std::array<ComPtr<ID3D11Texture2D>,2> textures;
    std::array<ComPtr<ID3D11ShaderResourceView>,2> views;
    std::array<ComPtr<ID3D12Resource>,2> resources;
    ComPtr<ID3D12Fence> finished;
    ComPtr<ID3D11Fence> finished11;
    AudienceProducerFence producer;
    UINT64 reads=0, written=0;
    unsigned valid_mask=0,frame_mask=0;
    twinmeleon::ui::dual_nr_audience_pair pair;
    AudienceSelection selection;
    bool Initialize(ID3D12Device* source,ID3D12Fence* ready,ID3D11Device* device,ID3D11DeviceContext* immediate,const D3D12_RESOURCE_DESC& shape) {
        if(consumer.Get()==device)return producer.Bind(source,ready,device);
        if(consumer)throw std::runtime_error("Audience consumer device changed before source retirement");
        Check(immediate->QueryInterface(IID_PPV_ARGS(&context)),"Audience D3D11 context4");
        ComPtr<ID3D11Device5> device5; Check(device->QueryInterface(IID_PPV_ARGS(&device5)),"Audience D3D11 device5");
        D3D11_TEXTURE2D_DESC desc{};desc.Width=static_cast<UINT>(shape.Width);desc.Height=shape.Height;
        desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;desc.Format=shape.Format;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        desc.MiscFlags=D3D11_RESOURCE_MISC_SHARED|D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
        for(unsigned i=0;i<2;++i) {
            Check(device->CreateTexture2D(&desc,nullptr,&textures[i]),"Audience shared texture");
            Check(device->CreateShaderResourceView(textures[i].Get(),nullptr,&views[i]),"Audience shared view");
            ComPtr<IDXGIResource1> shared;Check(textures[i].As(&shared),"Audience DXGI resource");
            HANDLE handle=nullptr;Check(shared->CreateSharedHandle(nullptr,DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,nullptr,&handle),"Audience texture handle");
            const auto result=source->OpenSharedHandle(handle,IID_PPV_ARGS(&resources[i]));CloseHandle(handle);Check(result,"Audience D3D12 shared texture");
        }
        Check(source->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&finished)),"Audience consumer fence");
        HANDLE handle=nullptr;Check(source->CreateSharedHandle(finished.Get(),nullptr,GENERIC_ALL,nullptr,&handle),"Audience fence handle");
        const auto result=device5->OpenSharedFence(handle,IID_PPV_ARGS(&finished11));CloseHandle(handle);Check(result,"Audience D3D11 shared fence");
        producer.Bind(source,ready,device);
        consumer=device;pair.width=static_cast<unsigned>(desc.Width);pair.height=desc.Height;pair.format=desc.Format;pair.a=views[0].Get();pair.b=views[1].Get();pair.generation=++audience_generation;
        return true;
    }
    void Copy(ID3D12CommandQueue* queue,ID3D12GraphicsCommandList* commands,ID3D12Resource* a,ID3D12Resource* b,UINT64 serial,const DisplaySettings& settings,
              unsigned processed,const std::array<unsigned,2>& stages,const std::array<unsigned long long,2>& source_sequences,
              unsigned forced_mask=UINT_MAX) {
        if(!consumer)return;
        pair.mode=DisplayMode(settings.mode);pair.wipe=settings.wipe;pair.crop=settings.crop;
        pair.animation=settings.animation;
        const auto mask=forced_mask==UINT_MAX?selection.CopyMask(processed):forced_mask;
        if(!mask)return;
        if(reads)Check(queue->Wait(finished.Get(),reads),"Audience previous read GPU wait");
        ID3D12Resource* inputs[]={a,b};
        for(unsigned i=0;i<2;++i) {
            if(!(mask&(1u<<i)))continue;
            // Copy inputs return to COMMON before later composition in this
            // same list. Implicit promotion only decays at submission end.
            const D3D12_RESOURCE_BARRIER before[]={
                Transition(inputs[i],D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE),
                Transition(resources[i].Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST)};
            commands->ResourceBarrier(2,before);
            commands->CopyResource(resources[i].Get(),inputs[i]);
            const D3D12_RESOURCE_BARRIER after[]={
                Transition(inputs[i],D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON),
                Transition(resources[i].Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON)};
            commands->ResourceBarrier(2,after);
            if(i){pair.b_stage=stages[i];pair.b_source_sequence=source_sequences[i];}
            else {pair.a_stage=stages[i];pair.a_source_sequence=source_sequences[i];}
        }
        written=serial;pair.serial=serial;pair.game_post_effects_mask&=~mask;
        valid_mask|=mask;frame_mask|=mask;
    }
    void EndFrame() {selection.EndFrame();frame_mask=0;}
    bool Draw(void* data,twinmeleon::ui::dual_nr_audience_draw draw) {
        if(!written || !pair.available_mask || (pair.available_mask&~valid_mask) || !draw)return false;
        Check(context->Wait(producer.shared.Get(),written),"Audience pair ready GPU wait");
        const bool rendered=draw(data,pair);
        Check(context->Signal(finished11.Get(),++reads),"Audience read finished signal");
        context->Flush();
        if(!rendered)throw std::runtime_error("Audience compositor failed: generation="+std::to_string(pair.generation)+" frame="+std::to_string(pair.serial)+" input="+std::to_string(pair.width)+"x"+std::to_string(pair.height)+" format="+std::to_string(pair.format));
        return rendered;
    }
};
}
