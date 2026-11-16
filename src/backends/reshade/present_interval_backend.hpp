#pragma once

#include <string>

namespace twinmeleon
{
class present_interval_backend
{
public:
    void refresh(bool reshade_techniques_loaded);

    constexpr bool configuration_valid() const noexcept
    {
        return true;
    }

    const std::string &status() const noexcept;

    constexpr bool capture_a_at_execute() const noexcept
    {
        return true;
    }

    constexpr bool capture_b_at_overlay() const noexcept
    {
        return true;
    }

    static constexpr const char *backend_name() noexcept
    {
        return "ReShadeOverlayInterval";
    }

    static constexpr const char *a_label() noexcept
    {
        return "Pre-Present game backbuffer";
    }

    const std::string &b_label() const noexcept;

private:
    std::string b_label_ = "Pre-overlay backbuffer";
    std::string status_ = "Active: pre-Present game frame -> all Present callbacks and ReShade techniques -> pre-overlay B.";
};
} // namespace twinmeleon
