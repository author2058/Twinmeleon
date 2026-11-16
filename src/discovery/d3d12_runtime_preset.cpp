#include "d3d12_runtime_preset.hpp"
#include "numeric_text.hpp"
#include "preset_text_file.hpp"
#include "runtime_preset_structure.hpp"
#include "runtime_resource_similarity.hpp"
#include "runtime_token_scoring.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <dxgiformat.h>
#include <limits>
#include <string>
#include <string_view>

namespace twinmeleon
{
namespace
{
// Share primitive text/range parsing with D3D11, but keep this token grammar:
// DX12 Presets carry descriptor roots, barrier relations and live-score
// conditions that have no equivalent D3D11 immediate-context action.
constexpr std::string_view magic_v2 = "TWINMELEON_D3D12_AB_PRESET_V2";
constexpr std::string_view magic_v3 = "TWINMELEON_D3D12_AB_PRESET_V3";
constexpr std::string_view compatible_transition_selector =
    "largest_compatible_transition_before_first_action,";

using runtime_resource_similarity::format_similarity;
using runtime_resource_similarity::flags_similarity;
using runtime_resource_similarity::resolution_relation_similarity;

bool resource_signature_relative_index(
    d3d12_runtime_action_kind kind,
    std::size_t value_index,
    std::size_t value_count,
    std::size_t &relative_index) noexcept
{
    std::size_t offset = 0;
    if (kind == d3d12_runtime_action_kind::copy_resource && value_index >= 7)
        offset = 7;
    else if (kind != d3d12_runtime_action_kind::transition_barrier &&
        kind != d3d12_runtime_action_kind::uav_barrier &&
        kind != d3d12_runtime_action_kind::clear_uav_uint &&
        kind != d3d12_runtime_action_kind::clear_uav_float &&
        kind != d3d12_runtime_action_kind::copy_resource)
        return false;
    if (value_index < offset || value_index >= offset + 7 || offset + 7 > value_count)
        return false;
    relative_index = value_index - offset;
    return true;
}

bool parse_relation_match(std::string_view text, d3d12_runtime_token &token) noexcept
{
    constexpr std::string_view prefix = "relation";
    if (!text.starts_with(prefix) ||
        (text.size() != prefix.size() && text[prefix.size()] != '|'))
    {
        return false;
    }

    token.match_mode = d3d12_runtime_match_mode::relation;
    token.resource_role = d3d12_runtime_token::no_resource_role;
    token.resource_role_mode = runtime_condition_mode::off;
    token.required_value_mask = 0;
    token.preferred_value_mask = 0;
    token.minimum_score = 0;
    token.uav_root = UINT32_MAX;
    token.uav_offset = 0;
    bool saw_minimum_score = false;
    text.remove_prefix(prefix.size());
    while (!text.empty())
    {
        if (text.front() != '|')
            return false;
        text.remove_prefix(1);
        const std::size_t separator = text.find('|');
        const std::string_view field = text.substr(0, separator);
        bool common_field = false;
        if (!parse_runtime_score_field(field, token.value_count, token.required_value_mask,
                token.preferred_value_mask, token.minimum_score, saw_minimum_score, common_field))
            return false;
        if (common_field)
        {
            // Common score fields are decoded once for both graphics APIs.
        }
        else if (field.starts_with("resource=R") || field.starts_with("preferred_resource=R"))
        {
            const bool preferred = field.starts_with("preferred_resource=R");
            std::size_t role = 0;
            const std::size_t prefix_size = preferred ? 20 : 10;
            if (token.resource_role_mode != runtime_condition_mode::off ||
                !parse_bounded_size(field.substr(prefix_size), d3d12_runtime_preset::maximum_actions, role) || role >= 16)
                return false;
            token.resource_role = static_cast<std::uint8_t>(role);
            token.resource_role_mode = preferred
                ? runtime_condition_mode::preferred
                : runtime_condition_mode::required;
        }
        else if (field.starts_with("uav=") || field.starts_with("srv="))
        {
            const auto coordinates = field.substr(4);
            const auto comma = coordinates.find(',');
            std::uint64_t root = 0, offset = 0;
            if (token.uav_root != UINT32_MAX || comma == std::string_view::npos ||
                token.kind != d3d12_runtime_action_kind::dispatch ||
                !parse_unsigned_decimal(coordinates.substr(0, comma), root) || root >= 64 ||
                !parse_unsigned_decimal(coordinates.substr(comma + 1), offset) || offset > UINT32_MAX)
                return false;
            token.uav_root = static_cast<std::uint32_t>(root);
            token.uav_offset = static_cast<std::uint32_t>(offset);
            token.descriptor_view_kind = field.starts_with("srv=") ? 2 : 3;
        }
        else
        {
            return false;
        }
        if (separator == std::string_view::npos)
            break;
        text.remove_prefix(separator);
    }
    if (token.uav_root != UINT32_MAX &&
        token.resource_role_mode != runtime_condition_mode::required)
        return false;
    return token.required_value_mask != 0 || token.preferred_value_mask != 0 ||
        token.resource_role_mode != runtime_condition_mode::off;
}

bool parse_condition(std::string_view text, d3d12_runtime_condition &condition) noexcept
{
    constexpr std::string_view kind = "upstream_resource_strictly_smaller";
    if (!text.starts_with(kind) ||
        (text.size() != kind.size() && text[kind.size()] != '|'))
    {
        return false;
    }

    condition = {};
    bool saw_mode = false;
    bool saw_cost = false;
    bool saw_weight = false;
    text.remove_prefix(kind.size());
    while (!text.empty())
    {
        if (text.front() != '|')
            return false;
        text.remove_prefix(1);
        const std::size_t separator = text.find('|');
        const std::string_view field = text.substr(0, separator);
        if (field.starts_with("mode="))
        {
            if (saw_mode)
                return false;
            const std::string_view value = field.substr(5);
            if (value == "off")
                condition.mode = runtime_condition_mode::off;
            else if (value == "preferred")
                condition.mode = runtime_condition_mode::preferred;
            else if (value == "required")
                condition.mode = runtime_condition_mode::required;
            else
                return false;
            saw_mode = true;
        }
        else if (field.starts_with("cost="))
        {
            if (saw_cost)
                return false;
            const std::string_view value = field.substr(5);
            if (value == "structure")
                condition.cost = d3d12_runtime_condition_cost::structure;
            else if (value == "resource_metadata")
                condition.cost = d3d12_runtime_condition_cost::resource_metadata;
            else if (value == "creation_metadata")
                condition.cost = d3d12_runtime_condition_cost::creation_metadata;
            else if (value == "fine_identity")
                condition.cost = d3d12_runtime_condition_cost::fine_identity;
            else if (value == "visual_probe")
                condition.cost = d3d12_runtime_condition_cost::visual_probe;
            else
                return false;
            saw_cost = true;
        }
        else if (field.starts_with("weight="))
        {
            if (saw_weight)
                return false;
            std::uint64_t weight = 0;
            if (!parse_unsigned_decimal(field.substr(7), weight) || weight == 0 || weight > 100)
                return false;
            condition.weight = static_cast<std::uint32_t>(weight);
            saw_weight = true;
        }
        else
        {
            return false;
        }
        if (separator == std::string_view::npos)
            break;
        text.remove_prefix(separator);
    }
    return saw_mode && saw_cost && saw_weight;
}

bool parse_action_kind(std::string_view name, d3d12_runtime_action_kind &kind) noexcept
{
    if (name == "transition_barrier")
        kind = d3d12_runtime_action_kind::transition_barrier;
    else if (name == "set_descriptor_heaps")
        kind = d3d12_runtime_action_kind::set_descriptor_heaps;
    else if (name == "set_compute_root_signature")
        kind = d3d12_runtime_action_kind::set_compute_root_signature;
    else if (name == "set_pipeline_state")
        kind = d3d12_runtime_action_kind::set_pipeline_state;
    else if (name == "set_compute_root_descriptor_table")
        kind = d3d12_runtime_action_kind::set_compute_root_descriptor_table;
    else if (name == "set_compute_root_cbv")
        kind = d3d12_runtime_action_kind::set_compute_root_cbv;
    else if (name == "dispatch")
        kind = d3d12_runtime_action_kind::dispatch;
    else if (name == "uav_barrier")
        kind = d3d12_runtime_action_kind::uav_barrier;
    else if (name == "copy_resource")
        kind = d3d12_runtime_action_kind::copy_resource;
    else if (name == "clear_uav_uint")
        kind = d3d12_runtime_action_kind::clear_uav_uint;
    else if (name == "clear_uav_float")
        kind = d3d12_runtime_action_kind::clear_uav_float;
    else if (name == "draw_indexed_instanced")
        kind = d3d12_runtime_action_kind::draw_indexed_instanced;
    else
        return false;
    return true;
}

bool parse_action(std::string_view text, d3d12_runtime_token &token) noexcept
{
    const std::size_t separator = text.find('|');
    if (separator == std::string_view::npos ||
        !parse_action_kind(text.substr(0, separator), token.kind))
    {
        return false;
    }

    // DX12 matching masks are declared separately; '*' is not action syntax.
    return parse_csv_fields(text.substr(separator + 1), token.values.size(), token.value_count,
        [&](std::string_view field, std::size_t index) noexcept {
            return parse_unsigned_decimal(field, token.values[index]);
        });
}

} // namespace

d3d12_runtime_preset_load_result d3d12_runtime_preset::load(
    const wchar_t *path,
    const runtime_preset_environment *environment) noexcept
{
    reset();
    d3d12_runtime_preset_load_result result;
    std::string content;
    if (!read_preset_text(path, content))
    {
        result.failure = d3d12_runtime_preset_failure::file_not_found;
        return result;
    }
    return load_content(content, environment);
}

d3d12_runtime_preset_load_result d3d12_runtime_preset::load_content(
    std::string_view content,
    const runtime_preset_environment *environment) noexcept
{
    reset();
    d3d12_runtime_preset_load_result result;
    runtime_preset_fields<d3d12_runtime_preset_failure> fields(
        content, magic_v2, magic_v3, "d3d12", metadata_, scores_live_occurrences_);
    schema_version_ = fields.schema_version();
    result.schema_version = schema_version_;
    std::size_t declared_count = 0;
    bool saw_capture_a_resource = false;
    bool saw_capture_b_resource = false;
    bool saw_capture_a_selector = false;
    bool saw_surface_dimensions = false;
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
            result.failure = d3d12_runtime_preset_failure::invalid_field;
            result.line = line_number;
            return result;
        }
        if (cluster_field == runtime_preset_field_status::accepted)
            continue;
        if (key == "required_action_count")
        {
            if (!parse_bounded_size(value, maximum_actions, declared_count) || declared_count == 0)
            {
                result.failure = d3d12_runtime_preset_failure::invalid_field;
                result.line = line_number;
                return result;
            }
        }
        else if (key == "surface_dimensions")
        {
            if (saw_surface_dimensions || value != "present")
            {
                result.failure = d3d12_runtime_preset_failure::invalid_field;
                result.line = line_number;
                return result;
            }
            saw_surface_dimensions = true;
            surface_follows_present_ = true;
        }
        else if (key == "capture_a_resource_action" || key == "capture_b_resource_action")
        {
            auto &index = key == "capture_a_resource_action"
                ? capture_a_resource_index_ : capture_b_resource_index_;
            auto &seen = key == "capture_a_resource_action"
                ? saw_capture_a_resource : saw_capture_b_resource;
            if (!parse_bounded_size(value, maximum_actions, index))
            {
                result.failure = d3d12_runtime_preset_failure::invalid_field;
                result.line = line_number;
                return result;
            }
            seen = true;
        }
        else if (key == "capture_a_resource_selector")
        {
            std::size_t parsed = 0;
            if (!value.starts_with(compatible_transition_selector) ||
                !parse_bounded_size(value.substr(compatible_transition_selector.size()),
                    maximum_actions, parsed) ||
                parsed == 0 ||
                parsed > d3d12_runtime_preset::maximum_lookback_transitions)
            {
                result.failure = d3d12_runtime_preset_failure::invalid_field;
                result.line = line_number;
                return result;
            }
            capture_a_lookback_limit_ = parsed;
            saw_capture_a_selector = true;
        }
        else if (key == "condition")
        {
            if (condition_count_ >= conditions_.size() ||
                !parse_condition(value, conditions_[condition_count_]))
            {
                result.failure = d3d12_runtime_preset_failure::invalid_field;
                result.line = line_number;
                return result;
            }
            ++condition_count_;
        }
        else if (key == "cluster")
        {
            if (!clusters.begin(value))
            {
                result.failure = d3d12_runtime_preset_failure::invalid_field;
                result.line = line_number;
                return result;
            }
        }
        else if (key == "action")
        {
            if (!clusters.can_append(actions_.size()))
            {
                result.failure = d3d12_runtime_preset_failure::action_capacity;
                result.line = line_number;
                return result;
            }
            if (!parse_action(value, actions_[action_count_]))
            {
                result.failure = d3d12_runtime_preset_failure::unsupported_action;
                result.line = line_number;
                return result;
            }
            actions_[action_count_].cluster_index = static_cast<std::uint8_t>(clusters.active());
            clusters.append();
        }
        else if (key == "match")
        {
            if (action_count_ == 0 ||
                actions_[action_count_ - 1].match_mode != d3d12_runtime_match_mode::exact ||
                !parse_relation_match(value, actions_[action_count_ - 1]))
            {
                result.failure = d3d12_runtime_preset_failure::invalid_field;
                result.line = line_number;
                return result;
            }
        }
        else
        {
            result.failure = d3d12_runtime_preset_failure::invalid_field;
            result.line = line_number;
            return result;
        }
    }
    const auto line_number = fields.line();
    if (fields.failure() != d3d12_runtime_preset_failure::none)
    {
        result.failure = fields.failure();
        result.line = line_number;
        return result;
    }

    // DX12 permits omission of the B resource cluster; DX11's bind-role grammar
    // requires it. Defaults stay at the API boundary, not in shared topology.
    if (!selection.has_b_resource())
        capture_b_resource_cluster_ = capture_b_cluster_;
    runtime_preset_boundaries boundaries;
    const bool valid_topology = clusters.resolve(declared_count, feature_start_cluster_,
        feature_end_cluster_, capture_a_cluster_, capture_b_cluster_, capture_b_resource_cluster_, boundaries);
    if (valid_topology)
    {
        capture_a_index_ = boundaries.capture_a;
        feature_end_index_ = boundaries.feature_end;
        capture_b_index_ = boundaries.capture_b;
    }

    if (!saw_capture_a_resource && !saw_capture_a_selector)
        capture_a_resource_index_ = capture_a_index_;
    if (!saw_capture_b_resource)
        capture_b_resource_index_ = capture_b_index_;

    const auto capture_token_is_concrete = [&](std::size_t index) noexcept {
        return index < action_count_;
    };
    const bool valid_a_resource = saw_capture_a_selector
        ? !saw_capture_a_resource
        : capture_a_resource_index_ <= capture_a_index_ &&
            capture_a_resource_index_ < action_count_ &&
            capture_token_is_concrete(capture_a_resource_index_);
    if (!fields.declarations_valid() || !selection.complete(false) || !valid_topology ||
        !valid_a_resource ||
        (selection.has_b_resource() &&
            capture_b_resource_index_ < cluster_first_[capture_b_resource_cluster_]) ||
        capture_b_resource_index_ > capture_b_index_ ||
        capture_b_resource_index_ >= action_count_ ||
        !capture_token_is_concrete(capture_a_index_) ||
        !capture_token_is_concrete(capture_b_index_) ||
        !capture_token_is_concrete(capture_b_resource_index_) ||
        (condition_count_ != 0 && !saw_capture_a_selector) ||
        (condition_count_ != 0 &&
            (actions_[capture_b_resource_index_].kind !=
                    d3d12_runtime_action_kind::transition_barrier ||
                actions_[capture_b_resource_index_].value_count < 7)))
    {
        reset();
        result.failure = d3d12_runtime_preset_failure::inconsistent_action_count;
        result.line = line_number;
        return result;
    }

    const auto metadata_check = metadata_.validate(
        schema_version_, environment, result.requires_environment_gate);
    if (metadata_check != runtime_preset_metadata_validation::accepted)
    {
        reset();
        result.failure = metadata_check == runtime_preset_metadata_validation::incomplete
            ? d3d12_runtime_preset_failure::incomplete_metadata
            : d3d12_runtime_preset_failure::environment_mismatch;
        result.line = line_number;
        return result;
    }

    loaded_ = true;
    result.loaded = true;
    return result;
}

