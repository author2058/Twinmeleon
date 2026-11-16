#pragma once

#include <Windows.h>
#include <cstdint>

// Private Sample/producer UI ABI; no Streamline or plugin SDK types enter FramePair.
namespace input_probe {
struct DisplayControl {
    unsigned size = sizeof(DisplayControl);
    unsigned pair = 0; // 0: NR A/B; 1: original/NR A; 2: original/NR B
    unsigned mode = 2; // private UI ABI: 0 Full B, 1 Full A, 2 Wipe; converted to display_mode at composition
    float wipe = 0.5F;
    std::uint64_t frame = 0;
    unsigned resource_generation = 0, input_sequence = 0;
    const char* a_label = nullptr;
    const char* b_label = nullptr;
};
using QueryDisplay = BOOL(WINAPI*)(DisplayControl*);
using SetDisplay = BOOL(WINAPI*)(unsigned, unsigned, float);
struct NativeUiSurfaces {
    unsigned size = sizeof(NativeUiSurfaces);
    unsigned width = 0, height = 0, sequence = 0, top_lane = 1;
    unsigned resource_generation = 0;
    std::uint64_t frame = 0;
    void* resources[2]{}; // Producer-owned cache; same device/queue as the Sample.
    unsigned open[2]{}, capture_mouse[2]{}, capture_keyboard[2]{};
    RECT menu_bounds[2]{}; // Display-only; right/top carry each lane's actual badge anchor.
    int input_lane = -1;
};
using UpdateNativeUi = BOOL(WINAPI*)(HWND);
using ExerciseNativeInput = BOOL(WINAPI*)(unsigned);
using QueryNativeUi = BOOL(WINAPI*)(NativeUiSurfaces*);
using SetNativeUiTop = BOOL(WINAPI*)(unsigned);
using SnapshotNativeUi = BOOL(WINAPI*)(void*, const char*);
using NativeUiComplete = BOOL(WINAPI*)();
}
