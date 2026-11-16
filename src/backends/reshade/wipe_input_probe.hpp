#pragma once

#include <Windows.h>
#include <cstdint>
#include <sstream>
#include <string>
#include "../../input/windows_keyboard.hpp"

namespace twinmeleon
{
// Diagnostic only: never feeds sampled asynchronous state back into input.
// GetAsyncKeyState may itself be intercepted by another overlay; log focus
// alongside it and do not treat disagreement alone as proof of lost messages.
struct wipe_input_probe
{
    unsigned int previous_mask = 0;
    ULONGLONG last_log = 0;
    ULONGLONG active_until = 0;
    std::uint64_t pair_serial = 0;
    float pair_position = 0.5F;
    ULONGLONG pair_observed_at = 0;

    std::string sample(unsigned int left_key, unsigned int right_key,
        bool left_down, bool right_down, bool left_pressed, bool right_pressed,
        float delta, float position, bool active)
    {
        const auto now = GetTickCount64();
        const bool async_left = (GetAsyncKeyState(static_cast<int>(left_key)) & 0x8000) != 0;
        const bool async_right = (GetAsyncKeyState(static_cast<int>(right_key)) & 0x8000) != 0;
        const auto direct = unblocked_key_query();
        const bool direct_left = direct != nullptr && (direct(static_cast<int>(left_key)) & 0x8000) != 0;
        const bool direct_right = direct != nullptr && (direct(static_cast<int>(right_key)) & 0x8000) != 0;
        const unsigned int mask = (left_down ? 1U : 0U) | (right_down ? 2U : 0U) |
            (async_left ? 4U : 0U) | (async_right ? 8U : 0U) |
            (direct_left ? 16U : 0U) | (direct_right ? 32U : 0U);
        const bool changed = mask != previous_mask;
        previous_mask = mask;
        if (mask != 0 || active || changed)
            active_until = now + 2000;
        if (!changed && (now > active_until || now - last_log < 100))
            return {};
        last_log = now;
        DWORD foreground_process = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &foreground_process);
        std::ostringstream message;
        message << "Wipe input probe: tick=" << now
            << ", keys=" << left_key << '/' << right_key
            << ", reshade=" << left_down << '/' << right_down
            << ", async=" << async_left << '/' << async_right
            << ", unblocked=" << direct_left << '/' << direct_right
            << ", pressed=" << left_pressed << '/' << right_pressed
            << ", focused=" << (foreground_process == GetCurrentProcessId())
            << ", dt=" << delta << ", controller=" << position
            << ", active=" << active << ", last_present_pair=" << pair_serial
            << ", last_present_position=" << pair_position
            << ", last_present_tick=" << pair_observed_at;
        return message.str();
    }
};
} // namespace twinmeleon
