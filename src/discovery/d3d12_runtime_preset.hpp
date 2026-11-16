#pragma once

#include "runtime_candidate_selector.hpp"
#include "runtime_candidate_competition.hpp"
#include "runtime_preset_metadata.hpp"
#include "runtime_token_scoring.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace twinmeleon
{
enum class d3d12_runtime_action_kind : std::uint8_t
{
    other,
    transition_barrier,
    set_descriptor_heaps,
    set_compute_root_signature,
    set_pipeline_state,
    set_compute_root_descriptor_table,
    set_compute_root_cbv,
    dispatch,
    uav_barrier,
    copy_resource,
    clear_uav_uint,
    clear_uav_float,
    draw_indexed_instanced,
};

enum class d3d12_runtime_preset_failure : std::uint8_t
{
    none,
    file_not_found,
    invalid_utf8_bom,
    invalid_header,
    invalid_field,
    unsupported_action,
    action_capacity,
    inconsistent_action_count,
    incomplete_metadata,
    environment_mismatch,
    allocation_failure,
    surface_contract_mismatch,
};

using d3d12_runtime_match_mode = runtime_value_match_mode;

enum class d3d12_runtime_condition_kind : std::uint8_t
{
    upstream_resource_strictly_smaller,
};

enum class d3d12_runtime_condition_cost : std::uint8_t
{
    structure,
    resource_metadata,
    creation_metadata,
    fine_identity,
    visual_probe,
};

struct d3d12_runtime_condition
{
    d3d12_runtime_condition_kind kind =
        d3d12_runtime_condition_kind::upstream_resource_strictly_smaller;
    runtime_condition_mode mode = runtime_condition_mode::required;
    d3d12_runtime_condition_cost cost = d3d12_runtime_condition_cost::resource_metadata;
    std::uint32_t weight = 0;
};

using d3d12_runtime_preferred_score = runtime_candidate_score;

struct d3d12_runtime_token
{
    static constexpr std::uint8_t no_resource_role = 0xFF;

    d3d12_runtime_action_kind kind = d3d12_runtime_action_kind::dispatch;
    std::array<std::uint64_t, 16> values = {};
    std::uint8_t value_count = 0;
    std::uint8_t cluster_index = 0;
    d3d12_runtime_match_mode match_mode = d3d12_runtime_match_mode::exact;
    std::uint8_t resource_role = no_resource_role;
    runtime_condition_mode resource_role_mode = runtime_condition_mode::off;
    std::uint16_t required_value_mask = 0;
    std::uint16_t preferred_value_mask = 0;
    std::uint8_t minimum_score = 0;
    std::uint32_t uav_root = UINT32_MAX;
    std::uint32_t uav_offset = 0;
    // Coordinates are shared by SRV/UAV descriptor-backed resource relations.
    std::uint8_t descriptor_view_kind = 3;
};

struct d3d12_runtime_preset_load_result
{
    bool loaded = false;
    bool requires_environment_gate = false;
    d3d12_runtime_preset_failure failure = d3d12_runtime_preset_failure::none;
    std::uint32_t line = 0;
    std::uint32_t schema_version = 0;
};

class d3d12_runtime_preset
{
public:
    static constexpr std::size_t maximum_actions = 256;
    static constexpr std::size_t maximum_clusters = 32;
    static constexpr std::size_t maximum_lookback_transitions = 64;
    static constexpr std::size_t maximum_conditions = 8;

    d3d12_runtime_preset_load_result load(
        const wchar_t *path,
        const runtime_preset_environment *environment = nullptr) noexcept;
    d3d12_runtime_preset_load_result load_content(
        std::string_view content,
        const runtime_preset_environment *environment = nullptr) noexcept;
    void reset() noexcept;

    bool loaded() const noexcept { return loaded_; }
    std::size_t action_count() const noexcept { return action_count_; }
    std::size_t cluster_count() const noexcept { return cluster_count_; }
    std::size_t feature_end_index() const noexcept { return feature_end_index_; }
    std::size_t capture_a_index() const noexcept { return capture_a_index_; }
    std::size_t capture_b_index() const noexcept { return capture_b_index_; }
    std::size_t capture_a_resource_index() const noexcept { return capture_a_resource_index_; }
    std::size_t capture_b_resource_index() const noexcept { return capture_b_resource_index_; }
    std::size_t condition_count() const noexcept { return condition_count_; }
    std::uint32_t schema_version() const noexcept { return schema_version_; }
    bool surface_follows_present() const noexcept { return surface_follows_present_; }
    bool scores_live_occurrences() const noexcept { return scores_live_occurrences_; }
    const runtime_preset_metadata &metadata() const noexcept { return metadata_; }
    bool capture_a_uses_lookback_selector() const noexcept
    {
        return capture_a_lookback_limit_ != 0;
    }
    std::size_t capture_a_lookback_limit() const noexcept { return capture_a_lookback_limit_; }
    const d3d12_runtime_token *token(std::size_t index) const noexcept;
    const d3d12_runtime_condition *condition(std::size_t index) const noexcept;
    bool is_cluster_start(std::size_t index) const noexcept;
    bool derive_anchor_interval(std::size_t a_action, std::size_t b_action) noexcept;
    bool derive_anchor_interval(
        std::size_t a_action, std::size_t b_action, std::size_t shared_resource_action) noexcept;
    std::uint8_t resource_role(std::size_t index) const noexcept;
    runtime_condition_mode resource_role_mode(std::size_t index) const noexcept;
    bool preferred_score_passes(
        std::size_t index,
        const d3d12_runtime_preferred_score &preferred_score,
        bool preferred_resource_matches) const noexcept;
    bool matches(
        std::size_t index,
        d3d12_runtime_action_kind kind,
        std::span<const std::uint64_t> values,
        std::uint32_t present_width = 0,
        std::uint32_t present_height = 0,
        d3d12_runtime_preferred_score *preferred_score = nullptr) const noexcept;

private:
    std::array<d3d12_runtime_token, maximum_actions> actions_ = {};
    std::array<d3d12_runtime_condition, maximum_conditions> conditions_ = {};
    std::size_t action_count_ = 0;
    std::size_t condition_count_ = 0;
    std::size_t cluster_count_ = 0;
    std::array<std::size_t, maximum_clusters> cluster_first_ = {};
    std::array<std::size_t, maximum_clusters> cluster_last_ = {};
    std::size_t feature_start_cluster_ = 0;
    std::size_t feature_end_cluster_ = 0;
    std::size_t capture_a_cluster_ = 0;
    std::size_t capture_b_cluster_ = 0;
    std::size_t capture_b_resource_cluster_ = 0;
    std::size_t feature_end_index_ = 0;
    std::size_t capture_a_index_ = 0;
    std::size_t capture_b_index_ = 0;
    std::size_t capture_a_resource_index_ = 0;
    std::size_t capture_b_resource_index_ = 0;
    std::size_t capture_a_lookback_limit_ = 0;
    std::uint32_t schema_version_ = 0;
    bool surface_follows_present_ = false;
    bool scores_live_occurrences_ = false;
    runtime_preset_metadata metadata_;
    bool loaded_ = false;
};
}
