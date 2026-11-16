#include "present_interval_backend.hpp"

namespace twinmeleon
{
void present_interval_backend::refresh(bool reshade_techniques_loaded)
{
    (void)reshade_techniques_loaded;
    b_label_ = "Pre-overlay backbuffer";
    status_ = "Active: pre-Present game frame -> all Present callbacks and ReShade techniques -> pre-overlay B.";
}

const std::string &present_interval_backend::status() const noexcept
{
    return status_;
}

const std::string &present_interval_backend::b_label() const noexcept
{
    return b_label_;
}
} // namespace twinmeleon
