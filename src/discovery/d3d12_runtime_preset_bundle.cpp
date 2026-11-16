#include "d3d12_runtime_preset_bundle.hpp"
#include "preset_text_file.hpp"

#include <charconv>
#include <limits>
#include <utility>

namespace twinmeleon
{
namespace
{
constexpr std::string_view bundle_magic = "TWINMELEON_D3D12_AB_PRESET_BUNDLE_V1";
constexpr std::size_t maximum_program_bytes = 256 * 1024;

bool parse_uint32(std::string_view text, std::uint32_t &value) noexcept
{
    std::uint64_t parsed = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed, 10);
    if (text.empty() || result.ec != std::errc() || result.ptr != text.data() + text.size() ||
        parsed > UINT32_MAX)
    {
        return false;
    }
    value = static_cast<std::uint32_t>(parsed);
    return true;
}

bool valid_identifier(std::string_view value) noexcept
{
    if (value.empty())
        return false;
    for (const char character : value)
    {
        const bool valid =
            (character >= 'a' && character <= 'z') ||
            (character >= 'A' && character <= 'Z') ||
            (character >= '0' && character <= '9') ||
            character == '.' || character == '_' || character == '-';
        if (!valid)
            return false;
    }
    return true;
}

bool normalize_sha256(std::string_view value, std::string &normalized)
{
    if (value.size() != 64)
        return false;
    normalized.clear();
    normalized.reserve(64);
    for (char character : value)
    {
        if (character >= 'A' && character <= 'F')
            character = static_cast<char>(character - 'A' + 'a');
        if (!((character >= '0' && character <= '9') ||
                (character >= 'a' && character <= 'f')))
        {
            return false;
        }
        normalized.push_back(character);
    }
    return true;
}

} // namespace

d3d12_runtime_bundle_load_result d3d12_runtime_preset_bundle::load(
    const wchar_t *path) noexcept
{
    reset();
    d3d12_runtime_bundle_load_result result;
    std::string content;
    if (!read_preset_text(path, content))
    {
        result.failure = d3d12_runtime_bundle_failure::file_not_found;
        return result;
    }
    return load_content(content);
}