bool d3d12_runtime_preset::derive_anchor_interval(
    std::size_t a_action,
    std::size_t b_action) noexcept
{
    return derive_anchor_interval(a_action, b_action, action_count_);
}

bool d3d12_runtime_preset::derive_anchor_interval(
    std::size_t a_action,
    std::size_t b_action,
    std::size_t shared_resource_action) noexcept
{
    const bool shared_resource = shared_resource_action != action_count_;
    if (!loaded_ || schema_version_ != 2 || condition_count_ != 0 ||
        a_action > b_action || b_action >= action_count_ ||
        (shared_resource && shared_resource_action > a_action))
    {
        return false;
    }
    const auto texture_barrier = [&](std::size_t index) noexcept {
        const d3d12_runtime_token &token = actions_[index];
        return (token.kind == d3d12_runtime_action_kind::transition_barrier ||
                   token.kind == d3d12_runtime_action_kind::uav_barrier) &&
            token.value_count >= 7 && token.values[0] == 3; // D3D12_RESOURCE_DIMENSION_TEXTURE2D
    };
    // The known output resource may be described before its final write. At
    // earlier B boundaries it has not yet appeared, so bind the local point.
    const std::size_t b_resource = shared_resource
        ? shared_resource_action
        : (capture_b_resource_index_ <= b_action ? capture_b_resource_index_ : b_action);
    if ((shared_resource && !texture_barrier(shared_resource_action)) ||
        (!shared_resource && (!texture_barrier(a_action) || !texture_barrier(b_action))) ||
        !texture_barrier(b_resource))
        return false;

    // Preserve the source program's independently observed clusters. Replacing
    // them with one continuous A..B range makes an inserted command inside a
    // formerly separate cluster reject the whole frame.
    std::array<std::size_t, maximum_clusters> starts = {};
    std::size_t count = 0;
    for (std::size_t index = 0; index <= b_action; ++index)
    {
        if (index == 0 || index == a_action || is_cluster_start(index))
        {
            if (count == starts.size())
                return false;
            starts[count++] = index;
        }
    }
    action_count_ = b_action + 1;
    cluster_count_ = count;
    for (std::size_t cluster = 0; cluster < count; ++cluster)
    {
        cluster_first_[cluster] = starts[cluster];
        cluster_last_[cluster] = cluster + 1 < count
            ? starts[cluster + 1] - 1
            : b_action;
        for (std::size_t index = cluster_first_[cluster]; index <= cluster_last_[cluster]; ++index)
            actions_[index].cluster_index = static_cast<std::uint8_t>(cluster);
    }
    feature_start_cluster_ = actions_[a_action].cluster_index;
    feature_end_cluster_ = actions_[b_action].cluster_index;
    capture_a_cluster_ = feature_start_cluster_;
    capture_b_cluster_ = feature_end_cluster_;
    capture_b_resource_cluster_ = actions_[b_resource].cluster_index;
    capture_a_index_ = a_action;
    capture_b_index_ = b_action;
    feature_end_index_ = b_action;
    capture_a_resource_index_ = shared_resource ? shared_resource_action : a_action;
    capture_b_resource_index_ = b_resource;
    capture_a_lookback_limit_ = 0;
    return true;
}

