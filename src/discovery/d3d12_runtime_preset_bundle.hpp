#pragma once

#include "d3d12_runtime_preset.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace twinmeleon
{
enum class d3d12_runtime_bundle_failure : std::uint8_t
{
    none,
    file_not_found,
    invalid_utf8_bom,
    invalid_header,
    invalid_field,
    candidate_capacity,
    incomplete_bundle,
    candidate_hash_mismatch,
    candidate_program_invalid,
    candidate_set_hash_mismatch,
    allocation_failure,
    surface_contract_mismatch,
};

struct d3d12_runtime_bundle_load_result
{
    bool loaded = false;
    d3d12_runtime_bundle_failure failure = d3d12_runtime_bundle_failure::none;
    std::uint32_t line = 0;
};

struct d3d12_runtime_bundle_candidate
{
    std::string candidate_id;
    std::string validation_coverage;
    std::string program_sha256;
    std::string program_text;
    std::uint32_t score = 0;
    d3d12_runtime_preset program;
};

class d3d12_runtime_preset_bundle
{
public:
    static constexpr std::size_t maximum_candidates = 64;

    d3d12_runtime_bundle_load_result load(const wchar_t *path) noexcept;
    d3d12_runtime_bundle_load_result load_content(std::string_view content) noexcept;
    void reset() noexcept;

    bool loaded() const noexcept { return loaded_; }
    std::size_t candidate_count() const noexcept { return candidate_count_; }
    std::uint32_t minimum_score() const noexcept { return minimum_score_; }
    std::uint32_t minimum_margin() const noexcept { return minimum_margin_; }
    std::uint32_t minimum_consistent_observations() const noexcept
    {
        return minimum_consistent_observations_;
    }
    const runtime_preset_metadata &metadata() const noexcept { return metadata_; }
    const d3d12_runtime_bundle_candidate *candidate(std::size_t index) const noexcept;

private:
    std::array<d3d12_runtime_bundle_candidate, maximum_candidates> candidates_ = {};
    std::size_t candidate_count_ = 0;
    std::uint32_t minimum_score_ = 0;
    std::uint32_t minimum_margin_ = 0;
    std::uint32_t minimum_consistent_observations_ = 0;
    runtime_preset_metadata metadata_;
    bool loaded_ = false;
};
} // namespace twinmeleon
