#pragma once

#include "resource_chain_candidates.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace twinmeleon
{
// API-specific input adapter for the shared resource-pass graph. D3D11 exposes
// mutable immediate-context bindings and implicit unbinds; unlike D3D12 it
// has no root-descriptor tables or explicit barriers to decode. Snapshotting
// the bindings at each execution supplies possible reads/writes to the same
// candidate and recurrence code, without duplicating those policies here.
// Replay needs neither pixel access nor a D3D11 runtime.
class d3d11_resource_chain_adapter
{
public:
    void observe(std::size_t action, std::string_view kind,
        std::span<const std::uint64_t> values)
    {
        if (kind == "initial_binding_snapshot")
        {
            cs_reads_.clear();
            ps_reads_.clear();
            graphics_reads_.clear();
            graphics_shader_hashes_.clear();
            cs_writes_.clear();
            om_uav_writes_.clear();
            om_writes_.clear();
            so_writes_.clear();
            cs_shader_hash_ = ps_shader_hash_ = 0;
            incomplete_ = false;
        }
        else if (kind == "cs_set_shader_resources" || kind == "ps_set_shader_resources")
        {
            auto &slots = kind == "cs_set_shader_resources" ? cs_reads_ : ps_reads_;
            observe_views(slots, values, 2);
        }
        else if (kind == "cs_set_unordered_access_views")
            observe_views(cs_writes_, values, 3);
        else if (kind == "om_set_unordered_access_views")
            observe_views(om_uav_writes_, values, 3);
        else if (kind == "graphics_shader_stage_resources" && values.size() >= 4)
            observe_views(graphics_reads_[values[0]], values.subspan(1), 2);
        else if (kind == "graphics_shader_stage" && values.size() >= 3)
            graphics_shader_hashes_[values[0]] = values[2];
        else if (kind == "stream_output_buffers" && !values.empty())
        {
            so_writes_.clear();
            if (values[0] > values.size() - 1)
                incomplete_ = true;
            else
                for (std::size_t index = 0; index < values[0]; ++index)
                    if (values[1 + index] != 0)
                        so_writes_.insert(values[1 + index]);
        }
        else if (kind == "cs_set_shader" && !values.empty())
        {
            compute_active_ = values[0] != 0;
            cs_shader_hash_ = values.size() >= 3 ? values[2] : 0;
        }
        else if (kind == "ps_set_shader" && values.size() >= 2)
            ps_shader_hash_ = values[1];
        else if (kind == "om_set_render_targets" && values.size() >= 2)
        {
            om_writes_.clear();
            const auto count = values[1];
            if (count > (values.size() - 2) / 2)
                incomplete_ = true;
            else
            {
                for (std::size_t index = 0; index < count; ++index)
                    if (values[2 + index * 2] != 0)
                        om_writes_.insert(values[2 + index * 2]);
                const auto depth_index = 2 + count * 2;
                if (values.size() >= depth_index + 2 && values[depth_index] != 0)
                {
                    const std::uint64_t flags = values.size() > depth_index + 2
                        ? values[depth_index + 2] : 0;
                    if ((flags & 3) != 3)
                        om_writes_.insert(values[depth_index]);
                }
            }
            if (values[0] > count)
                incomplete_ = true;
        }
        else if (kind == "om_set_render_targets_and_uavs" && values.size() >= 5)
        {
            om_writes_.clear();
            const auto rtv_count = values[1];
            const auto uav_count = values[4];
            if (rtv_count > (values.size() - 5) / 2)
            {
                incomplete_ = true;
                return;
            }
            const auto uav_start = 5 + rtv_count * 2 + 2;
            if (uav_start > values.size() ||
                uav_count > (values.size() - uav_start) / 3)
                incomplete_ = true;
            else
            {
                for (std::size_t index = 0; index < rtv_count; ++index)
                    if (values[5 + index * 2] != 0)
                        om_writes_.insert(values[5 + index * 2]);
                for (std::size_t index = 0; index < uav_count; ++index)
                    if (values[uav_start + index * 3] != 0)
                        om_writes_.insert(values[uav_start + index * 3]);
            }
            if (values[0] > rtv_count || values[3] > uav_count)
                incomplete_ = true;
        }
        else if (kind == "dispatch" || kind == "dispatch_indirect")
        {
            if (compute_active_)
                passes_.push_back({action, bound(cs_reads_), bound(cs_writes_),
                    !incomplete_, cs_shader_hash_});
        }
        else if (kind.starts_with("draw"))
        {
            auto reads = bound(ps_reads_);
            for (const auto &[stage, slots] : graphics_reads_)
            {
                (void)stage;
                const auto stage_reads = bound(slots);
                reads.insert(stage_reads.begin(), stage_reads.end());
            }
            auto writes = om_writes_;
            const auto uavs = bound(om_uav_writes_);
            writes.insert(uavs.begin(), uavs.end());
            writes.insert(so_writes_.begin(), so_writes_.end());
            std::uint64_t shader_hash = ps_shader_hash_;
            for (const auto &[stage, hash] : graphics_shader_hashes_)
                if (hash != 0)
                    shader_hash = (shader_hash ^ (hash + stage)) * 1099511628211ULL;
            passes_.push_back({action, std::move(reads), std::move(writes),
                !incomplete_, shader_hash});
        }
        else if (kind == "copy_resource" && values.size() >= 2)
            append_copy(action, values[1], values[0], true);
        else if (kind == "copy_buffer_region" && values.size() >= 5)
            append_copy(action, values[2], values[0], false);
        else if (kind == "copy_subresource_region" && values.size() >= 6)
            append_copy(action, values[5], values[0], false);
        else if (kind == "resolve_subresource" && values.size() >= 3)
            append_copy(action, values[2], values[0], false);
        else if (kind == "copy_structure_count" && values.size() >= 3)
            append_copy(action, values[2], values[0], false);
        else if ((kind == "clear_rtv" || kind == "clear_dsv" ||
            kind == "clear_uav_uint" || kind == "clear_uav_float" ||
            kind == "update_subresource" || kind == "update_buffer_region" ||
            kind == "mapped_write") &&
            !values.empty() && values[0] != 0)
            passes_.push_back({action, {}, {values[0]}, true, 0, kind.starts_with("clear_")});
        else if (kind == "generate_mips" && !values.empty() && values[0] != 0)
            passes_.push_back({action, {values[0]}, {values[0]}, true});
        else if (kind == "execute_command_list")
            incomplete_ = true; // Deferred-list contents are not in this stream.
    }

    [[nodiscard]] const std::vector<resource_chain_pass> &passes() const noexcept
    {
        return passes_;
    }

private:
    static std::set<std::uint64_t> bound(const std::map<std::uint64_t, std::uint64_t> &slots)
    {
        std::set<std::uint64_t> resources;
        for (const auto &[slot, resource] : slots)
        {
            (void)slot;
            if (resource != 0)
                resources.insert(resource);
        }
        return resources;
    }

    void observe_views(std::map<std::uint64_t, std::uint64_t> &slots,
        std::span<const std::uint64_t> values, std::size_t stride)
    {
        if (values.size() < 3 || values[2] > (values.size() - 3) / stride)
        {
            incomplete_ = true;
            return;
        }
        for (std::size_t index = 0; index < values[2]; ++index)
        {
            const auto slot = values[0] + index;
            const auto resource = values[3 + index * stride];
            if (resource == 0) slots.erase(slot);
            else slots[slot] = resource;
        }
        if (values[1] > values[2])
            incomplete_ = true; // The recorder truncated a multi-view bind.
    }

    void append_copy(std::size_t action, std::uint64_t source,
        std::uint64_t destination, bool complete)
    {
        if (source != 0 && destination != 0)
            passes_.push_back({action, {source}, {destination}, complete});
    }

    std::map<std::uint64_t, std::uint64_t> cs_reads_;
    std::map<std::uint64_t, std::uint64_t> cs_writes_;
    std::map<std::uint64_t, std::uint64_t> ps_reads_;
    std::map<std::uint64_t, std::map<std::uint64_t, std::uint64_t>> graphics_reads_;
    std::map<std::uint64_t, std::uint64_t> graphics_shader_hashes_;
    std::map<std::uint64_t, std::uint64_t> om_uav_writes_;
    std::set<std::uint64_t> om_writes_;
    std::set<std::uint64_t> so_writes_;
    std::vector<resource_chain_pass> passes_;
    bool compute_active_ = true; // Unknown until the first CS binding in a mid-frame capture.
    bool incomplete_ = true; // A mid-frame trace has no initial binding snapshot.
    std::uint64_t cs_shader_hash_ = 0;
    std::uint64_t ps_shader_hash_ = 0;
};
} // namespace twinmeleon
