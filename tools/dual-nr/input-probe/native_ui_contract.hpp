#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <array>
#include <span>
#include <optional>
#include <string>
#include <stdexcept>
#include <cstdio>
namespace input_probe {
using Microsoft::WRL::ComPtr;
inline constexpr LONG ui_failed=-1;
inline constexpr UINT native_ui_manual_mouse_event=1u<<31; // Envelope-only; original Win32 message stays intact.
enum : LONG { output_waiting = 0, output_ready = 1, output_reading = 2, output_verified = 3, output_failed = -1 };
struct NativeUiHitResult {
    unsigned pixels=0;   // Exact visible alpha at the pointer, one bit per lane.
    unsigned interior=0; // Positive support from its immediate 5x5 neighborhood.
};
static_assert(sizeof(NativeUiHitResult)==8);
struct OutputStats {
    unsigned pixels = 0, nonzero_rgb = 0, nonfinite_rgb = 0, hash_xor = 0, hash_sum = 0;
    unsigned varied_rgb = 0;
};
struct OutputSlot {
    volatile LONG output_phase = output_waiting;
    unsigned consumer_pid = 0;
    unsigned output_sequence = 0;
    unsigned resource_generation = 0;
    unsigned output_frame = 0;
    unsigned output_viewport = 0;
    D3D12_RESOURCE_DESC output_desc{};
    D3D12_RESOURCE_DESC ui_desc{}; // Optional native UI, independent UI ready/consumed events.
    UINT64 ui_hwnd = 0;
    volatile LONG ui_requested = 0, ui_ready = 0, ui_consumed = 0;
    UINT64 ui_publication_fence_value = 0; // Metadata ready is distinct from GPU copy completion.
    volatile LONG ui_open = 0, ui_mouse = 0, ui_keyboard = 0, ui_interactive = 0, ui_epoch = 0;
    volatile LONG ui_keyboard_interactive = 0;
    volatile LONG ui_manual_mouse = 0; // Explicit source-side selection; independent of panel discovery.
    unsigned ui_alpha_samples = 0; // Nonzero coarse samples, not full-resolution pixel count.
    unsigned ui_cursor_covered = 0; // Actual pointer alpha, independent of panel discovery.
    unsigned ui_menu_candidates = 0; // Refined corner candidates, not connected-component count.
    RECT ui_sample_bounds{}; // Bounds of sampled alpha, diagnostic only.
    RECT ui_menu_bounds{}; // Discovery/diagnostic union, never an input clipping region.
    POINT ui_badge_anchor{}; // Topmost locally refined corner, independent of validation bounds.
    OutputStats output_stats{};
    volatile LONG acknowledged_sequence = 0;
    char error[512]{}; // Concrete host failure, published before session-failed notification.
};

// A view of existing transport fields. No SDK types or duplicate UI state.
struct NativeUiInput {
    volatile LONG& ui_foreground;
    POINT& ui_pointer;
    const unsigned& input_sequence;
    const unsigned& target_frames;
    volatile LONG& phase;
    struct Size { const unsigned& outputWidth; const unsigned& outputHeight; } options;
    std::span<OutputSlot,2> outputs;
    template<class Source> explicit NativeUiInput(Source& source):ui_foreground(source.ui_foreground),ui_pointer(source.ui_pointer),input_sequence(source.input_sequence),target_frames(source.target_frames),phase(source.phase),options{source.options.outputWidth,source.options.outputHeight},outputs(source.outputs) {}
};

inline std::wstring Name(unsigned pid, const wchar_t* suffix) {
    return L"Local\\TwinmeleonDualNrInput-" + std::to_wstring(pid) + L"-" + suffix;
}
inline std::wstring OutputName(unsigned producer, unsigned consumer, const wchar_t* suffix) {
    return Name(producer, (L"host-" + std::to_wstring(consumer) + L"-" + suffix).c_str());
}
inline std::wstring ResourceName(unsigned producer, unsigned generation, const wchar_t* suffix) {
    return Name(producer, (L"generation-" + std::to_wstring(generation) + L"-" + suffix).c_str());
}
inline std::wstring OutputResourceName(unsigned producer, unsigned consumer, unsigned generation, const wchar_t* suffix) {
    return OutputName(producer, consumer, (L"generation-" + std::to_wstring(generation) + L"-" + suffix).c_str());
}
inline bool SameShape(const D3D12_RESOURCE_DESC& a, const D3D12_RESOURCE_DESC& b) {
    return a.Dimension == b.Dimension && a.Width == b.Width && a.Height == b.Height &&
        a.DepthOrArraySize == b.DepthOrArraySize && a.MipLevels == b.MipLevels && a.Format == b.Format &&
        a.SampleDesc.Count == b.SampleDesc.Count && a.SampleDesc.Quality == b.SampleDesc.Quality && a.Layout == b.Layout;
}
inline std::wstring LaneName(unsigned producer, unsigned lane, const wchar_t* suffix) {
    return Name(producer, (L"lane-" + std::to_wstring(lane) + L"-" + suffix).c_str());
}
inline void Check(HRESULT hr, const char* operation) {
    if (FAILED(hr)) {
        char message[256];
        sprintf_s(message, "%s HRESULT=0x%08X", operation, static_cast<unsigned>(hr));
        throw std::runtime_error(message);
    }
}
inline D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* resource,
    D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER result{};
    result.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    result.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    return result;
}
template<class F> F* Function(HMODULE module, const char* name) {
    auto result = reinterpret_cast<F*>(GetProcAddress(module, name));
    if (!result) throw std::runtime_error(std::string("Missing export: ") + name);
    return result;
}
}
