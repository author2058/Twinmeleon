#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <sl.h>
#include <sl_dlss.h>
#include <array>
#include "native_ui_contract.hpp"
#include <cstdio>
#include <stdexcept>
#include <string>

namespace input_probe {
using Microsoft::WRL::ComPtr;
inline DWORD DiagnosticBudgetMs() {
    wchar_t value[32]{};
    const auto length = GetEnvironmentVariableW(L"TWINMELEON_DUAL_NR_BUDGET_MS", value, 32);
    if (!length) return 60000;
    if (length >= 32) throw std::runtime_error("Diagnostic budget value too long");
    const auto budget = std::stoull(value);
    if (!budget || budget >= INFINITE) throw std::runtime_error("Diagnostic budget must fit a finite DWORD wait");
    return static_cast<DWORD>(budget);
}
constexpr unsigned protocol = 16;
constexpr std::array<sl::BufferType, 3> types{
    sl::kBufferTypeScalingInputColor, sl::kBufferTypeDepth, sl::kBufferTypeMotionVectors};
enum : LONG { initializing = 0, recorded = 1, submitted = 2, failed = -1 };
// Private x64 diagnostic contract, pinned to Streamline 2.14.1. Not a product ABI.
// SDK pointer chains are rejected, never transferred to another address space.
struct SharedInput {
    unsigned version = protocol;
    unsigned bytes = sizeof(SharedInput);
    volatile LONG phase = initializing;
    unsigned producer_pid = 0;
    unsigned frame = 0;
    unsigned viewport = 0;
    unsigned input_sequence = 0;
    unsigned resource_generation = 0;
    unsigned target_frames = 1;
    unsigned native_ui = 0;
    volatile LONG ui_foreground = 0;
    POINT ui_pointer{}; // Common surface coordinates for passive GPU coverage observation in both lanes.
    LUID adapter{};
    sl::Constants constants;
    sl::DLSSOptions options;
    D3D12_RESOURCE_DESC desc[3]{};
    sl::Extent extent[3]{};
    unsigned original_state[3]{};
    OutputSlot outputs[2];
    char error[512]{};
};

inline void CheckSL(sl::Result result, const char* operation) {
    if (result != sl::Result::eOk) {
        throw std::runtime_error(std::string(operation) + " SL result=" + std::to_string(static_cast<unsigned>(result)));
    }
}

}
