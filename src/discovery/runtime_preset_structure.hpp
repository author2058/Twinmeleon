#pragma once

#include "numeric_text.hpp"
#include "preset_text_file.hpp"
#include "runtime_preset_metadata.hpp"

#include <cstdint>
#include <limits>
#include <span>
#include <string_view>

namespace twinmeleon
{
// Only the envelope is common: callers still decode their API's action grammar
// and retain their own diagnostic enum. No matching/scoring policy lives here.
template <typename Failure>
class runtime_preset_fields
{
public:
    runtime_preset_fields(std::string_view content, std::string_view header_v2,
        std::string_view header_v3, std::string_view api,
        runtime_preset_metadata &metadata, bool &live_score) noexcept
        : content_(content), api_(api), metadata_(metadata), live_score_(live_score)
    {
        if (content.starts_with("\xEF\xBB\xBF"))
        {
            failure_ = Failure::invalid_utf8_bom;
            return;
        }
        const auto header = take_line();
        if (header == header_v2)
            schema_version_ = 2;
        else if (header == header_v3)
            schema_version_ = 3;
        else
            failure_ = Failure::invalid_header;
    }

    [[nodiscard]] bool next(std::string_view &key, std::string_view &value) noexcept
    {
        while (failure_ == Failure::none && position_ != no_position)
        {
            const auto line = take_line();
            if (line.empty())
                continue;
            const auto equals = line.find('=');
            if (equals == std::string_view::npos)
            {
                failure_ = Failure::invalid_field;
                return false;
            }
            key = line.substr(0, equals);
            value = line.substr(equals + 1);
            // Preserve last-declaration-wins and final (not immediate) rejection.
            if (key == "schema")
                saw_schema_ = value == (schema_version_ == 3 ? "3" : "2");
            else if (key == "api")
                saw_api_ = value == api_;
            else if (key == "occurrence_selection")
            {
                if (saw_occurrence_ || value != "live_score")
                {
                    failure_ = Failure::invalid_field;
                    return false;
                }
                saw_occurrence_ = true;
                live_score_ = true;
            }
            else
            {
                bool handled = false;
                if (!metadata_.parse_field(key, value, handled))
                {
                    failure_ = Failure::invalid_field;
                    return false;
                }
                if (!handled)
                    return true;
            }
        }
        return false;
    }

    Failure failure() const noexcept { return failure_; }
    std::uint32_t line() const noexcept { return line_; }
    std::uint32_t schema_version() const noexcept { return schema_version_; }
    bool declarations_valid() const noexcept { return saw_schema_ && saw_api_; }

private:
    std::string_view take_line() noexcept
    {
        const auto newline = content_.find('\n', position_);
        const auto end = newline == std::string_view::npos ? content_.size() : newline;
        const auto line = trim_line_cr(content_.substr(position_, end - position_));
        position_ = newline == std::string_view::npos ? no_position : newline + 1;
        ++line_;
        return line;
    }

    static constexpr auto no_position = std::numeric_limits<std::size_t>::max();
    std::string_view content_;
    std::string_view api_;
    runtime_preset_metadata &metadata_;
    bool &live_score_;
    std::size_t position_ = 0;
    std::uint32_t line_ = 0;
    std::uint32_t schema_version_ = 0;
    Failure failure_ = Failure::none;
    bool saw_schema_ = false;
    bool saw_api_ = false;
    bool saw_occurrence_ = false;
};

struct runtime_preset_boundaries
{
    std::size_t feature_start = 0;
    std::size_t feature_end = 0;
    std::size_t capture_a = 0;
    std::size_t capture_b = 0;
};

enum class runtime_preset_field_status { unhandled, accepted, invalid };

// Both schemas declare the same cluster boundaries. Only whether B's resource
// declaration is mandatory remains a caller policy (DX11 yes, DX12 no).
class runtime_preset_cluster_selection
{
public:
    runtime_preset_cluster_selection(std::size_t &start, std::size_t &end,
        std::size_t &a, std::size_t &b, std::size_t &b_resource) noexcept
        : start_(start), end_(end), a_(a), b_(b), b_resource_(b_resource) {}