void d3d12_runtime_preset::reset() noexcept
{
    actions_.fill({});
    conditions_.fill({});
    action_count_ = 0;
    condition_count_ = 0;
    cluster_count_ = 0;
    cluster_first_.fill(std::numeric_limits<std::size_t>::max());
    cluster_last_.fill(std::numeric_limits<std::size_t>::max());
    feature_start_cluster_ = 0;
    feature_end_cluster_ = 0;
    capture_a_cluster_ = 0;
    capture_b_cluster_ = 0;
    capture_b_resource_cluster_ = 0;
    feature_end_index_ = 0;
    capture_a_index_ = 0;
    capture_b_index_ = 0;
    capture_a_resource_index_ = 0;
    capture_b_resource_index_ = 0;
    capture_a_lookback_limit_ = 0;
    schema_version_ = 0;
    surface_follows_present_ = false;
    scores_live_occurrences_ = false;
    metadata_.reset();
    loaded_ = false;
}

const d3d12_runtime_token *d3d12_runtime_preset::token(std::size_t index) const noexcept
{
    return loaded_ && index < action_count_ ? &actions_[index] : nullptr;
}

const d3d12_runtime_condition *d3d12_runtime_preset::condition(
    std::size_t index) const noexcept
{
    return loaded_ && index < condition_count_ ? &conditions_[index] : nullptr;
}

