#include "../src/input/windows_mouse_release.hpp"
#include <cstdlib>
#include <iostream>
#include <vector>

namespace
{
void require(bool condition, const char *message)
{
    if (!condition) { std::cerr << message << '\n'; std::exit(EXIT_FAILURE); }
}
unsigned physical_keys = 0;
SHORT WINAPI query(int key)
{
    return static_cast<SHORT>((physical_keys & (1U << key)) ? 0x8000 : 0);
}
}

void run_mouse_release_reconciler_tests()
{
    twinmeleon::mouse_release_reconciler sync;
    std::vector<unsigned> releases;
    const auto post = [&](unsigned button) { releases.push_back(button); return true; };
    require(sync.update(2, 2, 2, post) == 0, "A real right-button hold was released.");
    require(sync.update(2, 0, 0, post) == 0, "A new click edge was prematurely released.");
    require(sync.update(2, 0, 2, post) == 2 && releases == std::vector<unsigned>{1},
        "The observed stale right-button cache was not repaired.");
    for (unsigned frame = 0; frame < 100; ++frame)
        require(sync.update(2, 0, 2, post) == 0, "The same pending release flooded the queue.");
    require(releases.size() == 1, "A stale hold posted more than once.");
    require(sync.update(0, 0, 0, post) == 0, "The repaired cache generated input.");
    require(sync.update(2, 0, 2, post) == 2, "A later lost release could not be repaired.");
    require(sync.update(2, 2, 2, post) == 0, "A new physical press was cancelled.");
    require(sync.update(2, 0, 2, post) == 2, "A new physical press did not rearm repair.");
    require(sync.update(31, 31, 31, post) == 0, "Valid multi-button dragging was interrupted.");
    require(sync.update(31, 0, 31, post) == 31, "Some mouse buttons could remain latched.");
    sync.reset();
    require(sync.update(2, 0, 2, post) == 2, "Closing/refocusing the panel retained an old pending release.");
    twinmeleon::mouse_release_reconciler failed;
    require(failed.update(1, 0, 1, [](unsigned) { return false; }) == 0,
        "An unsuccessful post was reported as successful.");
    require(failed.update(1, 0, 1, post) == 0, "An unknown queue failure was retried every frame.");
    require(failed.update(0, 0, 0, post) == 0 && failed.update(1, 0, 1, post) == 1,
        "A failed old hold prevented repair of a new hold.");

    physical_keys = 1U << VK_LBUTTON;
    require(twinmeleon::logical_mouse_buttons(query, false) == 1, "Normal mouse mapping is wrong.");
    require(twinmeleon::logical_mouse_buttons(query, true) == 2, "Swapped mouse mapping is wrong.");
    physical_keys = (1U << VK_RBUTTON) | (1U << VK_MBUTTON) | (1U << VK_XBUTTON2);
    require(twinmeleon::logical_mouse_buttons(query, false) == 22, "Multi-button mask is wrong.");
    require(twinmeleon::logical_mouse_buttons(query, true) == 21, "Swapped multi-button mask is wrong.");
    physical_keys = (1U << VK_SHIFT) | (1U << VK_CONTROL);
    require(twinmeleon::mouse_message_buttons(21, query) == (MK_LBUTTON | MK_MBUTTON | MK_XBUTTON2 | MK_SHIFT | MK_CONTROL),
        "Release messages lost other held buttons or modifiers.");

    // Exercise the real queue transport without injecting input into any app.
    const HWND window = CreateWindowExW(0, L"STATIC", L"Twmn mouse release test", WS_POPUP,
        0, 0, 100, 100, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    require(window != nullptr, "Could not create the mouse queue fixture.");
    const UINT messages[] = {WM_LBUTTONUP, WM_RBUTTONUP, WM_MBUTTONUP, WM_XBUTTONUP, WM_XBUTTONUP};
    for (unsigned button = 0; button < 5; ++button)
    {
        require(twinmeleon::post_mouse_release(window, button, MK_CONTROL, POINT{-12, 37}), "Release queue post failed.");
        MSG message{};
        require(PeekMessageW(&message, window, WM_MOUSEFIRST, WM_MOUSELAST, PM_REMOVE) != FALSE,
            "The posted release did not reach the window input queue.");
        require(message.message == messages[button] && LOWORD(message.wParam) == MK_CONTROL,
            "The posted release type or held modifiers changed.");
        require(static_cast<short>(LOWORD(message.lParam)) == -12 && HIWORD(message.lParam) == 37,
            "Release cursor coordinates changed.");
        require(HIWORD(message.wParam) == (button < 3 ? 0 : button == 3 ? XBUTTON1 : XBUTTON2),
            "The X-button release identity changed.");
    }
    require(DestroyWindow(window) != FALSE, "The mouse queue fixture did not close.");
    std::cout << "Mouse release reconciliation and window queue tests passed.\n";
}
