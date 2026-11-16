#pragma once
#include "native_ui_contract.hpp"
#include "diagnostic_image_encoding.hpp"
#include <fstream>
#include <vector>
#include <cstring>
#include <d3d11.h>

namespace input_probe {
inline std::vector<unsigned char> SnapshotPixels(unsigned width,unsigned height,const unsigned char* pixels,size_t row_pitch,bool bgra,bool packed10) {
    std::vector<unsigned char> image(static_cast<size_t>(width)*height*4);
    for(unsigned y=0;y<height;++y)for(unsigned x=0;x<width;++x) {
        const auto* p=pixels+y*row_pitch+x*4; const auto offset=(static_cast<size_t>(y)*width+x)*4;
        if(packed10) {
            uint32_t value; std::memcpy(&value,p,4);
            const auto quantize=[](uint32_t channel){return static_cast<unsigned char>((channel*255+511)/1023);};
            image[offset]=quantize((value>>20)&1023); image[offset+1]=quantize((value>>10)&1023); image[offset+2]=quantize(value&1023); image[offset+3]=static_cast<unsigned char>((value>>30)*85);
        } else { image[offset]=p[bgra?0:2]; image[offset+1]=p[1]; image[offset+2]=p[bgra?2:0]; image[offset+3]=p[3]; }
    }
    return image;
}
inline std::string SnapshotSurface11(ID3D11Device* device,ID3D11DeviceContext* context,ID3D11Texture2D* surface,const char* path) {
    D3D11_TEXTURE2D_DESC desc{}; surface->GetDesc(&desc);
    const bool bgra=desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM || desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    const bool packed10=desc.Format==DXGI_FORMAT_R10G10B10A2_UNORM;
    if(!bgra && !packed10 && desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM && desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)throw std::runtime_error("Offline DX11 screenshot requires RGBA8/BGRA8/RGB10A2 surface");
    if(desc.MipLevels!=1 || desc.ArraySize!=1 || desc.SampleDesc.Count!=1)throw std::runtime_error("Offline DX11 screenshot requires a single non-MSAA surface");
    desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=desc.MiscFlags=0; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging; Check(device->CreateTexture2D(&desc,nullptr,&staging),"Offline DX11 screenshot staging texture");
    context->CopyResource(staging.Get(),surface); D3D11_MAPPED_SUBRESOURCE mapped{};
    // Blocking Map is restricted to this explicit finite diagnostic capture.
    Check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"Offline DX11 screenshot GPU readback");
    auto image=SnapshotPixels(desc.Width,desc.Height,static_cast<const unsigned char*>(mapped.pData),mapped.RowPitch,bgra,packed10); context->Unmap(staging.Get(),0);
    return EncodeDiagnosticImage(path,desc.Width,desc.Height,image.data());
}
// Explicit paused finite-run diagnostic only; never part of real-time UI transport.
inline std::string SnapshotSurface(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Resource* surface,
    D3D12_RESOURCE_STATES state, const char* path, DWORD(*remaining)()) {
    const auto desc = surface->GetDesc();
    const bool bgra = desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM || desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || desc.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS;
    const bool packed10 = desc.Format == DXGI_FORMAT_R10G10B10A2_UNORM;
    if (!bgra && !packed10 && desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM && desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && desc.Format != DXGI_FORMAT_R8G8B8A8_TYPELESS)
        throw std::runtime_error("Offline UI screenshot requires RGBA8/BGRA8/RGB10A2 surface");
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT64 bytes = 0;
    device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC read_desc{}; read_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    read_desc.Width = bytes; read_desc.Height = 1; read_desc.DepthOrArraySize = read_desc.MipLevels = 1;
    read_desc.SampleDesc.Count = 1; read_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback; ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list; ComPtr<ID3D12Fence> fence;
    Check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &read_desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)), "Offline UI screenshot buffer");
    Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "Offline UI screenshot allocator");
    Check(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)), "Offline UI screenshot list");
    auto barrier = Transition(surface, state, D3D12_RESOURCE_STATE_COPY_SOURCE); list->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION src{}; src.pResource = surface; src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION dst{}; dst.pResource = readback.Get(); dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint = footprint;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    barrier = Transition(surface, D3D12_RESOURCE_STATE_COPY_SOURCE, state); list->ResourceBarrier(1, &barrier);
    Check(list->Close(), "Offline UI screenshot Close"); ID3D12CommandList* lists[] = {list.Get()}; queue->ExecuteCommandLists(1, lists);
    Check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "Offline UI screenshot fence");
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr); if (!event) throw std::runtime_error("Offline UI screenshot event failed");
    Check(queue->Signal(fence.Get(), 1), "Offline UI screenshot Signal"); Check(fence->SetEventOnCompletion(1, event), "Offline UI screenshot notification");
    const auto wait = WaitForSingleObject(event, remaining()); CloseHandle(event);
    if (wait != WAIT_OBJECT_0) throw std::runtime_error("Offline UI screenshot wait=" + std::to_string(wait));
    Check(device->GetDeviceRemovedReason(), "Offline UI screenshot GPU status");
    unsigned char* pixels = nullptr; D3D12_RANGE range{0, static_cast<SIZE_T>(bytes)};
    Check(readback->Map(0, &range, reinterpret_cast<void**>(&pixels)), "Offline UI screenshot Map");
    const auto width = static_cast<unsigned>(desc.Width), height = desc.Height;
    auto image=SnapshotPixels(width,height,pixels+footprint.Offset,footprint.Footprint.RowPitch,bgra,packed10);
    D3D12_RANGE written{}; readback->Unmap(0, &written);
    return EncodeDiagnosticImage(path, width, height, image.data());
}
}
