#pragma once
#include "windows_keyboard.hpp"

namespace twinmeleon
{
// ReShade intentionally does not reconcile mouse buttons with the OS. A lost
// mouse-up can therefore keep its ImGui click owner outside every panel forever.
// Repair the public message stream, not ReShade's private cache or ImGui state.
class mouse_release_reconciler
{
public:
    void reset() noexcept { pending_ = 0; }

    template<class PostRelease>
    unsigned update(unsigned cached, unsigned physical, unsigned established, PostRelease post)
    {
        pending_ &= cached & ~physical;
        const unsigned missing = cached & ~physical & established & ~pending_ & 31U;
        unsigned posted = 0;
        for (unsigned button = 0; button < 5; ++button)
            if (missing & (1U << button))
            {
                // One attempt per observed hold, including a visible failure;
                // an invalid HWND/queue error must not become a per-frame retry.
                pending_ |= 1U << button;
                if (post(button)) posted |= 1U << button;
            }
        return posted;
    }

private:
    unsigned pending_ = 0;
};

inline unsigned logical_mouse_buttons(asynchronous_key_query query, bool swapped) noexcept
{
    const int keys[] = {swapped ? VK_RBUTTON : VK_LBUTTON,
        swapped ? VK_LBUTTON : VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
    unsigned buttons = 0;
    for (unsigned button = 0; button < 5; ++button)
        if ((query(keys[button]) & 0x8000) != 0)
            buttons |= 1U << button;
    return buttons;
}

inline WPARAM mouse_message_buttons(unsigned buttons, asynchronous_key_query query) noexcept
{
    const unsigned flags[] = {MK_LBUTTON, MK_RBUTTON, MK_MBUTTON, MK_XBUTTON1, MK_XBUTTON2};
    WPARAM result = 0;
    for (unsigned button = 0; button < 5; ++button)
        if (buttons & (1U << button)) result |= flags[button];
    if (query(VK_SHIFT) & 0x8000) result |= MK_SHIFT;
    if (query(VK_CONTROL) & 0x8000) result |= MK_CONTROL;
    return result;
}

inline bool post_mouse_release(HWND window, unsigned button, WPARAM held, POINT client) noexcept
{
    const UINT messages[] = {WM_LBUTTONUP, WM_RBUTTONUP, WM_MBUTTONUP, WM_XBUTTONUP, WM_XBUTTONUP};
    const WPARAM extra = button >= 3 ? static_cast<WPARAM>(button == 3 ? XBUTTON1 : XBUTTON2) << 16 : 0;
    return PostMessageW(window, messages[button], held | extra, MAKELPARAM(client.x, client.y)) != FALSE;
}

struct mouse_release_result
{
    unsigned posted = 0;
    DWORD error = ERROR_SUCCESS;
    POINT client{};
};

template<class CachedButton, class ClientPosition>
mouse_release_result reconcile_mouse_releases(HWND window, mouse_release_reconciler &reconciler,
    unsigned established, CachedButton cached_button, ClientPosition client_position)
{
    mouse_release_result result;
    // Only query our foreground window. An inaccessible/inactive desktop must
    // not be mistaken for every physical button having been released.
    const auto query = unblocked_key_query();
    if (!keyboard_window_focused(window) || !query)
    {
        reconciler.reset();
        return result;
    }
    unsigned cached = 0;
    for (unsigned button = 0; button < 5; ++button)
        if (cached_button(button)) cached |= 1U << button;
    const unsigned physical = logical_mouse_buttons(query, GetSystemMetrics(SM_SWAPBUTTON) != 0);
    bool coordinates_ready = false;
    const WPARAM held = mouse_message_buttons(physical, query);
    result.posted = reconciler.update(cached, physical, established, [&](unsigned button) {
        if (result.error != ERROR_SUCCESS) return false;
        if (!coordinates_ready)
        {
            // The owner supplies its public input snapshot in client pixels.
            // ReShade intercepts USER32 GetCursorPos while blocking game input:
            // that query deliberately returns the game's old virtual position.
            // Feeding it back as a release can move the game's cursor there.
            result.client = client_position();
            coordinates_ready = true;
        }
        const bool posted = post_mouse_release(window, button, held, result.client);
        if (!posted && result.error == ERROR_SUCCESS) result.error = GetLastError();
        return posted;
    });
    return result;
}
} // namespace twinmeleon