d3d12_runtime_bundle_load_result d3d12_runtime_preset_bundle::load_content(
    std::string_view content) noexcept
{
    reset();
    d3d12_runtime_bundle_load_result result;
    if (content.size() >= 3 && static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB &&
        static_cast<unsigned char>(content[2]) == 0xBF)
    {
        result.failure = d3d12_runtime_bundle_failure::invalid_utf8_bom;
        return result;
    }

    bool saw_schema = false;
    bool saw_api = false;
    bool saw_candidate_count = false;
    bool saw_minimum_score = false;
    bool saw_minimum_margin = false;
    bool saw_minimum_consistent_observations = false;
    bool saw_candidate_set_hash = false;
    std::uint32_t declared_candidate_count = 0;
    std::string expected_candidate_set_hash;
    std::string active_program;
    std::array<bool, maximum_candidates> saw_candidate_score = {};
    std::array<bool, maximum_candidates> saw_candidate_coverage = {};
    std::array<bool, maximum_candidates> saw_candidate_program_hash = {};
    std::size_t active_candidate = maximum_candidates;
    std::size_t position = 0;
    std::uint32_t line_number = 0;
    while (position <= content.size())
    {
        const std::size_t newline = content.find('\n', position);
        const std::size_t end = newline == std::string_view::npos ? content.size() : newline;
        const std::string_view line = trim_line_cr(content.substr(position, end - position));
        ++line_number;
        if (line_number == 1)
        {
            if (line != bundle_magic)
            {
                result.failure = d3d12_runtime_bundle_failure::invalid_header;
                result.line = line_number;
                return result;
            }
        }
        else if (!line.empty())
        {
            const std::size_t equals = line.find('=');
            if (equals == std::string_view::npos)
            {
                result.failure = d3d12_runtime_bundle_failure::invalid_field;
                result.line = line_number;
                return result;
            }
            const std::string_view key = line.substr(0, equals);
            const std::string_view value = line.substr(equals + 1);
            if (key == "candidate_begin")
            {
                if (active_candidate != maximum_candidates ||
                    candidate_count_ >= maximum_candidates || !valid_identifier(value))
                {
                    result.failure = d3d12_runtime_bundle_failure::candidate_capacity;
                    result.line = line_number;
                    return result;
                }
                for (std::size_t index = 0; index < candidate_count_; ++index)
                {
                    if (candidates_[index].candidate_id == value)
                    {
                        result.failure = d3d12_runtime_bundle_failure::invalid_field;
                        result.line = line_number;
                        return result;
                    }
                }
                active_candidate = candidate_count_;
                candidates_[active_candidate].candidate_id.assign(value);
                active_program.clear();
            }
            else if (active_candidate != maximum_candidates)
            {
                d3d12_runtime_bundle_candidate &candidate = candidates_[active_candidate];
                if (key == "candidate_score")
                {
                    saw_candidate_score[active_candidate] =
                        !saw_candidate_score[active_candidate] &&
                        parse_uint32(value, candidate.score) && candidate.score <= 100;
                }
                else if (key == "candidate_validation_coverage")
                {
                    saw_candidate_coverage[active_candidate] =
                        !saw_candidate_coverage[active_candidate] && !value.empty();
                    candidate.validation_coverage.assign(value);
                }
                else if (key == "candidate_program_sha256")
                {
                    saw_candidate_program_hash[active_candidate] =
                        !saw_candidate_program_hash[active_candidate] &&
                        normalize_sha256(value, candidate.program_sha256);
                }
                else if (key == "candidate_program_line")
                {
                    if (active_program.size() + value.size() + 1 > maximum_program_bytes)
                    {
                        result.failure = d3d12_runtime_bundle_failure::candidate_capacity;
                        result.line = line_number;
                        return result;
                    }
                    active_program.append(value);
                    active_program.push_back('\n');
                }
                else if (key == "candidate_end")
                {
                    if (value != candidate.candidate_id ||
                        !saw_candidate_score[active_candidate] ||
                        !saw_candidate_coverage[active_candidate] ||
                        !saw_candidate_program_hash[active_candidate])
                    {
                        result.failure = d3d12_runtime_bundle_failure::incomplete_bundle;
                        result.line = line_number;
                        return result;
                    }
                    std::string actual_hash;
                    if (!sha256_utf8(active_program, actual_hash) ||
                        actual_hash != candidate.program_sha256)
                    {
                        result.failure = d3d12_runtime_bundle_failure::candidate_hash_mismatch;
                        result.line = line_number;
                        return result;
                    }
                    const d3d12_runtime_preset_load_result program_result =
                        candidate.program.load_content(active_program);
                    if (!program_result.loaded)
                    {
                        result.failure = d3d12_runtime_bundle_failure::candidate_program_invalid;
                        result.line = line_number;
                        return result;
                    }
                    candidate.program_text = std::move(active_program);
                    ++candidate_count_;
                    active_candidate = maximum_candidates;
                }
                else
                {
                    result.failure = d3d12_runtime_bundle_failure::invalid_field;
                    result.line = line_number;
                    return result;
                }
            }
            else if (key == "schema")
                saw_schema = value == "1";
            else if (key == "api")
                saw_api = value == "d3d12";
            else if (key == "selection_minimum_score")
            {
                saw_minimum_score = !saw_minimum_score &&
                    parse_uint32(value, minimum_score_) && minimum_score_ <= 100;
            }
            else if (key == "selection_minimum_margin")
            {
                saw_minimum_margin = !saw_minimum_margin &&
                    parse_uint32(value, minimum_margin_) && minimum_margin_ <= 100;
            }
            else if (key == "selection_minimum_consistent_observations")
            {
                saw_minimum_consistent_observations =
                    !saw_minimum_consistent_observations &&
                    parse_uint32(value, minimum_consistent_observations_) &&
                    minimum_consistent_observations_ >= 1 &&
                    minimum_consistent_observations_ <= 120;
            }
            else if (key == "candidate_count")
            {
                saw_candidate_count = !saw_candidate_count &&
                    parse_uint32(value, declared_candidate_count) && declared_candidate_count != 0;
            }
            else if (key == "required_candidate_set_sha256")
            {
                saw_candidate_set_hash = !saw_candidate_set_hash &&
                    normalize_sha256(value, expected_candidate_set_hash);
            }
            else
            {
                bool recognized = false;
                if (!metadata_.parse_field(key, value, recognized) || !recognized)
                {
                    result.failure = d3d12_runtime_bundle_failure::invalid_field;
                    result.line = line_number;
                    return result;
                }
            }
        }
        if (newline == std::string_view::npos)
            break;
        position = newline + 1;
    }

    const bool metadata_complete = !metadata_.preset_id().empty() &&
        metadata_.preset_version() != 0 && !metadata_.scope_label().empty() &&
        metadata_.scope_kind() == runtime_preset_scope_kind::technology &&
        metadata_.confidence() != runtime_preset_confidence::unspecified &&
        metadata_.capture_semantics() != runtime_capture_semantics::unspecified &&
        metadata_.capabilities() != runtime_capability_none &&
        !metadata_.verification().empty() && !metadata_.known_limitations().empty();
    if (active_candidate != maximum_candidates || !saw_schema || !saw_api ||
        !saw_candidate_count || !saw_minimum_score || !saw_minimum_margin ||
        !saw_minimum_consistent_observations ||
        !saw_candidate_set_hash || declared_candidate_count != candidate_count_ ||
        !metadata_complete)
    {
        result.failure = d3d12_runtime_bundle_failure::incomplete_bundle;
        result.line = line_number;
        return result;
    }

    std::string canonical = "[";
    for (std::size_t index = 0; index < candidate_count_; ++index)
    {
        const d3d12_runtime_bundle_candidate &candidate = candidates_[index];
        if (candidate.score < minimum_score_)
        {
            result.failure = d3d12_runtime_bundle_failure::incomplete_bundle;
            result.line = line_number;
            return result;
        }
        if (index != 0)
            canonical.push_back(',');
        canonical += "{\"candidate_id\":\"" + candidate.candidate_id +
            "\",\"program_sha256\":\"" + candidate.program_sha256 +
            "\",\"score\":" + std::to_string(candidate.score) + "}";
    }
    canonical.push_back(']');
    std::string actual_candidate_set_hash;
    if (!sha256_utf8(canonical, actual_candidate_set_hash) ||
        actual_candidate_set_hash != expected_candidate_set_hash)
    {
        result.failure = d3d12_runtime_bundle_failure::candidate_set_hash_mismatch;
        result.line = line_number;
        return result;
    }

    loaded_ = true;
    result.loaded = true;
    return result;
}

void d3d12_runtime_preset_bundle::reset() noexcept
{
    for (d3d12_runtime_bundle_candidate &candidate : candidates_)
        candidate = {};
    candidate_count_ = 0;
    minimum_score_ = 0;
    minimum_margin_ = 0;
    minimum_consistent_observations_ = 0;
    metadata_.reset();
    loaded_ = false;
}

const d3d12_runtime_bundle_candidate *d3d12_runtime_preset_bundle::candidate(
    std::size_t index) const noexcept
{
    return loaded_ && index < candidate_count_ ? &candidates_[index] : nullptr;
}
} // namespace twinmeleon