bool d3d12_runtime_preset::is_cluster_start(std::size_t index) const noexcept
{
    return loaded_ && index < action_count_ &&
        cluster_first_[actions_[index].cluster_index] == index;
}

bool d3d12_runtime_preset::matches(
    std::size_t index,
    d3d12_runtime_action_kind kind,
    std::span<const std::uint64_t> values,
    std::uint32_t present_width,
    std::uint32_t present_height,
    d3d12_runtime_preferred_score *preferred_score) const noexcept
{
    if (preferred_score != nullptr)
        *preferred_score = {};
    const d3d12_runtime_token *expected = token(index);
    if (expected == nullptr || expected->kind != kind || expected->value_count != values.size())
        return false;
    const d3d12_runtime_token *output = token(capture_b_resource_index_);
    if (surface_follows_present_ &&
        (present_width == 0 || present_height == 0 || output == nullptr ||
            output->value_count < 3 || output->values[1] == 0 || output->values[2] == 0))
        return false;

    const auto expected_value = [&](std::size_t value_index) noexcept {
        const std::uint64_t reference = expected->values[value_index];
        if (!surface_follows_present_)
            return reference;
        const bool texture_barrier = kind == d3d12_runtime_action_kind::transition_barrier ||
            kind == d3d12_runtime_action_kind::uav_barrier;
        if (texture_barrier && expected->value_count >= 3 &&
            (value_index == 1 || value_index == 2) &&
            reference == output->values[value_index])
            return value_index == 1 ? std::uint64_t{present_width} : std::uint64_t{present_height};
        if (kind == d3d12_runtime_action_kind::dispatch && value_index < 2 && reference != 0)
        {
            const std::uint64_t base = output->values[value_index + 1];
            // A group count is resolution-dependent only when the recorded
            // output size divides into an exact, integral dispatch tile.
            if (base <= UINT32_MAX && reference <= UINT32_MAX && base % reference == 0)
            {
                const std::uint64_t tile = base / reference;
                const std::uint64_t current = value_index == 0 ? present_width : present_height;
                return (current + tile - 1) / tile;
            }
        }
        return reference;
    };
    const bool relation = expected->match_mode == d3d12_runtime_match_mode::relation;
    return match_runtime_values(values,
        relation ? expected->required_value_mask : static_cast<std::uint16_t>((1U << values.size()) - 1U),
        relation ? expected->preferred_value_mask : 0, expected_value,
        [&](std::size_t index, std::uint64_t reference, std::uint64_t actual) noexcept -> std::uint32_t {
            // DX12 signatures put geometry at +1/+2, format at +5 and
            // resource-capability flags at +6. DX11 supplies its own layout.
            std::size_t relative = 0;
            if (!resource_signature_relative_index(kind, index, values.size(), relative))
                return 0;
            const auto offset = index - relative;
            if (relative == 1 || relative == 2)
                return resolution_relation_similarity(expected_value(offset + 1),
                    expected_value(offset + 2), values[offset + 1], values[offset + 2]);
            if (relative == 5)
                return format_similarity(reference, actual);
            if (relative == 6)
                return flags_similarity(reference, actual);
            return 0;
        }, preferred_score);
}

