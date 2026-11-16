#include "windows_panel_cursor.hpp"
#include "panel_cursor_gate.hpp"
#include "cursor_focus_diagnostics.hpp"
#include "../diagnostics/logging.hpp"
#include "../backends/reshade/dual_nr_hook_symbols.h"
#include "../../third_party/reshade/deps/minhook/include/MinHook.h"
#include <mutex>

namespace twinmeleon
{
namespace
{
using set_cursor_position = BOOL (WINAPI *)(int, int);
set_cursor_position original_set_cursor = nullptr;
decltype(&SetCursor) original_set_image=nullptr;

panel_cursor_gate &gate()
{
    // The source module pins this DLL and its hooks for process lifetime.
    // Owners can retire during other static destructors, so retain this small
    // registry until process exit rather than depend on TU destruction order.
    static auto *value = new panel_cursor_gate;
    return *value;
}

BOOL WINAPI set_cursor(int x, int y)
{
    static std::atomic_flag reported = ATOMIC_FLAG_INIT;
    bool forwarded = false;
    const BOOL result = gate().relocate(GetForegroundWindow(),
        [](HWND parent, HWND child) { return IsChild(parent, child) != FALSE; },
        [&] { forwarded = true; return original_set_cursor(x, y); });
    if (!forwarded && !reported.test_and_set(std::memory_order_relaxed))
        logging::Write(logging::Level::info,
            "Panel cursor control suppressed the first game SetCursorPos request, target=" +
            std::to_string(x) + "," + std::to_string(y));
    return result;
}
HCURSOR WINAPI set_image(HCURSOR requested) {
    const auto selected=gate().has_image_request()?gate().image(GetForegroundWindow(),requested,
        [](HWND parent,HWND child){return IsChild(parent,child)!=FALSE;}):requested;
    static std::atomic_flag reported=ATOMIC_FLAG_INIT;
    if(selected!=requested && !reported.test_and_set(std::memory_order_relaxed)) {
        std::ostringstream message;message<<"Panel link cursor prevented a competing SetCursor, requested="<<reinterpret_cast<std::uintptr_t>(requested)<<" selected="<<reinterpret_cast<std::uintptr_t>(selected)<<" stack=";
        cursor_focus_diagnostics::stack(message);logging::Write(logging::Level::info,message.str());
    }
    return cursor_focus_diagnostics::observe("SetCursor",reinterpret_cast<std::intptr_t>(requested),[&]{return original_set_image(selected);});
}
}

bool initialize_panel_cursor_control(std::string &error)
{
    static std::once_flag once;
    static std::string installation_error;
    std::call_once(once, [] {
        const auto fail = [](const char *operation, MH_STATUS status) {
            installation_error = std::string(operation) + ": " + MH_StatusToString(status);
        };
        auto status = MH_Initialize();
        if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED)
        {
            fail("Panel cursor hook initialization", status);
            return;
        }
        const HMODULE user32 = GetModuleHandleW(L"user32.dll");
        void *target = user32 ? reinterpret_cast<void *>(GetProcAddress(user32, "SetCursorPos")) : nullptr;
        if (!target)
        {
            installation_error = "Panel cursor SetCursorPos export missing, Win32 error=" + std::to_string(GetLastError());
            return;
        }
        status = MH_CreateHook(target, reinterpret_cast<void *>(&set_cursor), reinterpret_cast<void **>(&original_set_cursor));
        if (status != MH_OK)
        {
            fail("Panel cursor hook creation", status);
            return;
        }
        status = MH_EnableHook(target);
        if (status != MH_OK)
        {
            fail("Panel cursor hook activation", status);
            const auto removed = MH_RemoveHook(target);
            if (removed != MH_OK) installation_error += std::string("; cleanup: ") + MH_StatusToString(removed);
            return;
        }
        void* image_target=reinterpret_cast<void*>(GetProcAddress(user32,"SetCursor"));
        if(!image_target){installation_error="Panel cursor SetCursor export missing, Win32 error="+std::to_string(GetLastError());return;}
        status=MH_CreateHook(image_target,reinterpret_cast<void*>(&set_image),reinterpret_cast<void**>(&original_set_image));
        if(status!=MH_OK){fail("Panel cursor image hook creation",status);return;}
        status=MH_EnableHook(image_target);
        if(status!=MH_OK){fail("Panel cursor image hook activation",status);const auto removed=MH_RemoveHook(image_target);if(removed!=MH_OK)installation_error+=std::string("; cleanup: ")+MH_StatusToString(removed);return;}
        logging::Write(logging::Level::info, "Panel cursor control installed: SetCursorPos and SetCursor; message passthrough remains independent");
        cursor_focus_diagnostics::install(installation_error);
    });
    error = installation_error;
    return error.empty();
}

panel_cursor_ownership::~panel_cursor_ownership()
{
    reset();
}

void panel_cursor_ownership::update(HWND window, bool visible)
{
    const HWND next = visible ? window : nullptr;
    if (next == window_) return;
    gate().publish(this, next);
    window_ = next;image_=nullptr;
    logging::Write(logging::Level::info,
        "Panel cursor ownership: visible=" + std::to_string(next != nullptr) +
        " suppressed_warps=" + std::to_string(gate().suppressed()));
}
void panel_cursor_ownership::request_image(HCURSOR image) {
    if(!window_)image=nullptr;
    if(image_==image)return;
    gate().publish_image(this,image);image_=image;
}

void panel_cursor_ownership::reset()
{
    update(nullptr, false);
}
}
