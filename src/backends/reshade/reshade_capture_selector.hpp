#pragma once

#include <reshade_api.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace twinmeleon
{
enum class capture_point_kind
{
    before_all,
    after_technique,
    after_all,
};

struct reshade_technique_entry
{
    reshade::api::effect_technique handle = {};
    std::string effect_name;
    std::string technique_name;
    std::string label;
    bool enabled = false;
};

struct reshade_capture_point
{
    capture_point_kind kind = capture_point_kind::before_all;
    std::string effect_name;
    std::string technique_name;
    reshade::api::effect_technique handle = {};
    bool valid = true;
};

class reshade_capture_selector
{
public:
    void refresh(reshade::api::effect_runtime *runtime);
    void request_refresh() noexcept;
    bool refresh_requested() const noexcept;

    const std::vector<reshade_technique_entry> &techniques() const noexcept;
    const reshade_capture_point &point_a() const noexcept;
    const reshade_capture_point &point_b() const noexcept;

    void select_a_before_all();
    void select_a_after(std::size_t technique_index);
    void select_b_after(std::size_t technique_index);
    void select_b_after_all();
    void restore(
        capture_point_kind point_a_kind,
        const std::string &point_a_effect,
        const std::string &point_a_technique,
        capture_point_kind point_b_kind,
        const std::string &point_b_effect,
        const std::string &point_b_technique);

    bool configuration_valid() const noexcept;
    const std::string &status() const noexcept;
    std::string point_a_label() const;
    std::string point_b_label() const;

    bool capture_a_at_begin() const noexcept;
    bool capture_b_at_finish() const noexcept;
    bool matches_a(reshade::api::effect_technique technique) const noexcept;
    bool matches_b(reshade::api::effect_technique technique) const noexcept;

private:
    void resolve_and_validate();
    static std::string point_label(const reshade_capture_point &point, const char *special_label);

    std::vector<reshade_technique_entry> techniques_;
    reshade_capture_point point_a_ = {};
    reshade_capture_point point_b_ = { capture_point_kind::after_all };
    std::string status_ = "Ready";
    bool configuration_valid_ = true;
    bool refresh_requested_ = true;
};
} // namespace twinmeleon
