#include "host_d3d11.hpp"
#include "output_observation.hpp"
#include "native_ui_d3d11_test.hpp"
#include <d3d11_4.h>
#include <iostream>
using namespace ngx_host;
int main() {try {
    ComPtr<IDXGIFactory4> factory;Check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"test factory");
    ComPtr<IDXGIAdapter> adapter;Check(factory->EnumAdapters(0,&adapter),"test adapter");
    ComPtr<ID3D12Device> device;Check(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)),"test device");
    ComPtr<ID3D12CommandQueue> queue;D3D12_COMMAND_QUEUE_DESC q{};Check(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)),"test queue");
    HostD3D11 bridge;bridge.Init(adapter.Get(),nullptr,device.Get(),queue.Get());
    D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=d.Height=8;d.DepthOrArraySize=d.MipLevels=1;d.SampleDesc.Count=1;d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS|(D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    auto texture=bridge.CreateTexture(d);
    auto* view=bridge.View(texture.Get());if(view!=bridge.View(texture.Get()))throw std::runtime_error("D3D11 shared view identity changed");
    ComPtr<ID3D11RenderTargetView> rtv;Check(bridge.device->CreateRenderTargetView(view,nullptr,&rtv),"test shared RTV");
    ComPtr<ID3D11Multithread> threading;Check(bridge.context.As(&threading),"test context synchronization");
    ngx_output::d3d11::InstallRuntimeModes(bridge.context.Get());
    for(BOOL protected_mode:{FALSE,TRUE,FALSE}) {
        threading->SetMultithreadProtected(protected_mode);
        ngx_output::d3d11::Begin(view,bridge.context.Get());
        threading->Enter();
        const FLOAT clear[]={0,0,0,1};bridge.context->ClearRenderTargetView(rtv.Get(),clear);
        ngx_output::CloseRecording();if(ngx_output::Completed()!=4)throw std::runtime_error("D3D11 observer missed active context clear");
        bridge.context->ClearRenderTargetView(rtv.Get(),clear);
        ngx_output::d3d11::Begin(view,bridge.context.Get());ngx_output::CloseRecording();
        bridge.context->ClearRenderTargetView(rtv.Get(),clear);
        if(ngx_output::Completed())throw std::runtime_error("D3D11 observer counted excluded capture/UI window");
        threading->Leave();
    }
    NativeUiD3D11StateTest(bridge.device.Get(),bridge.context.Get(),rtv.Get());
    ComPtr<ID3D11UnorderedAccessView> uav;Check(bridge.device->CreateUnorderedAccessView(view,nullptr,&uav),"test shared UAV");
    ComPtr<ID3D11Resource> retained=view;bridge.Retire(texture.Get());
    bridge.To11();const FLOAT color[]={1.0f,0.0f,1.0f,1.0f};bridge.context->ClearUnorderedAccessViewFloat(uav.Get(),color);bridge.To12();
    ComPtr<ID3D12CommandAllocator> allocator;ComPtr<ID3D12GraphicsCommandList> list;Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"test allocator");Check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)),"test list");
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 bytes=0;device->GetCopyableFootprints(&d,0,1,0,&footprint,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)),"test own data readback");
    auto transition=Transition(texture.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE);list->ResourceBarrier(1,&transition);
    D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=texture.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;to.pResource=readback.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
    Check(list->Close(),"test close");ID3D12CommandList* lists[]={list.Get()};queue->ExecuteCommandLists(1,lists);
    ComPtr<ID3D12Fence> fence;Check(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"test fence");auto event=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(!event)throw std::runtime_error("test event");Check(queue->Signal(fence.Get(),1),"test signal");WaitFence(fence.Get(),1,event,GetTickCount64()+10000);CloseHandle(event);
    unsigned char* data=nullptr;Check(readback->Map(0,nullptr,reinterpret_cast<void**>(&data)),"test map");
    std::cout<<"pixel="<<unsigned(data[0])<<","<<unsigned(data[1])<<","<<unsigned(data[2])<<","<<unsigned(data[3])<<"\n";
    bool valid=true;for(unsigned y=0;y<8;++y)for(unsigned x=0;x<8;++x){const auto* p=data+y*footprint.Footprint.RowPitch+x*4;valid&=p[0]==255 && p[1]==0 && p[2]==255 && p[3]==255;}readback->Unmap(0,nullptr);if(!valid)throw std::runtime_error("D3D11 GPU writes did not reach D3D12 consumer");
    std::cout<<"{\"context_table_switch\":true,\"d3d11_native_device\":true,\"shared_view_identity\":true,\"gpu_handoff_pixels\":true,\"plugin_execution\":false}\n";return 0;
}catch(const std::runtime_error& error){std::cerr<<error.what()<<'\n';return 1;}}
