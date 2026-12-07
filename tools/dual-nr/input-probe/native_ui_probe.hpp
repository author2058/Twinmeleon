#pragma once
#include "../diagnostic_logging.hpp"
#include "diagnostic_image_encoding.hpp"
#include "native_ui_contract.hpp"
#include <reshade_api.hpp>
#include <reshade_events.hpp>
#include <fstream>
#include <iostream>
#include <vector>

namespace input_probe {
// Offline native-UI diagnostic, not the real-time transport or a product backend.
inline reshade::api::effect_runtime* ui_runtime = nullptr;
inline unsigned ui_draw_callbacks = 0;
inline bool ui_addon_registered = false;
inline HMODULE ui_module = nullptr;
inline bool ui_auto_open = true;
inline bool ui_menu_only = true;
inline bool ui_builtin_overlay_enabled = true;
inline void (*ui_overlay_observer)() = nullptr;
inline bool NativeOverlayRequest(reshade::api::effect_runtime*,bool open,reshade::api::input_source) {
    const bool blocked=open && !ui_builtin_overlay_enabled;
    twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_reshade_overlay_request\",\"open\":"<<(open?"true":"false")<<",\"blocked\":"<<(blocked?"true":"false")<<"}"<<std::endl;
    return blocked;
}
inline void NativeRuntime(reshade::api::effect_runtime* runtime) {
    ui_runtime = runtime;
    // This private runtime shares its window with native plugin UIs. ReShade's
    // full-window mode would swallow their exposed controls; the source game
    // is already isolated by NativeGameInput and its own settings stay intact.
    const auto set_config=Function<void(void*,reshade::api::effect_runtime*,const char*,const char*,const char*)>(ui_module,"ReShadeSetConfigValue");
    // The first-run prompt persists until the tutorial starts, but this host blocks its only entry.
    // ReShade reads the host's global tutorial progress first, then reloads it on the runtime write.
    if(!ui_builtin_overlay_enabled)set_config(nullptr,nullptr,"OVERLAY","TutorialProgress","4");
    set_config(nullptr,runtime,"INPUT","InputProcessing","1");
    if (ui_menu_only) runtime->set_effects_state(false);
    if (ui_auto_open) runtime->open_overlay(true, reshade::api::input_source::keyboard);
    std::cerr << "native_ui_runtime hwnd=" << runtime->get_hwnd() << " menu_only=" << ui_menu_only << " input_processing=1 source_config_unchanged=1" << std::endl;
}
inline void NativeOverlay(reshade::api::effect_runtime*) { ++ui_draw_callbacks; if (ui_overlay_observer) ui_overlay_observer(); }
inline bool TryAttachNativeUi(bool auto_open = true, HMODULE selected_module = nullptr, bool menu_only = true) {
    ui_auto_open = auto_open;
    ui_menu_only = menu_only;
    const auto module = selected_module ? selected_module : GetModuleHandleW(L"dxgi.dll");
    ui_module = module;
    auto register_addon = reinterpret_cast<bool(*)(void*, unsigned)>(GetProcAddress(module, "ReShadeRegisterAddon"));
    if (!register_addon) {
        return false; // This release's native UI is driven by its own Present hook.
    }
    if (!register_addon(GetModuleHandleW(nullptr), 20)) return false;
    ui_addon_registered = true;
    using Register = void(reshade::addon_event, void*);
    const auto register_event = Function<Register>(module, "ReShadeRegisterEvent");
    register_event(reshade::addon_event::init_effect_runtime, reinterpret_cast<void*>(&NativeRuntime));
    register_event(reshade::addon_event::reshade_overlay, reinterpret_cast<void*>(&NativeOverlay));
    register_event(reshade::addon_event::reshade_open_overlay, reinterpret_cast<void*>(&NativeOverlayRequest));
    return true;
}
inline void AttachNativeUi(bool auto_open = true, HMODULE selected_module = nullptr, bool menu_only = true) {
    if(!TryAttachNativeUi(auto_open,selected_module,menu_only) && GetProcAddress(ui_module,"ReShadeRegisterAddon"))
        throw std::runtime_error("Selected ReShade runtime rejected this host's add-on registration (requested API 20)");
}
inline void DetachNativeUi() {
    if (!ui_addon_registered) return;
    const auto module = ui_module;
    using Unregister = void(reshade::addon_event, void*);
    const auto unregister_event = Function<Unregister>(module, "ReShadeUnregisterEvent");
    unregister_event(reshade::addon_event::init_effect_runtime, reinterpret_cast<void*>(&NativeRuntime));
    unregister_event(reshade::addon_event::reshade_overlay, reinterpret_cast<void*>(&NativeOverlay));
    unregister_event(reshade::addon_event::reshade_open_overlay, reinterpret_cast<void*>(&NativeOverlayRequest));
    Function<void(void*)>(module, "ReShadeUnregisterAddon")(GetModuleHandleW(nullptr));
    ui_addon_registered = false; ui_runtime = nullptr; ui_module = nullptr;
}
inline void ProbeNativeUi(ID3D12Device* device, ID3D12CommandQueue* queue, IDXGISwapChain1* swapchain, DWORD(*remaining)()) {
    ComPtr<IDXGISwapChain3> chain;
    Check(swapchain->QueryInterface(IID_PPV_ARGS(&chain)), "native UI swapchain3");
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12DescriptorHeap> rtv;
    ComPtr<ID3D12Fence> fence;
    Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "native UI allocator");
    Check(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)), "native UI list");
    Check(list->Close(), "native UI initial list Close");
    Check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "native UI fence");
    D3D12_DESCRIPTOR_HEAP_DESC heap{}; heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; heap.NumDescriptors = 1;
    Check(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&rtv)), "native UI RTV heap");
    const HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!event) throw std::runtime_error("native UI completion event Create failed");
    auto wait = [&](UINT64 value) {
        Check(queue->Signal(fence.Get(), value), "native UI Signal");
        Check(fence->SetEventOnCompletion(value, event), "native UI completion notification");
        const auto result = WaitForSingleObject(event, remaining());
        if (result != WAIT_OBJECT_0) throw std::runtime_error("native UI completion wait=" + std::to_string(result));
        Check(device->GetDeviceRemovedReason(), "native UI device status");
    };
    ComPtr<ID3D12Resource> last_buffer;
    for (unsigned frame = 1; frame <= 4; ++frame) {
        if (!ui_addon_registered && frame <= 2) {
            // Diagnostic input to this helper's own subclass, never OS input injection.
            // Matches the future forwarded game key down/release message boundary.
            HWND window = nullptr;
            Check(chain->GetHwnd(&window), "native UI own HWND");
            const auto procedure = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC));
            if (!procedure) throw std::runtime_error("native UI helper input procedure missing");
            CallWindowProcW(procedure, window, frame == 1 ? WM_KEYDOWN : WM_KEYUP,
                VK_INSERT, frame == 1 ? 1 : static_cast<LPARAM>(0xc0000001));
        }
        Check(chain->GetBuffer(chain->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&last_buffer)), "native UI backbuffer");
        Check(allocator->Reset(), "native UI allocator Reset");
        Check(list->Reset(allocator.Get(), nullptr), "native UI list Reset");
        auto barrier = Transition(last_buffer.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        list->ResourceBarrier(1, &barrier);
        device->CreateRenderTargetView(last_buffer.Get(), nullptr, rtv->GetCPUDescriptorHandleForHeapStart());
        const float transparent[4]{};
        list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(), transparent, 0, nullptr);
        barrier = Transition(last_buffer.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
        list->ResourceBarrier(1, &barrier);
        Check(list->Close(), "native UI clear Close");
        ID3D12CommandList* submitted[] = {list.Get()}; queue->ExecuteCommandLists(1, submitted);
        Check(chain->Present(0, 0), "native UI Present");
        wait(frame);
        if(twmn_diagnostics::Detailed()) twmn_diagnostics::Record(std::cerr) << "native_ui_present frame=" << frame << " overlay_callbacks=" << ui_draw_callbacks << std::endl;
    }
    // One paused diagnostic snapshot after rendering; no CPU readback in the live UI path.
    const auto desc = last_buffer->GetDesc();
    if (desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM) throw std::runtime_error("native UI snapshot format mismatch");
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT64 bytes = 0;
    device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    D3D12_HEAP_PROPERTIES read_heap{}; read_heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC read_desc{}; read_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    read_desc.Width = bytes; read_desc.Height = 1; read_desc.DepthOrArraySize = read_desc.MipLevels = 1;
    read_desc.SampleDesc.Count = 1; read_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;
    Check(device->CreateCommittedResource(&read_heap, D3D12_HEAP_FLAG_NONE, &read_desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)), "native UI diagnostic readback");
    Check(allocator->Reset(), "native UI snapshot allocator Reset");
    Check(list->Reset(allocator.Get(), nullptr), "native UI snapshot list Reset");
    auto barrier = Transition(last_buffer.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION dst{}; dst.pResource = readback.Get(); dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint = footprint;
    D3D12_TEXTURE_COPY_LOCATION src{}; src.pResource = last_buffer.Get(); src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    barrier = Transition(last_buffer.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
    list->ResourceBarrier(1, &barrier); Check(list->Close(), "native UI snapshot Close");
    ID3D12CommandList* submitted[] = {list.Get()}; queue->ExecuteCommandLists(1, submitted); wait(5);
    unsigned char* pixels = nullptr; D3D12_RANGE range{0, static_cast<SIZE_T>(bytes)};
    Check(readback->Map(0, &range, reinterpret_cast<void**>(&pixels)), "native UI snapshot Map");
    const auto width = static_cast<unsigned>(desc.Width), height = desc.Height;
    std::vector<unsigned char> image(static_cast<size_t>(width) * height * 4);
    unsigned colored = 0, nonzero_alpha = 0;
    for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x) {
        const auto p = pixels + footprint.Offset + y * footprint.Footprint.RowPitch + x * 4;
        const auto offset = (static_cast<size_t>(y) * width + x) * 4;
        image[offset] = p[2]; image[offset+1] = p[1]; image[offset+2] = p[0]; image[offset+3] = p[3];
        colored += (p[0] || p[1] || p[2]); nonzero_alpha += p[3] != 0;
    }
    D3D12_RANGE written{}; readback->Unmap(0, &written); CloseHandle(event);
    EncodeDiagnosticImage("native-ui-probe.png", width, height, image.data());
    std::cout << "{\"nativeUiProbe\":true,\"nativeOverlayCallbacks\":" << ui_draw_callbacks << ",\"coloredPixels\":" << colored << ",\"alphaPixels\":" << nonzero_alpha
        << ",\"uiWidth\":" << width << ",\"uiHeight\":" << height << ",\"diagnosticSnapshotOnly\":true,\"cpuFramebufferReadbackLivePath\":false}" << std::endl;
    if (ui_addon_registered && (!ui_runtime || !ui_draw_callbacks || !colored)) throw std::runtime_error("ReShade native overlay was not rendered");
    if (!ui_addon_registered && !colored) throw std::runtime_error("OptiScaler native menu not rendered after helper Insert messages");
}
}
