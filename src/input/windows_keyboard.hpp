#pragma once
#include <Windows.h>
#include <array>
#include <cstring>
#include "keyboard_sampling.hpp"
#include "window_input_scope.hpp"

namespace twinmeleon
{
using asynchronous_key_query = SHORT (WINAPI *)(int);
inline asynchronous_key_query unblocked_key_query() noexcept
{
    // USER32 GetAsyncKeyState is intercepted by ReShade's game-input blocker.
    // Resolve the OS entry by name: no syscall numbers or code patching.
    // This is a non-public Windows 10+ contract; absence must remain visible.
    static const auto query = []() -> asynchronous_key_query {
        // Keep one process-lifetime reference: the cached function stays valid.
        const HMODULE module = LoadLibraryExW(L"win32u.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        const FARPROC address = module != nullptr
            ? GetProcAddress(module, "NtUserGetAsyncKeyState") : nullptr;
        asynchronous_key_query result = nullptr;
        static_assert(sizeof(result) == sizeof(address));
        std::memcpy(&result, &address, sizeof(result));
        return result;
    }();
    return query;
}
inline bool keyboard_window_focused(HWND window) noexcept
{
    const HWND foreground = GetForegroundWindow();
    return same_input_window_tree(window,foreground);
}
inline std::array<bool, 256> sample_keyboard(bool focused) noexcept
{
    std::array<bool, 256> keys = {};
    const auto query = unblocked_key_query();
    if (focused && query != nullptr)
        for (unsigned int key = 0; key < keys.size(); ++key)
            keys[key] = (query(static_cast<int>(key)) & 0x8000) != 0;
    return keys;
}
inline std::array<bool, 256> sample_keyboard(bool focused, const keyboard_selection &selection) noexcept
{
    const auto query = unblocked_key_query();
    return sample_selected_keyboard(focused && query != nullptr, selection,
        [query](unsigned int key) { return (query(static_cast<int>(key)) & 0x8000) != 0; });
}
} // namespace twinmeleon
