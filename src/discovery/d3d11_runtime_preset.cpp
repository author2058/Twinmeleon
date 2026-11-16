#include "d3d11_runtime_preset.hpp"
#include "numeric_text.hpp"
#include "preset_text_file.hpp"
#include "runtime_preset_structure.hpp"
#include "runtime_resource_similarity.hpp"
#include "d3d11_resource_capabilities.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>

#include <limits>
#include <string>
#include <string_view>

namespace twinmeleon
{
namespace
{
// The decimal/range parser is shared with D3D12. Token decoding remains here
// because DX11 TWAB actions name immediate-context SRV/UAV/OM binds and their
// resource roles; DX12 tokens describe command-list barriers and descriptors.
constexpr std::string_view magic_v2 = "TWINMELEON_D3D11_AB_PRESET_V2";
constexpr std::string_view magic_v3 = "TWINMELEON_D3D11_AB_PRESET_V3";

bool parse_action_kind(std::string_view text, d3d11_runtime_action_kind &kind) noexcept
{
    if (text == "shader_resource")
        kind = d3d11_runtime_action_kind::shader_resource;
    else if (text == "cs_shader_resource")
        kind = d3d11_runtime_action_kind::cs_shader_resource;
    else if (text == "cs_unordered_access")
        kind = d3d11_runtime_action_kind::cs_unordered_access;
    else if (text == "cs_shader")
        kind = d3d11_runtime_action_kind::cs_shader;
    else if (text == "cs_constant_buffer")
        kind = d3d11_runtime_action_kind::cs_constant_buffer;
    else if (text == "ps_shader_resource")
        kind = d3d11_runtime_action_kind::ps_shader_resource;
    else if (text == "ps_shader")
        kind = d3d11_runtime_action_kind::ps_shader;
    else if (text == "om_render_targets")
        kind = d3d11_runtime_action_kind::om_render_targets;
    else
        return false;
    return true;
}

bool parse_role(std::string_view text, d3d11_runtime_resource_role &role) noexcept
{
    if (text == "a")
        role = d3d11_runtime_resource_role::capture_a;
    else if (text == "output")
        role = d3d11_runtime_resource_role::output_extent;
    else if (text == "b")
        role = d3d11_runtime_resource_role::capture_b;
    else
        return false;
    return true;
}

bool parse_relation(std::string_view text, d3d11_runtime_resource_relation &relation) noexcept
{
    if (text == "same_dimensions_as_a")
        relation = d3d11_runtime_resource_relation::same_dimensions_as_a;
    else if (text == "larger_than_a")
        relation = d3d11_runtime_resource_relation::larger_than_a;
    else if (text == "same_dimensions_as_output")
        relation = d3d11_runtime_resource_relation::same_dimensions_as_output;
    else
        return false;
    return true;
}

bool parse_values(std::string_view text, d3d11_runtime_token &token) noexcept
{
    // DX11's authored '*' is a value-mask declaration, not a numeric field.
    return !text.empty() && parse_csv_fields(text, token.values.size(), token.value_count,
        [&](std::string_view field, std::size_t index) noexcept {
            if (field == "*")
                return true;
            if (!parse_unsigned_decimal(field, token.values[index]))
                return false;
            token.value_mask |= static_cast<std::uint8_t>(1U << index);
            return true;
        });
}

bool parse_action(std::string_view text, d3d11_runtime_token &token) noexcept
{
    const std::size_t first_pipe = text.find('|');
    if (first_pipe == std::string_view::npos ||
        !parse_action_kind(text.substr(0, first_pipe), token.kind))
    {
        return false;
    }
    text.remove_prefix(first_pipe + 1);
    const std::size_t values_end = text.find('|');
    if (!parse_values(text.substr(0, values_end), token))
        return false;
    if (values_end == std::string_view::npos)
        return true;

    text.remove_prefix(values_end + 1);
    while (!text.empty())
    {
        const std::size_t pipe = text.find('|');
        const std::string_view property = text.substr(0, pipe);
        if (property.starts_with("bind="))
        {
            if (!parse_role(property.substr(5), token.bind_role))
                return false;
        }
        else if (property.starts_with("relation="))
        {
            if (!parse_relation(property.substr(9), token.relation))
                return false;
        }
        else if (property.starts_with("relation_mode="))
        {
            const auto mode = property.substr(14);
            if (mode == "preferred")
                token.relation_mode = runtime_condition_mode::preferred;
            else if (mode == "required")
                token.relation_mode = runtime_condition_mode::required;
            else if (mode == "off")
                token.relation_mode = runtime_condition_mode::off;
            else
                return false;
        }
        else
        {
            return false;
        }
        if (pipe == std::string_view::npos)
            break;
        text.remove_prefix(pipe + 1);
    }
    return true;
}

bool parse_relation_match(std::string_view text, d3d11_runtime_token &token) noexcept
{
    if (!text.starts_with("relation|") || token.match_mode != runtime_value_match_mode::exact)
        return false;
    token.match_mode = runtime_value_match_mode::relation;
    text.remove_prefix(9);
    bool saw_minimum = false;
    while (!text.empty())
    {
        const auto pipe = text.find('|');
        const auto field = text.substr(0, pipe);
        bool handled = false;
        if (!parse_runtime_score_field(field, token.value_count, token.required_value_mask,
                token.preferred_value_mask, token.minimum_score, saw_minimum, handled) || !handled)
            return false;
        if (pipe == std::string_view::npos)
            break;
        text.remove_prefix(pipe + 1);
        if (text.empty())
            return false;
    }
    const auto assigned = token.required_value_mask | token.preferred_value_mask;
    return assigned != 0 && (assigned & ~token.value_mask) == 0;
}

} // namespace

d3d11_runtime_preset_load_result d3d11_runtime_preset::load(
    const wchar_t *path,
    const runtime_preset_environment *environment) noexcept
{
    reset();
    d3d11_runtime_preset_load_result result;
    std::string content;
    if (!read_preset_text(path, content))
    {
        result.failure = d3d11_runtime_preset_failure::file_not_found;
        return result;
    }
    return load_content(content, environment);
}

d3d11_runtime_preset_load_result d3d11_runtime_preset::load_content(
    std::string_view content,
    const runtime_preset_environment *environment) noexcept
{
    reset();
    d3d11_runtime_preset_load_result result;
    runtime_preset_fields<d3d11_runtime_preset_failure> fields(
        content, magic_v2, magic_v3, "d3d11", metadata_, scores_live_occurrences_);
    schema_version_ = fields.schema_version();
    result.schema_version = schema_version_;
    bool saw_count = false;
    std::size_t declared_count = 0;
    runtime_preset_clusters clusters(cluster_first_, cluster_last_, cluster_count_, action_count_);
    runtime_preset_cluster_selection selection(feature_start_cluster_, feature_end_cluster_,
        capture_a_cluster_, capture_b_cluster_, capture_b_resource_cluster_);
    std::string_view key, value;
    while (fields.next(key, value))
    {
        const auto line_number = fields.line();
        const auto cluster_field = selection.parse(key, value, maximum_actions);
        if (cluster_field == runtime_preset_field_status::invalid)
        {
            result.failure = d3d11_runtime_preset_failure::invalid_field;
            result.line = line_number;
            return result;
        }
        if (cluster_field == runtime_preset_field_status::accepted)
            continue;
        if (key == "required_action_count")
        {
            // Preserve DX11's final consistency diagnostic; DX12's grammar
            // diagnoses malformed counts immediately at their declaration.
            saw_count = parse_bounded_size(value, maximum_actions, declared_count) && declared_count != 0;
        }
        else if (key == "cluster")
        {
            if (!clusters.begin(value))
            {
                result.failure = d3d11_runtime_preset_failure::invalid_field;
                result.line = line_number;
                return result;
            }
        }
        else if (key == "action")
        {
            if (!clusters.can_append(actions_.size()))
            {
                result.failure = d3d11_runtime_preset_failure::action_capacity;
                result.line = line_number;
                return result;
            }
            if (!parse_action(value, actions_[action_count_]))
            {
                result.failure = d3d11_runtime_preset_failure::unsupported_action;
                result.line = line_number;
                return result;
            }
            actions_[action_count_].cluster_index = static_cast<std::uint8_t>(clusters.active());
            clusters.append();
        }
        else if (key == "match")
        {
            if (action_count_ == 0 ||
                actions_[action_count_ - 1].cluster_index != clusters.active() ||
                !parse_relation_match(value, actions_[action_count_ - 1]))
            {
                result.failure = d3d11_runtime_preset_failure::invalid_field;
                result.line = line_number;
                return result;
            }
        }
        else
        {
            result.failure = d3d11_runtime_preset_failure::invalid_field;
            result.line = line_number;
            return result;
        }
    }
    const auto line_number = fields.line();
    if (fields.failure() != d3d11_runtime_preset_failure::none)
    {
        result.failure = fields.failure();
        result.line = line_number;
        return result;
    }

    bool saw_a_role = false;
    bool saw_b_role_at_capture = false;
    runtime_preset_boundaries boundaries;
    const bool valid_topology = clusters.resolve(declared_count, feature_start_cluster_,
        feature_end_cluster_, capture_a_cluster_, capture_b_cluster_, capture_b_resource_cluster_, boundaries);
    if (valid_topology)
    {
        feature_start_index_ = boundaries.feature_start;
        feature_end_index_ = boundaries.feature_end;
        capture_a_index_ = boundaries.capture_a;
        capture_b_index_ = boundaries.capture_b;
    }
    for (std::size_t index = 0; index < action_count_; ++index)
    {
        const d3d11_runtime_token &token = actions_[index];
        if (token.bind_role == d3d11_runtime_resource_role::capture_a && index <= capture_a_index_)
            saw_a_role = true;
        if (token.bind_role == d3d11_runtime_resource_role::capture_b && index == capture_b_index_)
            saw_b_role_at_capture = true;
    }

    if (!fields.declarations_valid() || !saw_count || !selection.complete(true) || !valid_topology ||
        !saw_a_role || !saw_b_role_at_capture)
    {
        reset();
        result.failure = d3d11_runtime_preset_failure::inconsistent_action_count;
        result.line = line_number;
        return result;
    }

    const auto metadata_check = metadata_.validate(
        schema_version_, environment, result.requires_environment_gate);
    if (metadata_check != runtime_preset_metadata_validation::accepted)
    {
        reset();
        result.failure = metadata_check == runtime_preset_metadata_validation::incomplete
            ? d3d11_runtime_preset_failure::incomplete_metadata
            : d3d11_runtime_preset_failure::environment_mismatch;
        result.line = line_number;
        return result;
    }

    loaded_ = true;
    result.loaded = true;
    return result;
}

void d3d11_runtime_preset::reset() noexcept
{
    actions_.fill({});
    action_count_ = 0;
    cluster_count_ = 0;
    cluster_first_.fill(std::numeric_limits<std::size_t>::max());
    cluster_last_.fill(std::numeric_limits<std::size_t>::max());
    feature_start_cluster_ = 0;
    feature_end_cluster_ = 0;
    capture_a_cluster_ = 0;
    capture_b_cluster_ = 0;
    capture_b_resource_cluster_ = 0;
    feature_start_index_ = 0;
    feature_end_index_ = 0;
    capture_a_index_ = 0;
    capture_b_index_ = 0;
    schema_version_ = 0;
    metadata_.reset();
    loaded_ = false;
    scores_live_occurrences_ = false;
}

const d3d11_runtime_token *d3d11_runtime_preset::token(std::size_t index) const noexcept
{
    return loaded_ && index < action_count_ ? &actions_[index] : nullptr;
}

bool d3d11_runtime_preset::is_cluster_start(std::size_t index) const noexcept
{
    return loaded_ && index < action_count_ &&
        cluster_first_[actions_[index].cluster_index] == index;
}

bool d3d11_runtime_preset::matches(
    std::size_t index,
    d3d11_runtime_action_kind kind,
    std::span<const std::uint64_t> values,
    runtime_candidate_score *preferred_score) const noexcept
{
    const d3d11_runtime_token *expected = token(index);
    if (expected == nullptr || !kind_matches(index, kind) ||
        (expected->value_count != values.size() &&
            !(kind == d3d11_runtime_action_kind::cs_shader &&
                expected->value_count == 2 && values.size() == 3)))
        return false;
    const bool relation = expected->match_mode == runtime_value_match_mode::relation;
    return match_runtime_values(values,
        relation ? expected->required_value_mask : expected->value_mask,
        relation ? expected->preferred_value_mask : 0,
        [&](std::size_t field) noexcept { return expected->values[field]; },
        [&](std::size_t field, std::uint64_t reference, std::uint64_t actual) noexcept -> std::uint32_t {
            // DX11 SRV/UAV bind evidence is slot,count,present,width,height,
            // format,BindFlags. All similarity policies are shared with DX12.
            if (expected->value_count != 7)
                return 0;
            using namespace runtime_resource_similarity;
            if (field == 3 || field == 4)
                return resolution_relation_similarity(expected->values[3], expected->values[4], values[3], values[4]);
            if (field == 5)
                return format_similarity(reference, actual);
            if (field == 6)
                return flags_similarity(d3d11_resource_capabilities(reference), d3d11_resource_capabilities(actual));
            return 0;
        }, preferred_score);
}

runtime_candidate_score d3d11_runtime_preset::include_relation_score(std::size_t index,
    runtime_candidate_score score, bool relation_matches) const noexcept
{
    const auto *expected = token(index);
    if (expected != nullptr && expected->relation != d3d11_runtime_resource_relation::any &&
        expected->relation_mode == runtime_condition_mode::preferred)
    {
        score.maximum += 100;
        score.score += relation_matches ? 100U : 0U;
    }
    return score;
}

bool d3d11_runtime_preset::preferred_score_passes(std::size_t index,
    runtime_candidate_score score, bool relation_matches) const noexcept
{
    const auto *expected = token(index);
    return expected != nullptr && runtime_score_passes(
        include_relation_score(index, score, relation_matches), expected->minimum_score);
}

bool d3d11_runtime_preset::kind_matches(
    std::size_t index,
    d3d11_runtime_action_kind kind) const noexcept
{
    const d3d11_runtime_token *expected = token(index);
    if (expected == nullptr)
        return false;
    if (expected->kind == d3d11_runtime_action_kind::shader_resource)
    {
        return kind == d3d11_runtime_action_kind::cs_shader_resource ||
            kind == d3d11_runtime_action_kind::ps_shader_resource;
    }
    return expected->kind == kind;
}

} // namespace twinmeleon
