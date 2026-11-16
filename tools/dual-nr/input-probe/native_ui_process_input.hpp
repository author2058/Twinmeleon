#pragma once
#include "native_ui_host_input.hpp"
#include <MinHook.h>

namespace input_probe::process_input {
// Private host process only. Intercept function entry points, so imports,
// GetProcAddress results and pointers cached by later modules share one route.
inline decltype(&GetForegroundWindow) foreground = nullptr;
inline decltype(&GetAsyncKeyState) async_key = nullptr;
inline decltype(&GetKeyState) key = nullptr;
inline decltype(&GetKeyboardState) keyboard = nullptr;
inline decltype(&GetCursorPos) cursor = nullptr;
inline decltype(&ScreenToClient) screen_to_client = nullptr;
inline decltype(&ClientToScreen) client_to_screen = nullptr;
inline decltype(&TranslateMessage) translate = nullptr;
inline HWND WINAPI Foreground() { return input_source ? UiForeground() : foreground(); }
inline SHORT WINAPI AsyncKey(int value) { return input_source ? UiAsyncKey(value) : async_key(value); }
inline SHORT WINAPI Key(int value) { return input_source ? UiKey(value) : key(value); }
inline BOOL WINAPI Keyboard(PBYTE value) { return input_source ? UiKeyboard(value) : keyboard(value); }
inline BOOL WINAPI Cursor(LPPOINT value) { return input_source ? UiCursor(value) : cursor(value); }
inline BOOL WINAPI Screen(HWND window, LPPOINT value) {
    return input_source && window == input_window ? UiScreenToClient(window,value) : screen_to_client(window,value);
}
inline BOOL WINAPI Client(HWND window, LPPOINT value) {
    return input_source && window == input_window ? UiClientToScreen(window,value) : client_to_screen(window,value);
}
inline BOOL WINAPI Translate(const MSG* value) {
    return input_source && value && value->hwnd == input_window ? FALSE : translate(value);
}
inline BOOL WINAPI Clip(const RECT* value) {
    if(input_source)return UiClipCursor(value);
    virtual_clip=value?*value:RECT{};return TRUE;
}
inline void Check(MH_STATUS status,const char* operation) {
    if(status!=MH_OK)throw std::runtime_error(std::string(operation)+": "+MH_StatusToString(status));
}
inline void Install() {
    struct Api { const char* name; void* replacement; void** original; };
    Api apis[]={
        {"GetForegroundWindow",reinterpret_cast<void*>(&Foreground),reinterpret_cast<void**>(&foreground)},
        {"GetAsyncKeyState",reinterpret_cast<void*>(&AsyncKey),reinterpret_cast<void**>(&async_key)},
        {"GetKeyState",reinterpret_cast<void*>(&Key),reinterpret_cast<void**>(&key)},
        {"GetKeyboardState",reinterpret_cast<void*>(&Keyboard),reinterpret_cast<void**>(&keyboard)},
        {"GetCursorPos",reinterpret_cast<void*>(&Cursor),reinterpret_cast<void**>(&cursor)},
        {"SetCursorPos",reinterpret_cast<void*>(&UiSetCursor),nullptr},
        {"ScreenToClient",reinterpret_cast<void*>(&Screen),reinterpret_cast<void**>(&screen_to_client)},
        {"ClientToScreen",reinterpret_cast<void*>(&Client),reinterpret_cast<void**>(&client_to_screen)},
        {"SetCapture",reinterpret_cast<void*>(&UiSetCapture),nullptr},
        {"GetCapture",reinterpret_cast<void*>(&UiGetCapture),nullptr},
        {"ReleaseCapture",reinterpret_cast<void*>(&UiReleaseCapture),nullptr},
        {"ClipCursor",reinterpret_cast<void*>(&Clip),nullptr},
        {"GetClipCursor",reinterpret_cast<void*>(&UiGetClipCursor),nullptr},
        {"TranslateMessage",reinterpret_cast<void*>(&Translate),reinterpret_cast<void**>(&translate)}
    };
    Check(MH_Initialize(),"Host input hook initialization");
    const auto user32=GetModuleHandleW(L"user32.dll");
    for(const auto& api:apis) {
        const auto target=reinterpret_cast<void*>(GetProcAddress(user32,api.name));
        if(!target)throw std::runtime_error(std::string("Host input API missing: ")+api.name);
        Check(MH_CreateHook(target,api.replacement,api.original),api.name);
        Check(MH_QueueEnableHook(target),api.name);
    }
    Check(MH_ApplyQueued(),"Host input hook activation");
    process_input_installed=true;
    std::cerr<<"native_ui_input_route=process-entrypoints apis="<<std::size(apis)<<" cached_pointer_scan=0"<<std::endl;
    // Keep hooks alive through plugin teardown; this process owns their lifetime.
}
}
