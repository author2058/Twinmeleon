#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace twinmeleon
{
bool sha256_utf8(std::string_view value, std::string &hash) noexcept;

enum class runtime_preset_scope_kind : std::uint8_t
{
    legacy,
    technology,
    engine,
    game,
    game_version,
};

enum class runtime_preset_confidence : std::uint8_t
{
    unspecified,
    low,
    medium,
    high,
};

enum class runtime_capture_semantics : std::uint8_t
{
    unspecified,
    pre_downstream_pair,
    post_pipeline_pair,
};

enum runtime_preset_capability : std::uint32_t
{
    runtime_capability_none = 0,
    runtime_capability_full_a = 1U << 0U,
    runtime_capability_full_b = 1U << 1U,
    runtime_capability_wipe = 1U << 2U,
    runtime_capability_independent_audience_layout = 1U << 3U,
    runtime_capability_tool_ui_layer = 1U << 4U,
};

struct runtime_preset_environment
{
    std::string executable_sha256;

    bool valid() const noexcept;
    static runtime_preset_environment current_process() noexcept;
};

enum class runtime_preset_metadata_validation : std::uint8_t
{
    accepted,
    incomplete,
    environment_mismatch,
};

class runtime_preset_metadata
{
public:
    void reset() noexcept;

    bool parse_field(
        std::string_view key,
        std::string_view value,
        bool &recognized) noexcept;
    bool complete_for_schema3() const noexcept;
    bool requires_environment_gate() const noexcept;
    bool matches(const runtime_preset_environment &environment) const noexcept;

    runtime_preset_metadata_validation validate(std::uint32_t schema,
        const runtime_preset_environment *environment,
        bool &requires_gate) const noexcept
    {
        requires_gate = false;
        if (schema != 3)
            return runtime_preset_metadata_validation::accepted;
        if (!complete_for_schema3())
            return runtime_preset_metadata_validation::incomplete;
        requires_gate = requires_environment_gate();
        return environment != nullptr && !matches(*environment)
            ? runtime_preset_metadata_validation::environment_mismatch
            : runtime_preset_metadata_validation::accepted;
    }

    const std::string &preset_id() const noexcept { return preset_id_; }
    std::uint32_t preset_version() const noexcept { return preset_version_; }
    const std::string &scope_label() const noexcept { return scope_label_; }
    runtime_preset_scope_kind scope_kind() const noexcept { return scope_kind_; }
    const std::string &scope_executable_sha256() const noexcept
    {
        return scope_executable_sha256_;
    }
    runtime_preset_confidence confidence() const noexcept { return confidence_; }
    runtime_capture_semantics capture_semantics() const noexcept
    {
        return capture_semantics_;
    }
    std::uint32_t capabilities() const noexcept { return capabilities_; }
    const std::string &verification() const noexcept { return verification_; }
    const std::string &known_limitations() const noexcept { return known_limitations_; }
    const std::string &required_sequence_sha256() const noexcept
    {
        return required_sequence_sha256_;
    }
    const std::string &derived_from_preset_sha256() const noexcept
    {
        return derived_from_preset_sha256_;
    }
    const std::string &derived_from_template_candidate_id() const noexcept
    {
        return derived_from_template_candidate_id_;
    }
    const std::string &derived_from_binding_id() const noexcept
    {
        return derived_from_binding_id_;
    }
    const std::string &derived_from_trace_sha256() const noexcept
    {
        return derived_from_trace_sha256_;
    }

private:
    std::string preset_id_;
    std::uint32_t preset_version_ = 0;
    std::string scope_label_;
    runtime_preset_scope_kind scope_kind_ = runtime_preset_scope_kind::legacy;
    std::string scope_executable_sha256_;
    runtime_preset_confidence confidence_ = runtime_preset_confidence::unspecified;
    runtime_capture_semantics capture_semantics_ = runtime_capture_semantics::unspecified;
    std::uint32_t capabilities_ = runtime_capability_none;
    std::string verification_;
    std::string known_limitations_;
    std::string required_sequence_sha256_;
    std::string derived_from_preset_sha256_;
    std::string derived_from_template_candidate_id_;
    std::string derived_from_binding_id_;
    std::string derived_from_trace_sha256_;
    bool saw_capabilities_ = false;
};
} // namespace twinmeleon
