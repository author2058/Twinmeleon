#pragma once

#include "generated_preset.hpp"

namespace twinmeleon
{
using d3d12_generated_preset = generated_preset;
using d3d12_generation_result = preset_generation_result;

// Reads only the recorder's completed three-frame, submitted-list JSONL files.
// Descriptor bindings are candidate edges, never proof of shader access.
d3d12_generation_result generate_d3d12_resource_chain_presets(
    const std::wstring &directory, std::uint64_t off_sweep, std::uint64_t on_sweep);
} // namespace twinmeleon
