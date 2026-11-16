#pragma once
#include "native_ui_probe.hpp"
#include <imgui.h>
#include <reshade_overlay.hpp>
#include <windowsx.h>
#include <vector>
#include "../../../src/input/software_cursor_visibility.hpp"

namespace input_probe {
// Private Win32 envelopes preserve the epoch and the original 32-bit message payload.
constexpr UINT native_input_message = WM_APP + 0x481;
constexpr UINT native_local_message = WM_APP + 0x482;
inline HHOOK native_queue_hook = nullptr;
inline LRESULT CALLBACK NativeQueueMessage(int code, WPARAM removed, LPARAM data) {
    if (code >= 0 && removed == PM_REMOVE) {
        auto* message = reinterpret_cast<MSG*>(data);
        if (message->message == native_local_message) {
            const auto original = static_cast<UINT>(message->lParam);
            message->lParam = static_cast<LPARAM>(static_cast<UINT64>(message->lParam) >> 32);
            message->message = original;
        }
    }
    return CallNextHookEx(native_queue_hook, code, removed, data);
}
inline std::optional<NativeUiInput> host_input_view;
inline NativeUiInput* input_source = nullptr;
inline OutputSlot* input_slot = nullptr;
inline HWND input_window = nullptr, virtual_capture = nullptr;
inline volatile LONG input_keys[256]{};
inline POINT input_cursor{};
inline RECT virtual_clip{};
inline unsigned input_epoch = 0;
inline ImGuiIO* reshade_ui_io = nullptr;
inline std::optional<unsigned> mouse_activation_frame;
inline bool manual_mouse_input=false;
inline std::optional<unsigned> manual_mouse_release_frame;
inline bool process_input_installed = false;
inline twinmeleon::software_cursor_control native_ui_cursor;
inline bool UiInteractive() {
    return input_source && input_source->ui_foreground && input_slot->ui_interactive;
}
inline bool UiMouseInteractive() {
    if(!input_source || !input_source->ui_foreground)return false;
    if(manual_mouse_input)return true;
    const bool manual=input_source->outputs[0].ui_manual_mouse || input_source->outputs[1].ui_manual_mouse;
    return manual?input_slot->ui_manual_mouse!=0:UiInteractive();
}
inline bool UiMouseEligible() {return input_slot->ui_open || input_slot->ui_manual_mouse || manual_mouse_input;}
inline bool UiKeyboardInteractive() {
    return input_source && input_source->ui_foreground && input_slot->ui_keyboard_interactive;
}
// Rendering follows the source game's foreground state. Panel input ownership
// is narrower and remains governed by UiInteractive and the routed key events.
inline HWND WINAPI UiForeground() { return input_source && input_source->ui_foreground ? input_window : nullptr; }
inline SHORT WINAPI UiAsyncKey(int key) {
    return input_source && input_source->ui_foreground && key >= 0 && key < 256 && InterlockedCompareExchange(&input_keys[key], 0, 0) ? static_cast<SHORT>(0x8000) : 0;
}
inline SHORT WINAPI UiKey(int key) { return UiAsyncKey(key); }
inline BOOL WINAPI UiKeyboard(PBYTE state) {
    if (!state) return FALSE;
    for (int key = 0; key < 256; ++key) state[key] = UiAsyncKey(key) ? 0x80 : 0;
    return TRUE;
}
inline BOOL WINAPI UiCursor(LPPOINT point) { if (!point) return FALSE; *point = input_cursor; return TRUE; }
inline BOOL WINAPI UiSetCursor(int x, int y) { input_cursor = {x,y}; return TRUE; }
inline BOOL WINAPI UiScreenToClient(HWND window, LPPOINT point) {
    if (window != input_window) return ScreenToClient(window, point);
    if (!point) return FALSE;
    *point = input_cursor; return TRUE;
}
inline BOOL WINAPI UiClientToScreen(HWND window, LPPOINT point) {
    return window == input_window ? point != nullptr : ClientToScreen(window, point);
}
inline HWND WINAPI UiSetCapture(HWND window) { const auto old = virtual_capture; virtual_capture = window; return old; }
inline HWND WINAPI UiGetCapture() { return virtual_capture; }
inline BOOL WINAPI UiReleaseCapture() { virtual_capture = nullptr; return TRUE; }
inline BOOL WINAPI UiClipCursor(const RECT* rectangle) {
    virtual_clip = rectangle ? *rectangle : RECT{0,0,static_cast<LONG>(input_source->options.outputWidth),static_cast<LONG>(input_source->options.outputHeight)};
    return TRUE;
}
inline BOOL WINAPI UiGetClipCursor(RECT* rectangle) { if (!rectangle) return FALSE; *rectangle = virtual_clip; return TRUE; }
inline BOOL WINAPI UiTranslate(const MSG* message) {
    // Characters already came from the game's keyboard layout / IME, once.
    return message && message->hwnd == input_window ? FALSE : TranslateMessage(message);
}
inline void ObserveReShadeUi() {
    reshade_ui_io = &ImGui::GetIO();
    reshade_ui_io->MouseDrawCursor = native_ui_cursor.resolve(
        reshade_ui_io->MouseDrawCursor, UiMouseInteractive(), twinmeleon::query_system_cursor_visibility,
        [](DWORD error) { twinmeleon::logging::Write(twinmeleon::logging::Level::warn,
            "Host system cursor visibility query failed, Win32 error=" + std::to_string(error)); });
    if(twmn_diagnostics::Detailed()) twmn_diagnostics::Record(std::cerr) << "native_ui_reshade_input flags=" << reshade_ui_io->ConfigFlags << " io_down=" << reshade_ui_io->MouseDown[0]
                  << " clicked=" << ImGui::IsMouseClicked(0) << " released=" << ImGui::IsMouseReleased(0)
                  << " runtime_down=" << ui_runtime->is_mouse_button_down(0) << " x=" << reshade_ui_io->MousePos.x << " y=" << reshade_ui_io->MousePos.y << std::endl;
}

template<class Source> inline void AttachHostInput(Source& source, unsigned lane, HWND window, HMODULE selected_module = nullptr) {
    host_input_view.emplace(source); input_source = &*host_input_view; input_slot = &source.outputs[lane]; input_window = window;
    UiClipCursor(nullptr);
    RECT client{};
    if (!GetClientRect(window,&client)) throw std::runtime_error("Native host client readback failed");
    std::cerr << "native_host_coordinates dpi=" << GetDpiForWindow(window) << " awareness=" << GetAwarenessFromDpiAwarenessContext(GetThreadDpiAwarenessContext())
              << " client=" << client.right << "x" << client.bottom << " surface=" << source.options.outputWidth << "x" << source.options.outputHeight << std::endl;
    input_slot->ui_hwnd = reinterpret_cast<UINT64>(window);
    ui_overlay_observer = &ObserveReShadeUi;
    const auto module = selected_module ? selected_module : GetModuleHandleW(L"dxgi.dll");
    if (GetProcAddress(module, "ReShadeRegisterAddon")) {
        auto table = Function<const imgui_function_table*(unsigned)>(module, "ReShadeGetImGuiFunctionTable")(19250);
        if (!table) throw std::runtime_error("ReShade UI input requires ImGui 19250 SDK ABI");
        imgui_function_table_instance() = table;
    }
    if(!process_input_installed)throw std::runtime_error("Host input entry hooks must be installed before attaching input");
    // ReShade blocks PostMessage(WM_MOUSEMOVE) while its menu owns the mouse.
    // The private carrier is converted inside the real PeekMessage call, before
    // ReShade's normal input handler inspects the retrieved message.
    native_queue_hook = SetWindowsHookExW(WH_GETMESSAGE, &NativeQueueMessage, nullptr, GetCurrentThreadId());
    if (!native_queue_hook) throw std::runtime_error("Native private queue hook failed");
}
inline void SendNativeMessage(UINT message, WPARAM wparam, LPARAM lparam) {
    const auto packed = static_cast<LPARAM>((static_cast<UINT64>(static_cast<unsigned>(lparam)) << 32) | message);
    if (!PostMessageW(input_window, native_local_message, wparam, packed)) throw std::runtime_error("Native UI local message enqueue failed");
    MSG delivered{};
    if (!PeekMessageW(&delivered, input_window, native_local_message, native_local_message, PM_REMOVE)) throw std::runtime_error("Native UI local message was not retrieved");
    DispatchMessageW(&delivered); // ReShade's PeekMessage hook sees the original message before dispatch.
}
inline void PumpHostInput() {
    const auto epoch = static_cast<unsigned>(InterlockedCompareExchange(&input_slot->ui_epoch, 0, 0));
    const bool epoch_changed=epoch!=input_epoch;
    if (epoch != input_epoch || !input_source->ui_foreground) {
        // OptiInput clears its transient states on focus loss; ReShade needs key releases.
        SendNativeMessage(WM_KILLFOCUS, 0, 0);
        for (unsigned key = 0; key < 256; ++key) if (InterlockedExchange(&input_keys[key], 0)) {
            if (key >= 8) SendNativeMessage(WM_KEYUP, key, static_cast<LPARAM>(0xc0000001));
        }
        SendNativeMessage(WM_LBUTTONUP, 0, 0); SendNativeMessage(WM_RBUTTONUP, 0, 0);
        SendNativeMessage(WM_MBUTTONUP, 0, 0); virtual_capture = nullptr;
        manual_mouse_input=false;manual_mouse_release_frame.reset();
        input_epoch = epoch;
        if(twmn_diagnostics::Detailed() || epoch_changed) twmn_diagnostics::Record(std::cerr,!epoch_changed) << "native_ui_input_release epoch=" << epoch << std::endl;
    }
    if(manual_mouse_release_frame && *manual_mouse_release_frame!=ui_draw_callbacks) {
        manual_mouse_input=false;manual_mouse_release_frame.reset();
    }
    if (reshade_ui_io) {
        const bool interactive=UiMouseInteractive();
        if (!interactive || !UiMouseEligible() || (mouse_activation_frame && *mouse_activation_frame!=ui_draw_callbacks)) mouse_activation_frame.reset();
        if (interactive && UiMouseEligible() && (epoch_changed || (reshade_ui_io->ConfigFlags & ImGuiConfigFlags_NoMouse))) {
            // A newly activated UI must consume its pointer before a button
            // edge. Overlap-aware controls otherwise discard the first click.
            // Keep the original edge queued until that actual GUI frame ends.
            mouse_activation_frame=ui_draw_callbacks;
            if(twinmeleon::logging::Enabled(twinmeleon::logging::Level::debug))twmn_diagnostics::Record(std::cerr,false,twinmeleon::logging::Level::debug)
                << "native_ui_mouse_activation epoch=" << epoch << " overlay_frame=" << ui_draw_callbacks << std::endl;
        }
        if (interactive) reshade_ui_io->ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
        else reshade_ui_io->ConfigFlags |= ImGuiConfigFlags_NoMouse;
        if (UiKeyboardInteractive()) reshade_ui_io->ConfigFlags &= ~ImGuiConfigFlags_NoKeyboard;
        else reshade_ui_io->ConfigFlags |= ImGuiConfigFlags_NoKeyboard;
    }
    bool edges[256]{};
    MSG envelope{};
    while (PeekMessageW(&envelope, input_window, native_input_message, native_input_message, PM_NOREMOVE)) {
        const auto generation = static_cast<unsigned>(envelope.wParam >> 32);
        const auto routed_message=static_cast<UINT>(envelope.lParam);
        const auto message=routed_message & ~native_ui_manual_mouse_event;
        const bool manual_mouse=(routed_message & native_ui_manual_mouse_event)!=0;
        const auto wparam = static_cast<WPARAM>(static_cast<unsigned>(envelope.wParam));
        const auto lparam = static_cast<LPARAM>(static_cast<unsigned long long>(envelope.lParam) >> 32);
        const bool key = message == WM_KEYDOWN || message == WM_KEYUP || message == WM_SYSKEYDOWN || message == WM_SYSKEYUP;
        int button = -1;
        switch (message) {
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_LBUTTONUP: button = VK_LBUTTON; break;
        case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: case WM_RBUTTONUP: button = VK_RBUTTON; break;
        case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: case WM_MBUTTONUP: button = VK_MBUTTON; break;
        case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: case WM_XBUTTONUP: button = HIWORD(wparam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2; break;
        }
        const auto index = key ? static_cast<unsigned>(wparam) : static_cast<unsigned>(button);
        const bool down_edge = message == WM_KEYDOWN || message == WM_SYSKEYDOWN || message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK ||
            message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK || message == WM_MBUTTONDOWN || message == WM_MBUTTONDBLCLK || message == WM_XBUTTONDOWN || message == WM_XBUTTONDBLCLK;
        if(generation==input_epoch && input_source->ui_foreground && manual_mouse && button>=0 && down_edge) {
            if(reshade_ui_io && !manual_mouse_input)mouse_activation_frame=ui_draw_callbacks;
            manual_mouse_input=true;manual_mouse_release_frame.reset();
            if(reshade_ui_io)reshade_ui_io->ConfigFlags&=~ImGuiConfigFlags_NoMouse;
        }
        if (generation == input_epoch && input_source->ui_foreground && button>=0 && down_edge && mouse_activation_frame) {
            input_cursor={GET_X_LPARAM(lparam),GET_Y_LPARAM(lparam)};
            SendNativeMessage(WM_MOUSEMOVE,wparam & ~(MK_LBUTTON|MK_RBUTTON|MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2),lparam);
            break;
        }
        if (generation == input_epoch && input_source->ui_foreground && index < 256 && edges[index] &&
            down_edge != (InterlockedCompareExchange(&input_keys[index],0,0) != 0)) break;
        if (!PeekMessageW(&envelope, input_window, native_input_message, native_input_message, PM_REMOVE)) throw std::runtime_error("Native input envelope disappeared");
        if (generation != input_epoch || !input_source->ui_foreground) continue;
        if (index < 256) edges[index] = true;
        if (key && index < 256) {
            edges[index] = true;
            const LONG down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
            InterlockedExchange(&input_keys[index], down);
            if (index == VK_CONTROL || index == VK_MENU || index == VK_SHIFT) {
                const auto variant = index == VK_SHIFT ? MapVirtualKeyW((static_cast<unsigned>(lparam) >> 16) & 255, MAPVK_VSC_TO_VK_EX) :
                    (index == VK_CONTROL ? (lparam & (1 << 24) ? VK_RCONTROL : VK_LCONTROL) : (lparam & (1 << 24) ? VK_RMENU : VK_LMENU));
                if (variant < 256) InterlockedExchange(&input_keys[variant], down);
            }
        }
        if (message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) {
            input_cursor = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            bool down = false;
            switch (message) {
            case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: down = true; [[fallthrough]];
            case WM_LBUTTONUP: button = VK_LBUTTON; break;
            case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: down = true; [[fallthrough]];
            case WM_RBUTTONUP: button = VK_RBUTTON; break;
            case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: down = true; [[fallthrough]];
            case WM_MBUTTONUP: button = VK_MBUTTON; break;
            case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK: down = true; [[fallthrough]];
            case WM_XBUTTONUP: button = HIWORD(wparam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2; break;
            }
            if (button >= 0) InterlockedExchange(&input_keys[button], down);
        }
        SendNativeMessage(message, wparam, lparam);
        // Consume the release in one actual UI frame; the source grant is already gone.
        if(manual_mouse && button>=0 && !down_edge)manual_mouse_release_frame=ui_draw_callbacks;
        if(button>=0 && twinmeleon::logging::Enabled(twinmeleon::logging::Level::debug))twmn_diagnostics::Record(std::cerr,false,twinmeleon::logging::Level::debug)
            << "native_ui_mouse_edge message=" << message << " epoch=" << input_epoch << " interactive=" << UiMouseInteractive()
            << " overlay_frame=" << ui_draw_callbacks << " x=" << input_cursor.x << " y=" << input_cursor.y << std::endl;
        if(twmn_diagnostics::Detailed()) twmn_diagnostics::Record(std::cerr) << "native_ui_input message=" << message << " key=" << (key ? index : 0) << " epoch=" << input_epoch
                  << " interactive=" << UiInteractive() << " x=" << input_cursor.x << " y=" << input_cursor.y << std::endl;
    }
}
inline void PublishHostUi() {
    // GPU alpha coverage is published by the surface observer, not private menu logic.
    input_slot->ui_mouse = UiMouseInteractive() &&
        (virtual_capture || (UiMouseEligible() && input_slot->ui_cursor_covered));
    input_slot->ui_keyboard = UiInteractive() && input_slot->ui_open;
    const unsigned state=(input_slot->ui_open?1u:0u)|(input_slot->ui_mouse?2u:0u)|(input_slot->ui_keyboard?4u:0u)|(UiInteractive()?8u:0u)|(input_slot->ui_manual_mouse?16u:0u);
    static unsigned previous=~0u;
    if(twmn_diagnostics::Detailed() || previous!=state) twmn_diagnostics::Record(std::cerr,previous==state) << "native_ui_state menu=" << input_slot->ui_open << " mouse=" << input_slot->ui_mouse
              << " keyboard=" << input_slot->ui_keyboard << " interactive=" << UiInteractive()
              << " manual_mouse=" << input_slot->ui_manual_mouse << std::endl;
    previous=state;
}
inline void DetachHostInput() {
    if (native_queue_hook && !UnhookWindowsHookEx(native_queue_hook)) throw std::runtime_error("Native private queue unhook failed");
    native_queue_hook = nullptr; reshade_ui_io = nullptr; mouse_activation_frame.reset();
    manual_mouse_input=false;manual_mouse_release_frame.reset();
    ui_overlay_observer = nullptr;
}
}
