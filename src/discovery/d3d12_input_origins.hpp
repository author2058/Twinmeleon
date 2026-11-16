#pragma once
#include "d3d12_provisional_anchor.hpp"
#include <array>

namespace twinmeleon
{
inline bool uses_descriptor_input_origin(const d3d12_runtime_preset &preset) noexcept
{
    const auto *input = preset.token(preset.capture_a_index());
    return input != nullptr && input->descriptor_view_kind == 2 &&
        input->uav_root != UINT32_MAX && preset.capture_a_resource_index() == 0 &&
        preset.capture_b_resource_index() == 0 &&
        input->resource_role == preset.resource_role(0);
}

// Shared by live matching and recorded replay. Only metadata is retained;
// GPU pixels are copied after an observed input descriptor chooses an origin.
template <typename Resource, std::size_t Capacity = 64>
class d3d12_input_origins
{
public:
    struct entry
    {
        Resource resource{};
        d3d12_runtime_preferred_score score{};
        std::uint32_t state = 0;
        bool state_known = true;
    };
    void clear() noexcept { entries_ = {}; count_ = 0; }
    bool remember(const Resource &resource, d3d12_runtime_preferred_score score,
        std::uint32_t state) noexcept
    {
        for (std::size_t index = 0; index < count_; ++index)
            if (entries_[index].resource == resource)
            { entries_[index] = {resource, score, state, true}; return true; }
        if (count_ == Capacity) return false; // Report capacity loss, never invent an origin.
        entries_[count_++] = {resource, score, state, true};
        return true;
    }
    void transition(const Resource &resource, std::uint32_t state, bool whole) noexcept
    {
        for (std::size_t index = 0; index < count_; ++index)
            if (entries_[index].resource == resource)
            { entries_[index].state = state; entries_[index].state_known = whole; }
    }
    const entry *find(const Resource &resource) const noexcept
    {
        for (std::size_t index = 0; index < count_; ++index)
            if (entries_[index].resource == resource && entries_[index].state_known)
                return &entries_[index];
        return nullptr;
    }
private:
    std::array<entry, Capacity> entries_{};
    std::size_t count_ = 0;
};
}
