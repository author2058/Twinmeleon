#pragma once

#include "generated_preset.hpp"

#include <cstdint>
#include <string>

namespace twinmeleon
{
// Offline/edit-time only. The generated programs are still subjected to the
// normal live matcher and GPU-copy checks before a preview can be confirmed.
[[nodiscard]] preset_generation_result generate_d3d11_resource_chain_presets(
    const std::wstring &directory, std::uint64_t off_sweep, std::uint64_t on_sweep);
} // namespace twinmeleon
