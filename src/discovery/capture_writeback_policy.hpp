#pragma once

namespace twinmeleon
{
// Derive the effective setting; never overwrite the user's requested setting.
constexpr bool capture_writeback_enabled(bool requested, bool armed, bool recording) noexcept
{
    return requested && !armed && !recording;
}
}
