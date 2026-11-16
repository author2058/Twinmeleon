#pragma once

#include "runtime_preset_metadata.hpp"
#include "runtime_token_scoring.hpp"
#include "runtime_candidate_selector.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace twinmeleon
{
enum class d3d11_runtime_action_kind : std::uint8_t
{
    shader_resource,
    cs_shader_resource,
    cs_unordered_access,
    cs_shader,
    cs_constant_buffer,
    ps_shader_resource,
    ps_shader,
    om_render_targets,
};

enum class d3d11_runtime_resource_role : std::uint8_t
{
    none,
    capture_a,
    output_extent,
    capture_b,
};

enum class d3d11_runtime_resource_relation : std::uint8_t
{
    any,
    same_dimensions_as_a,
    larger_than_a,
    same_dimensions_as_output,
};

enum class d3d11_runtime_preset_failure : std::uint8_t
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
};

struct d3d11_runtime_token
{
    d3d11_runtime_action_kind kind = d3d11_runtime_action_kind::cs_shader_resource;
    std::array<std::uint64_t, 8> values = {};
    std::uint8_t value_count = 0;
    std::uint8_t value_mask = 0;
    std::uint8_t cluster_index = 0;
    runtime_value_match_mode match_mode = runtime_value_match_mode::exact;
    std::uint16_t required_value_mask = 0;
    std::uint16_t preferred_value_mask = 0;
    std::uint8_t minimum_score = 0;
    d3d11_runtime_resource_role bind_role = d3d11_runtime_resource_role::none;
    d3d11_runtime_resource_relation relation = d3d11_runtime_resource_relation::any;
    runtime_condition_mode relation_mode = runtime_condition_mode::required;
};

struct d3d11_runtime_preset_load_result
{
    bool loaded = false;
    bool requires_environment_gate = false;
    d3d11_runtime_preset_failure failure = d3d11_runtime_preset_failure::none;
    std::uint32_t line = 0;
    std::uint32_t schema_version = 0;
};

class d3d11_runtime_preset
{
public:
    static constexpr std::size_t maximum_actions = 128;
    static constexpr std::size_t maximum_clusters = 32;

    d3d11_runtime_preset_load_result load(
        const wchar_t *path,
        const runtime_preset_environment *environment = nullptr) noexcept;
    d3d11_runtime_preset_load_result load_content(
        std::string_view content,
        const runtime_preset_environment *environment = nullptr) noexcept;
    void reset() noexcept;

    bool loaded() const noexcept { return loaded_; }
    std::size_t action_count() const noexcept { return action_count_; }
    std::size_t cluster_count() const noexcept { return cluster_count_; }
    std::size_t feature_start_index() const noexcept { return feature_start_index_; }
    std::size_t feature_end_index() const noexcept { return feature_end_index_; }
    std::size_t capture_a_index() const noexcept { return capture_a_index_; }
    std::size_t capture_b_index() const noexcept { return capture_b_index_; }
    std::uint32_t schema_version() const noexcept { return schema_version_; }
    bool scores_live_occurrences() const noexcept { return scores_live_occurrences_; }
    const runtime_preset_metadata &metadata() const noexcept { return metadata_; }
    const d3d11_runtime_token *token(std::size_t index) const noexcept;
    bool is_cluster_start(std::size_t index) const noexcept;
    bool kind_matches(std::size_t index, d3d11_runtime_action_kind kind) const noexcept;
    bool matches(
        std::size_t index,
        d3d11_runtime_action_kind kind,
        std::span<const std::uint64_t> values,
        runtime_candidate_score *preferred_score = nullptr) const noexcept;
    bool preferred_score_passes(std::size_t index, runtime_candidate_score score,
        bool relation_matches) const noexcept;
    runtime_candidate_score include_relation_score(std::size_t index,
        runtime_candidate_score score, bool relation_matches) const noexcept;

private:
    std::array<d3d11_runtime_token, maximum_actions> actions_ = {};
    std::size_t action_count_ = 0;
    std::size_t cluster_count_ = 0;
    std::array<std::size_t, maximum_clusters> cluster_first_ = {};
    std::array<std::size_t, maximum_clusters> cluster_last_ = {};
    std::size_t feature_start_cluster_ = 0;
    std::size_t feature_end_cluster_ = 0;
    std::size_t capture_a_cluster_ = 0;
    std::size_t capture_b_cluster_ = 0;
    std::size_t capture_b_resource_cluster_ = 0;
    std::size_t feature_start_index_ = 0;
    std::size_t feature_end_index_ = 0;
    std::size_t capture_a_index_ = 0;
    std::size_t capture_b_index_ = 0;
    std::uint32_t schema_version_ = 0;
    runtime_preset_metadata metadata_;
    bool loaded_ = false;
    bool scores_live_occurrences_ = false;
};
} // namespace twinmeleon
