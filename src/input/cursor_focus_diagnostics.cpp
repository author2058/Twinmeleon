#include "cursor_focus_diagnostics.hpp"
#include "../backends/reshade/dual_nr_hook_symbols.h"
#include "../../third_party/reshade/deps/minhook/include/MinHook.h"

namespace twinmeleon::cursor_focus_diagnostics
{
namespace
{
decltype(&SetCapture) original_capture = nullptr;
decltype(&ReleaseCapture) original_release = nullptr;
decltype(&ShowCursor) original_show = nullptr;

HWND WINAPI capture(HWND window) { return observe("SetCapture", reinterpret_cast<std::intptr_t>(window), [&] { return original_capture(window); }); }
BOOL WINAPI release() { return observe("ReleaseCapture", 0, [] { return original_release(); }); }
int WINAPI show(BOOL visible) { return observe("ShowCursor", visible, [&] { return original_show(visible); }); }
}

bool install(std::string &error)
{
    if (!enabled()) return true;
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    struct entry { const char *name; void *hook; void **original; };
    const entry entries[] = {
        {"SetCapture", reinterpret_cast<void *>(&capture), reinterpret_cast<void **>(&original_capture)},
        {"ReleaseCapture", reinterpret_cast<void *>(&release), reinterpret_cast<void **>(&original_release)},
        {"ShowCursor", reinterpret_cast<void *>(&show), reinterpret_cast<void **>(&original_show)}};
    for (const auto &item : entries)
    {
        const auto target = user32 ? reinterpret_cast<void *>(GetProcAddress(user32, item.name)) : nullptr;
        if (!target) { error = std::string("Cursor trace export missing: ") + item.name; return false; }
        auto status = MH_CreateHook(target, item.hook, item.original);
        if (status == MH_OK) status = MH_EnableHook(target);
        if (status != MH_OK) { error = std::string("Cursor trace ") + item.name + ": " + MH_StatusToString(status); return false; }
    }
    record("installed=SetCapture,ReleaseCapture,ShowCursor; SetCursor observed by shared panel cursor hook");
    return true;
}
}
