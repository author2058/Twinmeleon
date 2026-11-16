#include "reshade_capture_selector.hpp"

#include <algorithm>
#include <limits>
#include <sstream>

namespace
{
std::string technique_name(reshade::api::effect_runtime *runtime, reshade::api::effect_technique technique)
{
    std::size_t size = 0;
    runtime->get_technique_name(technique, nullptr, &size);
    if (size == 0)
        return {};

    std::string result(size, '\0');
    runtime->get_technique_name(technique, result.data(), &size);
    if (!result.empty() && result.back() == '\0')
        result.pop_back();
    return result;
}

std::string effect_name(reshade::api::effect_runtime *runtime, reshade::api::effect_technique technique)
{
    std::size_t size = 0;
    runtime->get_technique_effect_name(technique, nullptr, &size);
    if (size == 0)
        return {};

    std::string result(size, '\0');
    runtime->get_technique_effect_name(technique, result.data(), &size);
    if (!result.empty() && result.back() == '\0')
        result.pop_back();
    return result;
}

bool same_identity(const twinmeleon::reshade_capture_point &point, const twinmeleon::reshade_technique_entry &entry)
{
    return point.effect_name == entry.effect_name && point.technique_name == entry.technique_name;
}
} // namespace

namespace twinmeleon
{
void reshade_capture_selector::refresh(reshade::api::effect_runtime *runtime)
{
    techniques_.clear();
    refresh_requested_ = false;
    if (runtime == nullptr)
    {
        configuration_valid_ = false;
        status_ = "Effect runtime is unavailable. Full B safe mode is active.";
        return;
    }

    runtime->enumerate_techniques(nullptr, [this](reshade::api::effect_runtime *enumerated_runtime, reshade::api::effect_technique technique) {
        reshade_technique_entry entry;
        entry.handle = technique;
        entry.effect_name = effect_name(enumerated_runtime, technique);
        entry.technique_name = technique_name(enumerated_runtime, technique);
        entry.enabled = enumerated_runtime->get_technique_state(technique);
        entry.label = entry.technique_name + " [" + entry.effect_name + "]";
        if (!entry.enabled)
            entry.label += " (disabled)";
        techniques_.push_back(std::move(entry));
    });

    resolve_and_validate();
}

void reshade_capture_selector::request_refresh() noexcept
{
    refresh_requested_ = true;
}

bool reshade_capture_selector::refresh_requested() const noexcept
{
    return refresh_requested_;
}

const std::vector<reshade_technique_entry> &reshade_capture_selector::techniques() const noexcept
{
    return techniques_;
}

const reshade_capture_point &reshade_capture_selector::point_a() const noexcept
{
    return point_a_;
}

const reshade_capture_point &reshade_capture_selector::point_b() const noexcept
{
    return point_b_;
}

void reshade_capture_selector::select_a_before_all()
{
    point_a_ = {};
    resolve_and_validate();
}

void reshade_capture_selector::select_a_after(std::size_t technique_index)
{
    if (technique_index >= techniques_.size())
        return;

    const reshade_technique_entry &entry = techniques_[technique_index];
    point_a_ = { capture_point_kind::after_technique, entry.effect_name, entry.technique_name, entry.handle, entry.enabled };
    resolve_and_validate();
}

void reshade_capture_selector::select_b_after(std::size_t technique_index)
{
    if (technique_index >= techniques_.size())
        return;

    const reshade_technique_entry &entry = techniques_[technique_index];
    point_b_ = { capture_point_kind::after_technique, entry.effect_name, entry.technique_name, entry.handle, entry.enabled };
    resolve_and_validate();
}

void reshade_capture_selector::select_b_after_all()
{
    point_b_ = { capture_point_kind::after_all };
    resolve_and_validate();
}

void reshade_capture_selector::restore(
    capture_point_kind point_a_kind,
    const std::string &point_a_effect,
    const std::string &point_a_technique,
    capture_point_kind point_b_kind,
    const std::string &point_b_effect,
    const std::string &point_b_technique)
{
    if (point_a_kind != capture_point_kind::before_all && point_a_kind != capture_point_kind::after_technique)
        point_a_kind = capture_point_kind::before_all;
    if (point_b_kind != capture_point_kind::after_technique && point_b_kind != capture_point_kind::after_all)
        point_b_kind = capture_point_kind::after_all;

    point_a_ = { point_a_kind, point_a_effect, point_a_technique };
    point_b_ = { point_b_kind, point_b_effect, point_b_technique };
    resolve_and_validate();
}

bool reshade_capture_selector::configuration_valid() const noexcept
{
    return configuration_valid_;
}

const std::string &reshade_capture_selector::status() const noexcept
{
    return status_;
}

std::string reshade_capture_selector::point_a_label() const
{
    return point_label(point_a_, "Before all effects");
}

std::string reshade_capture_selector::point_b_label() const
{
    return point_label(point_b_, "After all effects");
}

bool reshade_capture_selector::capture_a_at_begin() const noexcept
{
    return point_a_.kind == capture_point_kind::before_all;
}

bool reshade_capture_selector::capture_b_at_finish() const noexcept
{
    return point_b_.kind == capture_point_kind::after_all;
}

bool reshade_capture_selector::matches_a(reshade::api::effect_technique technique) const noexcept
{
    return point_a_.kind == capture_point_kind::after_technique && point_a_.valid && point_a_.handle == technique;
}

bool reshade_capture_selector::matches_b(reshade::api::effect_technique technique) const noexcept
{
    return point_b_.kind == capture_point_kind::after_technique && point_b_.valid && point_b_.handle == technique;
}

void reshade_capture_selector::resolve_and_validate()
{
    const auto resolve = [this](reshade_capture_point &point) {
        if (point.kind != capture_point_kind::after_technique)
        {
            point.handle = {};
            point.valid = true;
            return;
        }

        const auto found = std::find_if(techniques_.begin(), techniques_.end(), [&point](const reshade_technique_entry &entry) {
            return same_identity(point, entry);
        });
        if (found == techniques_.end())
        {
            point.handle = {};
            point.valid = false;
            return;
        }

        point.handle = found->handle;
        point.valid = found->enabled;
    };

    resolve(point_a_);
    resolve(point_b_);

    configuration_valid_ = false;
    if (!point_a_.valid)
    {
        status_ = "A capture point is missing or disabled. Full B safe mode is active.";
        return;
    }
    if (!point_b_.valid)
    {
        status_ = "B capture point is missing or disabled. Full B safe mode is active.";
        return;
    }

    const auto position = [this](const reshade_capture_point &point, std::size_t special_position) {
        if (point.kind != capture_point_kind::after_technique)
            return special_position;
        const auto found = std::find_if(techniques_.begin(), techniques_.end(), [&point](const reshade_technique_entry &entry) {
            return same_identity(point, entry);
        });
        return found == techniques_.end() ? std::numeric_limits<std::size_t>::max() : static_cast<std::size_t>(found - techniques_.begin());
    };

    const std::size_t a_position = point_a_.kind == capture_point_kind::before_all
        ? 0
        : position(point_a_, 0) + 1;
    const std::size_t b_position = point_b_.kind == capture_point_kind::after_all
        ? techniques_.size() + 1
        : position(point_b_, techniques_.size()) + 1;
    if (a_position >= b_position)
    {
        status_ = "B must execute after A. Full B safe mode is active.";
        return;
    }

    configuration_valid_ = true;
    status_ = "Ready: " + point_a_label() + " -> " + point_b_label();
}

std::string reshade_capture_selector::point_label(const reshade_capture_point &point, const char *special_label)
{
    if (point.kind != capture_point_kind::after_technique)
        return special_label;

    std::string result = "After " + point.technique_name + " [" + point.effect_name + "]";
    if (!point.valid)
        result += " (invalid)";
    return result;
}
} // namespace twinmeleon