std::uint8_t d3d12_runtime_preset::resource_role(std::size_t index) const noexcept
{
    const d3d12_runtime_token *expected = token(index);
    return expected == nullptr ? d3d12_runtime_token::no_resource_role
                               : expected->resource_role;
}

runtime_condition_mode d3d12_runtime_preset::resource_role_mode(
    std::size_t index) const noexcept
{
    const d3d12_runtime_token *expected = token(index);
    return expected == nullptr ? runtime_condition_mode::off
                               : expected->resource_role_mode;
}

bool d3d12_runtime_preset::preferred_score_passes(
    std::size_t index,
    const d3d12_runtime_preferred_score &preferred_score,
    bool preferred_resource_matches) const noexcept
{
    const d3d12_runtime_token *expected = token(index);
    if (expected == nullptr)
        return false;
    const std::uint32_t role_maximum =
        expected->resource_role_mode == runtime_condition_mode::preferred ? 100U : 0U;
    const std::uint32_t maximum = preferred_score.maximum + role_maximum;
    const std::uint32_t matched = preferred_score.score +
        (role_maximum != 0 && preferred_resource_matches ? role_maximum : 0U);
    // Occurrence discovery is side-effect free; actual capture begins only after
    // a complete sequence has selected an occurrence. Do not manufacture a
    // hidden resource-metadata gate at capture boundaries. Presets may still
    // request an explicit aggregate threshold when evidence proves it invariant.
    return runtime_score_passes({matched, maximum}, expected->minimum_score);
}

}