    runtime_preset_field_status parse(std::string_view key, std::string_view value,
        std::size_t maximum) noexcept
    {
        std::size_t *target = nullptr;
        bool *seen = nullptr;
        std::string_view prefix;
        if (key == "feature_start_cluster")
        { target = &start_; seen = &saw_start_; }
        else if (key == "feature_end_cluster")
        { target = &end_; seen = &saw_end_; }
        else if (key == "capture_a")
        { target = &a_; seen = &saw_a_; prefix = "before_cluster,"; }
        else if (key == "capture_b")
        { target = &b_; seen = &saw_b_; prefix = "after_cluster,"; }
        else if (key == "capture_b_resource")
        { target = &b_resource_; seen = &saw_b_resource_; prefix = "at_cluster,"; }
        else
            return runtime_preset_field_status::unhandled;

        // Feature declarations historically fail final consistency validation;
        // malformed prefixed capture declarations fail at their own line.
        if (prefix.empty())
        {
            *seen = parse_bounded_size(value, maximum, *target);
            return runtime_preset_field_status::accepted;
        }
        if (!parse_prefixed_bounded_size(value, prefix, maximum, *target))
            return runtime_preset_field_status::invalid;
        *seen = true;
        return runtime_preset_field_status::accepted;
    }

    bool complete(bool require_b_resource) const noexcept
    {
        return saw_start_ && saw_end_ && saw_a_ && saw_b_ &&
            (!require_b_resource || saw_b_resource_);
    }

    bool has_b_resource() const noexcept { return saw_b_resource_; }

private:
    std::size_t &start_, &end_, &a_, &b_, &b_resource_;
    bool saw_start_ = false, saw_end_ = false, saw_a_ = false, saw_b_ = false;
    bool saw_b_resource_ = false;
};

// References the loader's existing storage; no second topology or persistent
// state. Clusters remain discrete: this helper never creates a gap connection.
class runtime_preset_clusters
{
public:
    runtime_preset_clusters(std::span<std::size_t> first, std::span<std::size_t> last,
        std::size_t &cluster_count, std::size_t &action_count) noexcept
        : first_(first), last_(last), cluster_count_(cluster_count), action_count_(action_count)
    {
    }

    [[nodiscard]] bool begin(std::string_view text) noexcept
    {
        std::size_t index = 0;
        if (!parse_bounded_size(text, first_.size(), index) || index != cluster_count_ ||
            index >= first_.size() || index >= last_.size() ||
            (active_ != no_cluster && first_[active_] == action_count_))
            return false;
        active_ = index;
        first_[index] = action_count_;
        last_[index] = action_count_;
        ++cluster_count_;
        return true;
    }

    [[nodiscard]] bool can_append(std::size_t capacity) const noexcept
    {
        return active_ != no_cluster && action_count_ < capacity;
    }

    std::size_t active() const noexcept { return active_; }

    void append() noexcept
    {
        last_[active_] = action_count_++;
    }

    [[nodiscard]] bool resolve(std::size_t declared_count, std::size_t feature_start,
        std::size_t feature_end, std::size_t capture_a, std::size_t capture_b,
        std::size_t b_resource, runtime_preset_boundaries &out) const noexcept
    {
        // Bounds precede every array lookup, including an authored B resource.
        // These are grammar/storage contracts, not resource similarity gates.
        if (cluster_count_ == 0 || active_ == no_cluster ||
            first_[active_] >= action_count_ || declared_count != action_count_ ||
            feature_start >= cluster_count_ || feature_end >= cluster_count_ ||
            capture_a >= cluster_count_ || capture_b >= cluster_count_ ||
            b_resource >= cluster_count_ || feature_start > feature_end ||
            capture_a != feature_start || capture_b != feature_end ||
            b_resource < capture_b || b_resource + 1 != cluster_count_)
            return false;
        out = {first_[feature_start], last_[feature_end], first_[capture_a], last_[b_resource]};
        return out.capture_a <= out.capture_b && out.capture_b + 1 == action_count_;
    }

private:
    static constexpr auto no_cluster = std::numeric_limits<std::size_t>::max();
    std::span<std::size_t> first_;
    std::span<std::size_t> last_;
    std::size_t &cluster_count_;
    std::size_t &action_count_;
    std::size_t active_ = no_cluster;
};
} // namespace twinmeleon
