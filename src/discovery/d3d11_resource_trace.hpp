#pragma once

#include "resource_chain_candidates.hpp"
#include "resource_chain_recurrence.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace twinmeleon
{
struct d3d11_trace_binding
{
    std::size_t action = 0;
    std::string kind;
    std::array<std::uint64_t, 32> values = {};
    std::size_t count = 0;
    bool snapshot = false;
};

struct d3d11_resource_trace
{
    std::vector<resource_chain_pass> passes;
    // Only actions the runtime matcher can observe again are retained. The
    // full JSONL remains the source of truth for offline diagnostics.
    std::vector<d3d11_trace_binding> bindings;
    std::map<std::uint64_t, std::array<std::uint64_t, 6>> resources;
    std::map<std::uint64_t, std::uint64_t> resource_bind_flags;
    std::size_t action_count = 0;
    std::uint64_t frame_id = 0;
    std::uint64_t present_resource = 0;
    std::string capture_label;
    std::uint64_t sweep_id = 0;
    std::uint32_t sweep_frame = 0;
    bool observation_complete = false;
    std::string error;
};

// Offline/edit-time reader. Never called from the real-time render path.
[[nodiscard]] d3d11_resource_trace read_d3d11_resource_trace(
    const std::wstring &path);

struct d3d11_resource_sweep
{
    std::array<d3d11_resource_trace, resource_chain_sweep_frames> frames;
    std::string error;
};

// Validates the exact ON/OFF group before discovery; a partial or mixed sweep
// must never contribute candidate evidence.
[[nodiscard]] d3d11_resource_sweep read_d3d11_resource_sweep(
    const std::wstring &directory, std::string_view label, std::uint64_t sweep_id);
} // namespace twinmeleon
