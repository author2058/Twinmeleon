#pragma once

#include <cstdint>

namespace twinmeleon
{
// Shared capture lifecycle. API observers choose their own frame and command
// boundaries, but hosts use the same state meaning for availability and UI.
enum class effect_capture_state : std::uint8_t
{
    idle,
    armed,
    recording,
    captured,
    failed,
};

[[nodiscard]] constexpr bool effect_capture_busy(effect_capture_state state) noexcept
{
    return state == effect_capture_state::armed || state == effect_capture_state::recording;
}
} // namespace twinmeleon
