#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

namespace twinmeleon
{
// Discovery and the user confirmation workflow are API-neutral. Only the
// program text and the GPU executor that previews it differ by API.
struct generated_preset
{
    std::string label;
    std::string program;
    std::uint32_t on_frames = 0;
    std::uint32_t off_samples_checked = 0;
};

struct preset_generation_result
{
    std::vector<generated_preset> candidates;
    std::size_t qualified_count = 0;
    bool site_limit_reached = false;
    std::string error;
};
} // namespace twinmeleon
