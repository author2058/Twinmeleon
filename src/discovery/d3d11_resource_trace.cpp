#include "d3d11_resource_trace.hpp"
#include "d3d11_resource_chain_adapter.hpp"
#include "numeric_text.hpp"

#include <filesystem>
#include <fstream>
#include <span>
#include <string_view>
#include <string_view>

namespace twinmeleon
{
namespace
{
bool action(std::string_view line, std::size_t expected,
    std::string_view &kind, std::array<std::uint64_t, 32> &values,
    std::size_t &count)
{
    std::uint64_t index = 0, declared = 0;
    if (!line.starts_with("{\"type\":\"action\"") ||
        !trace_unsigned_field(line, "\"i\":", index) || index != expected ||
        !trace_unsigned_field(line, "\"n\":", declared) || declared > values.size())
        return false;
    constexpr std::string_view key = "\"kind\":\"";
    const auto begin = line.find(key);
    if (begin == std::string_view::npos)
        return false;
    const auto first = begin + key.size();
    const auto last = line.find('"', first);
    if (last == std::string_view::npos)
        return false;
    kind = line.substr(first, last - first);
    constexpr std::string_view values_key = "\"v\":[";
    const auto values_start = line.find(values_key, last);
    if (values_start == std::string_view::npos)
        return false;
    const auto values_end = line.find(']', values_start);
    if (values_end == std::string_view::npos)
        return false;
    auto text = line.substr(values_start + values_key.size(),
        values_end - values_start - values_key.size());
    std::size_t parsed_count = 0;
    if (!trace_unsigned_array(text, values, parsed_count))
        return false;
    // DX11 declares the exact value count; DX12's list records do not.
    if (parsed_count != declared)
        return false;
    count = static_cast<std::size_t>(declared);
    return true;
}
} // namespace

d3d11_resource_trace read_d3d11_resource_trace(const std::wstring &path)
{
    // Only the wire grammar remains API-specific: a D3D11 frame is an ordered
    // immediate-context event stream, while D3D12 captures submitted command
    // lists plus descriptor identities. Both feed resource_chain_pass and the
    // shared candidate/three-frame recurrence logic after decoding.
    d3d11_resource_trace result;
    std::ifstream input(std::filesystem::path(path), std::ios::binary);
    std::string line;
    std::uint64_t declared = 0;
    std::uint64_t dropped = 0;
    if (!input || !std::getline(input, line) ||
        line.starts_with("\xEF\xBB\xBF") ||
        line.find("\"api\":\"d3d11\"") == std::string::npos ||
        line.find("\"overflowed\":false") == std::string::npos ||
        line.find("\"coverage_incomplete\":true") != std::string::npos ||
        !trace_unsigned_field(line, "\"action_count\":", declared) || declared > 500000)
    {
        result.error = "D3D11 capture header is missing, overflowed or unsupported.";
        return result;
    }
    if (line.find("\"observer_events_dropped\":") != std::string::npos &&
        (!trace_unsigned_field(line, "\"observer_events_dropped\":", dropped) || dropped != 0))
    {
        result.error = "D3D11 capture dropped execution events; resource links are incomplete.";
        return result;
    }
    if (line.find("\"capture\":\"ON\"") != std::string::npos)
        result.capture_label = "ON";
    else if (line.find("\"capture\":\"OFF\"") != std::string::npos)
        result.capture_label = "OFF";
    else if (line.find("\"capture\":\"TROUBLESHOOT\"") != std::string::npos)
        result.capture_label = "TROUBLESHOOT";
    else
    {
        result.error = "D3D11 capture label is missing or unsupported.";
        return result;
    }
    if (line.find("\"sweep_id\":") != std::string::npos)
    {
        std::uint64_t frame = 0;
        if (!trace_unsigned_field(line, "\"sweep_id\":", result.sweep_id) ||
            !trace_unsigned_field(line, "\"sweep_frame\":", frame) || frame > UINT32_MAX)
        {
            result.error = "D3D11 sweep identity or frame index is invalid.";
            return result;
        }
        result.sweep_frame = static_cast<std::uint32_t>(frame);
    }
    if (line.find("\"frame_id\":") != std::string::npos &&
        !trace_unsigned_field(line, "\"frame_id\":", result.frame_id))
    {
        result.error = "D3D11 capture frame identity is invalid.";
        return result;
    }
    result.action_count = static_cast<std::size_t>(declared);
    d3d11_resource_chain_adapter adapter;
    const bool coverage_declared = line.find("\"coverage_incomplete\":false") !=
        std::string::npos;
    bool snapshot_available = false;
    bool inside_execution_snapshot = false;
    bool execution_seen = false;
    bool execution_snapshots_complete = true;
    for (std::size_t index = 0; index < result.action_count; ++index)
    {
        if (!std::getline(input, line))
        {
            result.error = "D3D11 capture ended before its declared action count.";
            return result;
        }
        std::string_view kind;
        std::array<std::uint64_t, 32> values = {};
        std::size_t count = 0;
        if (!action(line, index, kind, values, count))
        {
            result.error = "D3D11 capture contains an invalid action at index " +
                std::to_string(index) + ".";
            return result;
        }
        if (kind == "resource_definition" && count >= 7)
        {
            std::array<std::uint64_t, 6> shape = {};
            for (std::size_t position = 0; position < shape.size(); ++position)
                shape[position] = values[position + 1];
            result.resources[values[0]] = shape;
            if (count >= 11)
                result.resource_bind_flags[values[0]] = values[10];
        }
        if (kind == "present_target" && count == 1)
            result.present_resource = values[0];
        if (kind == "cs_set_shader_resources" ||
            kind == "ps_set_shader_resources" ||
            kind == "cs_set_unordered_access_views" ||
            kind == "om_set_render_targets" ||
            kind == "cs_set_shader" || kind == "ps_set_shader")
            result.bindings.push_back({index, std::string(kind), values, count,
                inside_execution_snapshot});
        if (kind == "execute_command_list")
        {
            result.error = "D3D11 deferred command-list contents are not observed.";
            return result;
        }
        if (kind == "initial_binding_snapshot")
        {
            snapshot_available = true;
            inside_execution_snapshot = true;
        }
        else if (kind == "dispatch" || kind == "dispatch_indirect" ||
            kind.starts_with("draw"))
        {
            execution_seen = true;
            execution_snapshots_complete &= snapshot_available;
            snapshot_available = false;
            inside_execution_snapshot = false;
        }
        adapter.observe(index, kind,
            std::span<const std::uint64_t>(values.data(), count));
    }
    if (!std::getline(input, line) ||
        line.find("\"complete\":true") == std::string::npos ||
        std::getline(input, line))
    {
        result.error = "D3D11 capture footer is missing or incomplete.";
        return result;
    }
    result.passes = adapter.passes();
    result.observation_complete = coverage_declared && execution_seen &&
        execution_snapshots_complete;
    return result;
}

d3d11_resource_sweep read_d3d11_resource_sweep(
    const std::wstring &directory, std::string_view label, std::uint64_t sweep_id)
{
    d3d11_resource_sweep result;
    if (directory.empty() || sweep_id == 0 ||
        (label != "ON" && label != "OFF"))
    {
        result.error = "D3D11 sweep directory, label or identity is invalid.";
        return result;
    }
    const std::wstring wide_label = label == "ON" ? L"ON" : L"OFF";
    for (std::size_t index = 0; index < result.frames.size(); ++index)
    {
        const std::wstring name = L"Twinmeleon.D3D11Probe." + wide_label +
            L".Sweep." + std::to_wstring(sweep_id) + L".Frame." +
            std::to_wstring(index) + L".jsonl";
        const auto path = (std::filesystem::path(directory) / name).wstring();
        auto &frame = result.frames[index];
        frame = read_d3d11_resource_trace(path);
        if (!frame.error.empty() || frame.capture_label != label ||
            frame.sweep_id != sweep_id || frame.sweep_frame != index ||
            frame.action_count == 0 || !frame.observation_complete || (index != 0 &&
                frame.frame_id != result.frames[index - 1].frame_id + 1))
        {
            result.error = "D3D11 sweep contains a missing, incomplete or mismatched frame " +
                std::to_string(index) + ".";
            return result;
        }
    }
    return result;
}
} // namespace twinmeleon
