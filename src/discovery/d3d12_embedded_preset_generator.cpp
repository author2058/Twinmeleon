#include "d3d12_embedded_preset_generator.hpp"
#include "d3d12_runtime_preset.hpp"
#include "resource_chain_candidates.hpp"
#include "resource_chain_recurrence.hpp"
#include "resource_chain_site_policy.hpp"
#include "numeric_text.hpp"
#include "runtime_resource_similarity.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <unordered_map>

namespace twinmeleon
{
namespace
{
namespace fs = std::filesystem;
constexpr std::uint64_t all_subresources = 0xFFFFFFFFULL;
constexpr std::uint64_t unordered_access = 8;
constexpr std::uint64_t shader_read = 64;
constexpr std::size_t maximum_trace_lines = 30000;
constexpr std::size_t maximum_list_files = 4096;

struct trace_action
{
    std::string op;
    std::array<std::uint64_t, 16> values = {};
    std::size_t count = 0;
    std::uint32_t seq = 0;
};

struct descriptor_candidate
{
    std::uint32_t parent = 0;
    std::uint32_t root = 0;
    std::uint32_t offset = 0;
    std::uint64_t identity = 0;
    std::uint32_t view = 0;
    bool in_declared_range = false;
    bool layout_complete = false;
    bool source_heap_unknown = false;
};

struct dispatch_use
{
    std::size_t action = 0;
    std::uint64_t shader_hash = 0;
    std::set<std::uint64_t> reads;
    std::set<std::uint64_t> writes;
    std::map<std::uint64_t, std::pair<std::uint32_t, std::uint32_t>> write_bindings;
    std::map<std::uint64_t, std::pair<std::uint32_t, std::uint32_t>> read_bindings;
    bool verified_ranges = false;
    bool has_declared_edges = false;
    bool source_heap_unknown = false;
};

struct trace_list
{
    std::vector<trace_action> actions;
    std::vector<descriptor_candidate> descriptors;
    std::unordered_map<std::uint64_t, std::array<std::uint64_t, 7>> resources;
    std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> identities;
    std::unordered_map<std::uint64_t, std::uint64_t> pipeline_sizes;
    std::unordered_map<std::uint64_t, std::uint64_t> pipeline_hashes;
    std::vector<dispatch_use> dispatches;
    std::uint32_t frame = 0;
};

struct shared_resource_definition
{
    std::uint64_t id = 0;
    std::array<std::uint64_t, 7> shape = {};
    bool ambiguous = false;
};

struct anchor
{
    std::uint32_t cluster = 0;
    std::uint32_t role = UINT32_MAX;
    std::size_t action = 0;
    std::uint32_t uav_root = UINT32_MAX;
    std::uint32_t uav_offset = 0;
    std::uint8_t descriptor_view_kind = 3;
};

struct chain_plan
{
    std::vector<anchor> anchors;
    std::string signature;
    std::string program;
    bool source_heap_unknown = false;
    bool output_version_uncertain = false;
    bool descriptor_evidence_incomplete = false;
    bool graphics_output_evidence = false;
    bool a_from_transition_lookback = false;
    int site_score = 0;
    resource_chain_surface output_surface;
};

bool set_capture_sites(const trace_list &trace, chain_plan &plan,
    std::uint64_t input, std::uint64_t output, std::size_t a, std::size_t b,
    std::size_t effect_begin, std::size_t output_begin, bool input_linked = true)
{
    const auto surface = [&](std::uint64_t resource) {
        const auto &shape = trace.resources.at(resource);
        return resource_chain_surface{shape[1], shape[2], shape[5], shape[6]};
    };
    resource_chain_site_scope scope;
    scope.effect_begin = effect_begin;
    scope.output_begin = output_begin;
    scope.output_resource = output;
    scope.output = surface(output);
    if (input_linked) scope.input_related.insert(input);
    scope.output_related.insert(output);
    // The descriptor/state compiler offers one encodable pair per graph
    // request. Its anchors cannot be cross-combined with another PSO/barrier
    // fingerprint. Selection and scoring still use the same policy as DX11;
    // unknown display ancestry is not invented from the output dimensions.
    bool limited = false;
    const auto pairs = pair_capture_sites({{a, a, input, surface(input)}},
        {{b, b, output, scope.output}}, scope, 1, limited);
    if (pairs.empty()) return false;
    plan.site_score = pairs.front().score;
    plan.output_surface = scope.output;
    return true;
}

bool parse_action(std::string_view line, trace_action &action)
{
    std::uint64_t seq = 0;
    if (!trace_unsigned_field(line, "\"seq\":", seq) || seq > UINT32_MAX)
        return false;
    action.seq = static_cast<std::uint32_t>(seq);
    constexpr std::string_view op_key = "\"op\":\"";
    const std::size_t op_start = line.find(op_key);
    if (op_start == std::string_view::npos)
        return false;
    const std::size_t op_begin = op_start + op_key.size();
    const std::size_t op_end = line.find('"', op_begin);
    if (op_end == std::string_view::npos || op_end - op_begin > 64)
        return false;
    action.op.assign(line.substr(op_begin, op_end - op_begin));
    constexpr std::string_view values_key = "\"v\":[";
    const std::size_t values_start = line.find(values_key, op_end);
    if (values_start == std::string_view::npos)
        return false;
    const std::size_t values_end = line.find(']', values_start + values_key.size());
    if (values_end == std::string_view::npos)
        return false;
    std::string_view values = line.substr(values_start + values_key.size(),
        values_end - values_start - values_key.size());
    return trace_unsigned_array(values, action.values, action.count);
}

bool read_trace(const fs::path &path, std::string_view label, std::uint64_t sweep,
    trace_list &trace, std::string &error)
{
    std::ifstream file(path, std::ios::binary);
    std::string line;
    if (!file || !std::getline(file, line))
    {
        error = "Could not read a captured list.";
        return false;
    }
    std::uint64_t captured_sweep = 0, frame = 0, declared_actions = 0;
    if (line.find("\"anchor\":\"generic_frame_list_batch\"") == std::string::npos ||
        line.find(std::string("\"capture\":\"") + std::string(label) + "\"") == std::string::npos ||
        line.find("\"submission_verified\":true") == std::string::npos ||
        !trace_unsigned_field(line, "\"sweep_id\":", captured_sweep) || captured_sweep != sweep ||
        !trace_unsigned_field(line, "\"sweep_repetition\":", frame) || frame >= 3 ||
        !trace_unsigned_field(line, "\"action_count\":", declared_actions) ||
        declared_actions > maximum_trace_lines)
    {
        error = "Captured list header or submission contract is invalid.";
        return false;
    }
    trace.frame = static_cast<std::uint32_t>(frame);
    for (std::uint64_t index = 0; index < declared_actions; ++index)
    {
        trace_action action;
        if (!std::getline(file, line) || !parse_action(line, action) || action.seq != index)
        {
            error = "Captured list action count or sequence is invalid.";
            return false;
        }
        if (action.op == "resource_definition" && action.count >= 14)
        {
            std::array<std::uint64_t, 7> shape = {};
            std::copy_n(action.values.begin() + 1, 7, shape.begin());
            trace.resources[action.values[0]] = shape;
            if (action.values[13] != 0)
                trace.identities[action.values[13]].push_back(action.values[0]);
        }
        else if (action.op == "pipeline_definition" && action.count >= 7)
        {
            trace.pipeline_sizes[action.values[0]] = action.values[2];
            trace.pipeline_hashes[action.values[0]] = action.values[6];
        }
        else if (action.op == "descriptor_candidate" && action.count >= 7)
        {
            descriptor_candidate descriptor;
            descriptor.parent = static_cast<std::uint32_t>(action.values[0]);
            descriptor.root = static_cast<std::uint32_t>(action.values[1]);
            descriptor.offset = static_cast<std::uint32_t>(action.values[2]);
            descriptor.view = static_cast<std::uint32_t>(action.values[3]);
            descriptor.identity = action.values[4];
            descriptor.in_declared_range = action.values[5] == 1;
            descriptor.layout_complete = action.values[6] == 1;
            descriptor.source_heap_unknown = action.count >= 8 && action.values[7] != 0;
            trace.descriptors.push_back(descriptor);
        }
        trace.actions.push_back(std::move(action));
    }
    if (!std::getline(file, line) ||
        line.find("\"complete\":true") == std::string::npos ||
        line.find("\"close_hresult\":0") == std::string::npos)
    {
        error = "Captured list footer is missing or incomplete.";
        return false;
    }
    if (line.find("\"descriptor_candidates_truncated\":1") != std::string::npos)
    {
        error = "Captured list descriptor candidate capacity was exceeded; recapture with a larger recorder capacity.";
        return false;
    }
    if (line.find("\"descriptor_candidates_truncated\":0") == std::string::npos ||
        std::getline(file, line))
    {
        error = "Captured list footer is missing or incomplete.";
        return false;
    }
    return true;
}

void collect_dispatches(trace_list &trace)
{
    trace.dispatches.clear();
    std::unordered_map<std::uint32_t, std::vector<const descriptor_candidate *>> by_parent;
    for (const auto &candidate : trace.descriptors)
        by_parent[candidate.parent].push_back(&candidate);
    std::unordered_map<std::uint32_t, std::uint32_t> tables;
    std::uint64_t current_pipeline = 0;
    for (std::size_t index = 0; index < trace.actions.size(); ++index)
    {
        const auto &action = trace.actions[index];
        if (action.op == "set_descriptor_heaps" || action.op == "set_compute_root_signature")
            tables.clear();
        else if (action.op == "set_pipeline_state" && action.count != 0)
            current_pipeline = action.values[0];
        else if (action.op == "set_compute_root_descriptor_table" && action.count > 0)
            tables[static_cast<std::uint32_t>(action.values[0])] = action.seq;
        else if (action.op == "dispatch")
        {
            dispatch_use dispatch;
            dispatch.action = index;
            if (const auto found = trace.pipeline_hashes.find(current_pipeline);
                found != trace.pipeline_hashes.end())
                dispatch.shader_hash = found->second;
            bool saw_candidate = false;
            dispatch.verified_ranges = true;
            for (const auto &[root, parent] : tables)
            {
                const auto found = by_parent.find(parent);
                if (found == by_parent.end())
                    continue;
                for (const auto *candidate : found->second)
                {
                    if (candidate->root != root)
                        continue;
                    if (!candidate->in_declared_range)
                        continue;
                    saw_candidate = true;
                    dispatch.source_heap_unknown |= candidate->source_heap_unknown;
                    const auto ids = trace.identities.find(candidate->identity);
                    if (!candidate->layout_complete || ids == trace.identities.end() || ids->second.size() != 1)
                    {
                        dispatch.verified_ranges = false;
                        continue;
                    }
                    if (candidate->view == 2)
                    {
                        dispatch.reads.insert(ids->second[0]);
                        const auto binding = std::pair{candidate->root, candidate->offset};
                        auto [entry, inserted] = dispatch.read_bindings.try_emplace(ids->second[0], binding);
                        if (!inserted && binding < entry->second) entry->second = binding;
                    }
                    else if (candidate->view == 3)
                    {
                        dispatch.writes.insert(ids->second[0]);
                        const auto binding = std::pair{candidate->root, candidate->offset};
                        auto [entry, inserted] = dispatch.write_bindings.try_emplace(ids->second[0], binding);
                        if (!inserted && binding < entry->second)
                            entry->second = binding;
                    }
                }
            }
            dispatch.has_declared_edges = !dispatch.reads.empty() && !dispatch.writes.empty();
            dispatch.verified_ranges = dispatch.verified_ranges && saw_candidate &&
                dispatch.has_declared_edges;
            trace.dispatches.push_back(std::move(dispatch));
        }
    }
}

std::vector<std::uint64_t> token_values(const trace_list &trace, std::size_t index)
{
    const auto &action = trace.actions[index];
    std::vector<std::uint64_t> values;
    if (action.op == "transition_barrier" || action.op == "uav_barrier")
    {
        const auto resource = trace.resources.find(action.values[0]);
        if (resource == trace.resources.end())
            return {};
        values.insert(values.end(), resource->second.begin(), resource->second.end());
        const std::size_t count = action.op == "transition_barrier" ? 4 : 1;
        values.insert(values.end(), action.values.begin() + 1, action.values.begin() + 1 + count);
    }
    else if (action.op == "set_descriptor_heaps")
        values.assign(action.values.begin(), action.values.begin() + 2);
    else if (action.op == "set_compute_root_signature")
        values.assign(8, 0);
    else if (action.op == "set_pipeline_state")
    {
        const auto pipeline = trace.pipeline_sizes.find(action.values[0]);
        values.push_back(pipeline == trace.pipeline_sizes.end() ? 0 : pipeline->second);
    }
    else if (action.op == "set_compute_root_descriptor_table")
        values.push_back(action.values[0]);
    else if (action.op == "dispatch")
        values.assign(action.values.begin(), action.values.begin() + 3);
    else if (action.op == "clear_uav_float")
    {
        const auto resource = trace.resources.find(action.values[0]);
        if (resource == trace.resources.end() || action.count < 2)
            return {};
        values.insert(values.end(), resource->second.begin(), resource->second.end());
        values.push_back(action.values[1]);
    }
    return values;
}

std::optional<chain_plan> serialize_plan(const trace_list &trace, chain_plan plan,
    std::string_view label, std::uint32_t start_cluster, std::uint32_t end_cluster,
    std::size_t a_resource_action, std::size_t b_resource_action,
    std::string signature_prefix)
{
    const bool handoff = signature_prefix.starts_with("handoff:");
    std::ostringstream signature;
    signature << signature_prefix;
    std::ostringstream program;
    program << "TWINMELEON_D3D12_AB_PRESET_V2\n"
        << "schema=2\napi=d3d12\nscope_label=" << label << '\n'
        << "occurrence_selection=live_score\n"
        << "required_action_count=" << plan.anchors.size() << '\n'
        << "feature_start_cluster=" << start_cluster << '\n'
        << "feature_end_cluster=" << end_cluster << '\n'
        << "capture_a=before_cluster," << start_cluster << '\n'
        << "capture_b=after_cluster," << end_cluster << '\n';
    if (plan.a_from_transition_lookback)
        program << "capture_a_resource_selector=largest_compatible_transition_before_first_action,32\n";
    else
        program << "capture_a_resource_action=" << a_resource_action << '\n';
    program << "capture_b_resource_action=" << b_resource_action << '\n';
    std::uint32_t previous_cluster = UINT32_MAX;
    for (const auto &item : plan.anchors)
    {
        const auto &action = trace.actions[item.action];
        const auto values = token_values(trace, item.action);
        if (values.empty() || values.size() > 16)
            return std::nullopt;
        signature << '|' << item.cluster << ':' << item.role << ':' << action.op;
        if (action.op == "set_pipeline_state")
        {
            const auto shader = trace.pipeline_hashes.find(action.values[0]);
            if (shader != trace.pipeline_hashes.end())
                signature << ":shader:" << shader->second;
        }
        if (action.op == "transition_barrier")
            signature << ':' << action.values[2] << ':' << action.values[3];
        if (item.cluster != previous_cluster)
        {
            program << "cluster=" << item.cluster << '\n';
            previous_cluster = item.cluster;
        }
        program << "action=" << action.op << '|';
        for (std::size_t index = 0; index < values.size(); ++index)
        {
            if (index != 0) program << ',';
            program << values[index];
        }
        program << "\nmatch=relation";
        if (handoff && action.op == "set_pipeline_state")
        {
            // The ON-only producer's cached PSO blob size is the cheap runtime
            // discriminator. Other shape/dimension details remain preferences.
            program << "|required=0\n";
            continue;
        }
        if (item.role != UINT32_MAX)
            program << "|resource=R" << item.role;
        if (item.uav_root != UINT32_MAX)
        {
            const auto view = item.descriptor_view_kind == 2 ? "srv" : "uav";
            program << '|' << view << '=' << item.uav_root << ',' << item.uav_offset;
            signature << ':' << view << ':' << item.uav_root << ':' << item.uav_offset;
        }
        if (action.op == "transition_barrier")
            program << "|required=8,9";
        program << "|preferred=";
        bool first_preferred = true;
        for (std::size_t index = 0; index < values.size(); ++index)
        {
            if (action.op == "transition_barrier" && (index == 8 || index == 9))
                continue;
            if (!first_preferred) program << ',';
            program << index;
            first_preferred = false;
        }
        program << '\n';
    }
    plan.signature = signature.str();
    plan.program = program.str();
    d3d12_runtime_preset parsed;
    if (!parsed.load_content(plan.program).loaded)
        return std::nullopt;
    return plan;
}

bool adjacent_observable_actions(const trace_list &trace,
    std::size_t first, std::size_t second);

std::optional<chain_plan> make_plan(const trace_list &trace, std::size_t first_index,
    std::size_t last_index, std::uint64_t input)
{
    const std::size_t first = trace.dispatches[first_index].action;
    const std::size_t last = trace.dispatches[last_index].action;
    if (!trace.resources.contains(input))
        return std::nullopt;
    const auto &shape = trace.resources.at(input);
    if (shape[0] != 3 || shape[1] == 0 || shape[2] == 0 || shape[3] != 1 ||
        shape[4] != 1 || shape[5] == 0)
        return std::nullopt;
    // The chain already establishes X -> intermediates -> X. Do not require
    // one particular intermediate's UAV/read/restore barrier choreography.
    // A still needs an observed state-bearing resource anchor for safe copying.
    std::optional<std::size_t> input_anchor;
    for (std::size_t index = 0; index < first; ++index)
    {
        const auto &action = trace.actions[index];
        if (action.op == "transition_barrier" && action.count >= 5 &&
            action.values[0] == input && action.values[1] == all_subresources &&
            action.values[4] == 0)
            input_anchor = index;
    }
    const auto output_binding = trace.dispatches[last_index].write_bindings.find(input);
    const auto input_binding = trace.dispatches[first_index].read_bindings.find(input);
    if (!input_anchor || output_binding == trace.dispatches[last_index].write_bindings.end() ||
        input_binding == trace.dispatches[first_index].read_bindings.end())
        return std::nullopt;
    chain_plan plan;
    if (!set_capture_sites(trace, plan, input, input, *input_anchor, last, first, last))
        return std::nullopt;
    for (std::size_t index = first_index; index <= last_index; ++index)
    {
        plan.source_heap_unknown |= trace.dispatches[index].source_heap_unknown;
        plan.descriptor_evidence_incomplete |= !trace.dispatches[index].verified_ranges;
    }
    plan.anchors.push_back({0, 0, *input_anchor});
    const auto add_pipeline = [&](std::size_t begin, std::size_t end) {
        std::optional<std::size_t> binding;
        for (std::size_t index = begin; index < end; ++index)
            if (trace.actions[index].op == "set_pipeline_state") binding = index;
        if (binding)
            plan.anchors.push_back({static_cast<std::uint32_t>(plan.anchors.size()), UINT32_MAX, *binding});
    };
    add_pipeline(*input_anchor + 1, first);
    const auto a_node = plan.anchors.size();
    plan.anchors.push_back({0, 0, first,
        input_binding->second.first, input_binding->second.second, 2});
    add_pipeline(first + 1, last);
    plan.anchors.push_back({0, 0, last,
        output_binding->second.first, output_binding->second.second});
    for (std::size_t index = 1; index < plan.anchors.size(); ++index)
    {
        plan.anchors[index].cluster = plan.anchors[index - 1].cluster +
            (index != a_node && adjacent_observable_actions(trace, plan.anchors[index - 1].action,
                plan.anchors[index].action) ? 0 : 1);
    }
    const auto a_cluster = plan.anchors[a_node].cluster;
    const auto b_cluster = plan.anchors.back().cluster;
    const auto divisor = std::gcd(shape[1], shape[2]);
    const std::string prefix = std::to_string(shape[0]) + ':' +
        std::to_string(shape[1] / divisor) + ':' + std::to_string(shape[2] / divisor);
    return serialize_plan(trace, std::move(plan), "Discovered D3D12 resource chain",
        a_cluster, b_cluster, 0, 0, prefix);
}

std::optional<std::size_t> readable_transition(const trace_list &trace,
    std::uint64_t resource, std::size_t begin, std::size_t end, bool reverse)
{
    std::optional<std::size_t> found;
    for (std::size_t index = begin; index < end; ++index)
    {
        const auto &action = trace.actions[index];
        if (action.op != "transition_barrier" || action.count < 4 ||
            action.values[0] != resource || action.values[1] != all_subresources ||
            (action.values[2] & unordered_access) == 0 ||
            (action.values[3] & shader_read) == 0 ||
            (action.values[3] & unordered_access) != 0)
            continue;
        found = index;
        if (!reverse)
            break;
    }
    return found;
}

std::optional<std::array<std::size_t, 2>> dispatch_setup(const trace_list &trace,
    std::size_t begin, std::size_t dispatch)
{
    std::optional<std::size_t> pipeline;
    std::optional<std::size_t> descriptor_table;
    for (std::size_t index = begin; index < dispatch; ++index)
    {
        const auto &action = trace.actions[index];
        if (action.op == "set_pipeline_state")
        {
            pipeline = index;
            descriptor_table.reset();
        }
        else if (pipeline && !descriptor_table &&
            action.op == "set_compute_root_descriptor_table")
            descriptor_table = index;
    }
    if (!pipeline || !descriptor_table)
        return std::nullopt;
    return std::array<std::size_t, 2>{*pipeline, *descriptor_table};
}

bool adjacent_observable_actions(const trace_list &trace,
    std::size_t first, std::size_t second)
{
    if (first >= second)
        return false;
    for (std::size_t index = first + 1; index < second; ++index)
    {
        const auto &op = trace.actions[index].op;
        if (op != "resource_definition" && op != "pipeline_definition" &&
            op != "meta_command_definition" && op != "descriptor_candidate" && op != "ngx_output")
            return false;
    }
    return true;
}

std::optional<std::size_t> compatible_transition_input(const trace_list &trace,
    std::size_t boundary, const std::array<std::uint64_t, 7> &out)
{
    // Mirror the existing runtime selector, including its transition budget.
    // This selects a possible color input, not proof of an invisible shader read.
    std::size_t transitions = 0;
    std::optional<std::size_t> input_index;
    std::uint64_t input_area = 0;
    for (std::size_t index = boundary; index > 0 && transitions < 32;)
    {
        const auto &action = trace.actions[--index];
        if (action.op != "transition_barrier" || action.count < 5 ||
            action.values[1] != all_subresources || action.values[4] != 0)
            continue;
        ++transitions;
        if ((action.values[3] & (4 | unordered_access | shader_read | 128)) == 0)
            continue;
        const auto found = trace.resources.find(action.values[0]);
        if (found == trace.resources.end())
            continue;
        const auto &in = found->second;
        if (in[0] != 3 || in[1] == 0 || in[2] == 0 || in[3] != 1 ||
            in[4] != 1 || in[5] != out[5] || in[1] > out[1] || in[2] > out[2])
            continue;
        const long double left = static_cast<long double>(in[1]) * out[2];
        const long double right = static_cast<long double>(in[2]) * out[1];
        const long double scale = std::max(left, right);
        if (scale == 0 || std::abs(left - right) * 100 > scale)
            continue;
        const std::uint64_t area = in[1] * in[2];
        if (area <= input_area)
            continue;
        input_index = index;
        input_area = area;
    }
    return input_index;
}

// Restore the offline compiler's opaque-work path: public preparation and
// completion anchors can bracket work without a visible Dispatch or shader.
// Neither hidden commands nor their parameter/resource metadata are consulted.
std::optional<chain_plan> make_peripheral_output_plan(const trace_list &trace,
    std::size_t prepare)
{
    const auto &entry = trace.actions[prepare];
    if (entry.op != "transition_barrier" || entry.count < 5 ||
        entry.values[1] != all_subresources || entry.values[4] != 0 ||
        (entry.values[2] & unordered_access) != 0 ||
        (entry.values[3] & unordered_access) == 0)
        return std::nullopt;
    const auto output = entry.values[0];
    const auto found = trace.resources.find(output);
    if (found == trace.resources.end()) return std::nullopt;
    const auto &out = found->second;
    if (out[0] != 3 || out[1] == 0 || out[2] == 0 || out[3] != 1 ||
        out[4] != 1 || out[5] == 0)
        return std::nullopt;
    std::optional<std::size_t> heap, completion;
    bool synchronization = false;
    for (std::size_t index = prepare + 1; index < trace.actions.size(); ++index)
    {
        const auto &action = trace.actions[index];
        if (action.op == "set_descriptor_heaps" && !heap) heap = index;
        if (action.op == "uav_barrier") synchronization = true;
        if (action.op == "dispatch" || action.op.starts_with("draw_"))
            return std::nullopt; // Visible producers use the resource-chain path.
        if (action.op != "transition_barrier" || action.count < 5 ||
            action.values[0] != output)
            continue;
        if (action.values[1] != all_subresources || action.values[4] != 0 ||
            (action.values[2] & unordered_access) == 0 ||
            (action.values[3] & unordered_access) != 0)
            return std::nullopt;
        completion = index;
        break;
    }
    if (!heap || !completion || !synchronization) return std::nullopt;
    const auto input_index = compatible_transition_input(trace, prepare, out);
    if (!input_index || trace.actions[*input_index].values[0] == output)
        return std::nullopt;
    const auto input = trace.actions[*input_index].values[0];
    const auto &in = trace.resources.at(input);
    chain_plan plan;
    plan.a_from_transition_lookback = true;
    plan.descriptor_evidence_incomplete = true;
    plan.anchors = {{0, 0, prepare}, {0, UINT32_MAX, *heap}, {1, 0, *completion}};
    if (!set_capture_sites(trace, plan, input, output, *input_index, *completion,
            prepare, *completion, false))
        return std::nullopt;
    const auto input_divisor = std::gcd(in[1], in[2]);
    const auto output_divisor = std::gcd(out[1], out[2]);
    const auto prefix = "peripheral-output:" +
        std::to_string(in[1] / input_divisor) + ':' +
        std::to_string(in[2] / input_divisor) + "->" +
        std::to_string(out[1] / output_divisor) + ':' +
        std::to_string(out[2] / output_divisor) + ':' + std::to_string(out[5]);
    return serialize_plan(trace, std::move(plan),
        "Discovered opaque-work peripheral boundary", 0, 1, 0, 2, prefix);
}

// Some effects execute opaque work between public D3D12 calls. A completed
// full-frame UAV can still identify their output even when no Dispatch declares
// its producer. This is a separate candidate path; the same-resource Dispatch
// path remains unchanged. The preview must still pass the runtime copy checks.
std::optional<chain_plan> make_graphics_output_plan(const trace_list &trace,
    std::size_t clear_index)
{
    const auto &clear = trace.actions[clear_index];
    if (clear.op != "clear_uav_float" || clear.count < 2)
        return std::nullopt;
    const std::uint64_t output = clear.values[0];
    const auto output_found = trace.resources.find(output);
    if (output_found == trace.resources.end())
        return std::nullopt;
    const auto &out = output_found->second;
    if (out[0] != 3 || out[1] == 0 || out[2] == 0 || out[3] != 1 ||
        out[4] != 1 || out[5] == 0)
        return std::nullopt;

    // Mirror the runtime's bounded transition lookback before emitting a
    // selector-based program. An earlier, smaller, same-format color surface
    // must be observable; a clear alone is not evidence for a usable A frame.
    const auto input_index = compatible_transition_input(trace, clear_index, out);
    // The runtime selector also considers the output and equal-sized surfaces.
    // Only emit this path when its actual winner is a distinct smaller input.
    if (!input_index || trace.actions[*input_index].values[0] == output ||
        trace.resources.at(trace.actions[*input_index].values[0])[1] *
            trace.resources.at(trace.actions[*input_index].values[0])[2] >= out[1] * out[2])
        return std::nullopt;

    std::optional<std::size_t> output_transition;
    for (std::size_t index = clear_index + 1; index < trace.actions.size(); ++index)
    {
        const auto &action = trace.actions[index];
        if (action.count == 0 || action.values[0] != output)
            continue;
        if (action.op == "clear_uav_float" || action.op == "clear_uav_uint")
            return std::nullopt;
        if (action.op != "transition_barrier")
            continue;
        if (action.count < 5 || action.values[1] != all_subresources ||
            (action.values[2] & unordered_access) == 0 ||
            (action.values[3] & shader_read) == 0 ||
            (action.values[3] & unordered_access) != 0 || action.values[4] != 0)
            return std::nullopt;
        output_transition = index;
        break;
    }
    if (!output_transition)
        return std::nullopt;

    bool graphics_consumer = false;
    for (std::size_t index = *output_transition + 1;
         index < trace.actions.size() && index <= *output_transition + 64; ++index)
    {
        const auto &action = trace.actions[index];
        if (action.op == "draw_indexed_instanced" || action.op == "draw_instanced")
        {
            graphics_consumer = true;
            break;
        }
        if (action.op == "transition_barrier" && action.count != 0 &&
            action.values[0] == output)
            break;
    }
    if (!graphics_consumer)
        return std::nullopt;

    chain_plan plan;
    plan.a_from_transition_lookback = true;
    plan.graphics_output_evidence = true;
    plan.anchors = {{0, 0, clear_index}, {1, 0, *output_transition}};
    const auto input = trace.actions[*input_index].values[0];
    const auto &in = trace.resources.at(input);
    if (!set_capture_sites(trace, plan, input, output, *input_index, *output_transition,
            clear_index, *output_transition, false))
        return std::nullopt;
    const auto input_divisor = std::gcd(in[1], in[2]);
    const auto output_divisor = std::gcd(out[1], out[2]);
    const std::string prefix = "graphics-output:" +
        std::to_string(in[1] / input_divisor) + ':' +
        std::to_string(in[2] / input_divisor) + "->" +
        std::to_string(out[1] / output_divisor) + ':' +
        std::to_string(out[2] / output_divisor) + ':' + std::to_string(out[5]);
    return serialize_plan(trace, std::move(plan),
        "Discovered graphics-consumed full-frame output", 0, 1, 0, 1, prefix);
}

std::optional<chain_plan> make_handoff_plan(const trace_list &trace,
    const std::vector<resource_chain_pass> &passes,
    std::size_t producer_index, std::optional<std::size_t> consumer_index,
    std::uint64_t input, std::uint64_t output,
    const std::set<std::uint64_t> &off_shader_hashes)
{
    const auto input_shape = trace.resources.find(input);
    const auto output_shape = trace.resources.find(output);
    if (input == output || input_shape == trace.resources.end() ||
        output_shape == trace.resources.end())
        return std::nullopt;
    const auto &shape = input_shape->second;
    const auto &output_desc = output_shape->second;
    const auto captureable = [](const auto &desc) {
        return desc[0] == 3 && desc[1] != 0 && desc[2] != 0 &&
            desc[3] == 1 && desc[4] == 1 && desc[5] != 0;
    };
    if (!captureable(shape) || !captureable(output_desc))
        return std::nullopt;
    const std::size_t producer = trace.dispatches[producer_index].action;
    const std::size_t consumer = consumer_index
        ? trace.dispatches[*consumer_index].action : trace.actions.size();
    const auto a_barrier = readable_transition(trace, input, 0, producer, true);
    const auto b_barrier = readable_transition(trace, output, producer + 1, consumer, false);
    if (!a_barrier || !b_barrier)
        return std::nullopt;
    const auto upstream = latest_effect_input_writer(passes, producer_index,
        *a_barrier, off_shader_hashes);
    if (!upstream)
        return std::nullopt;
    const std::size_t upstream_dispatch = trace.dispatches[*upstream].action;
    const auto upstream_setup = dispatch_setup(trace, 0, upstream_dispatch);
    const auto producer_setup = dispatch_setup(trace, *a_barrier + 1, producer);
    if (!upstream_setup || !producer_setup)
        return std::nullopt;

    const bool input_immediately_precedes_producer =
        adjacent_observable_actions(trace, *a_barrier, (*producer_setup)[0]);
    const std::uint32_t producer_cluster = input_immediately_precedes_producer ? 2 : 3;
    const std::uint32_t dispatch_cluster = producer_cluster + 1;
    const bool output_immediately_follows_producer =
        adjacent_observable_actions(trace, producer, *b_barrier);
    const std::uint32_t output_cluster = dispatch_cluster +
        (output_immediately_follows_producer ? 0 : 1);

    chain_plan plan;
    if (!set_capture_sites(trace, plan, input, output, *a_barrier, *b_barrier,
            producer, producer + 1))
        return std::nullopt;
    plan.source_heap_unknown = trace.dispatches[*upstream].source_heap_unknown ||
        trace.dispatches[producer_index].source_heap_unknown ||
        (consumer_index && trace.dispatches[*consumer_index].source_heap_unknown);
    // Resource identity connects the producer to its readable output, regardless
    // of unrelated intervening work. Preserve uncertainty when that work may
    // create another version; descriptor bindings do not prove shader accesses.
    for (const auto &dispatch : trace.dispatches)
    {
        if (dispatch.action > producer && dispatch.action < *b_barrier &&
            (!dispatch.verified_ranges || dispatch.writes.contains(output)))
            plan.output_version_uncertain = true;
    }
    for (std::size_t index = producer + 1; index < *b_barrier; ++index)
    {
        const auto &action = trace.actions[index];
        const bool explicit_write = action.op == "copy_resource" ||
            action.op == "copy_texture_region" || action.op == "copy_buffer_region" ||
            action.op == "resolve_subresource" || action.op == "clear_uav_float" ||
            action.op == "clear_uav_uint";
        if ((explicit_write && action.values[0] == output) ||
            action.op == "execute_meta_command" || action.op == "execute_indirect" ||
            action.op.starts_with("draw_") || action.op == "aliasing_barrier")
            plan.output_version_uncertain = true;
    }
    // Root descriptor tables and CBVs may appear between PSO binding and the
    // dispatch. Keep that interval open. An input transition joins the producer
    // PSO only when the trace proves they are adjacent observable actions;
    // otherwise intervening passes (as in depth-of-field) remain outside the
    // input cluster. A delayed output transition gets its own cluster, linked
    // during discovery by the producer/consumer's shared output resource.
    plan.anchors = {
        {0, UINT32_MAX, (*upstream_setup)[0]},
        {1, UINT32_MAX, upstream_dispatch},
        {2, 0, *a_barrier},
        {producer_cluster, UINT32_MAX, (*producer_setup)[0]},
        {dispatch_cluster, UINT32_MAX, producer},
        {output_cluster, 1, *b_barrier},
    };
    const auto output_binding = trace.dispatches[producer_index].write_bindings.find(output);
    if (output_binding == trace.dispatches[producer_index].write_bindings.end())
        return std::nullopt;
    plan.anchors[4].role = 1;
    plan.anchors[4].uav_root = output_binding->second.first;
    plan.anchors[4].uav_offset = output_binding->second.second;
    const auto divisor = std::gcd(shape[1], shape[2]);
    const auto output_divisor = std::gcd(output_desc[1], output_desc[2]);
    const std::string prefix = "handoff:" + std::to_string(shape[0]) + ':' +
        std::to_string(shape[1] / divisor) + ':' + std::to_string(shape[2] / divisor) +
        ':' + std::to_string(shape[5]) + "->" +
        std::to_string(output_desc[0]) + ':' +
        std::to_string(output_desc[1] / output_divisor) + ':' +
        std::to_string(output_desc[2] / output_divisor) + ':' +
        std::to_string(output_desc[5]);
    const char *label = plan.output_version_uncertain
        ? "Discovered full-frame handoff chain (intervening output writes unverified)"
        : "Discovered full-frame handoff chain";
    return serialize_plan(trace, std::move(plan), label,
        2, output_cluster, 2, 5, prefix);
}

std::vector<chain_plan> plans_for_trace(trace_list &trace,
    std::set<std::string> &resource_structures,
    const std::set<std::uint64_t> &off_shader_hashes)
{
    collect_dispatches(trace);
    std::vector<chain_plan> result;
    std::vector<resource_chain_pass> passes;
    passes.reserve(trace.dispatches.size());
    for (const auto &dispatch : trace.dispatches)
        passes.push_back({dispatch.action, dispatch.reads, dispatch.writes,
            dispatch.verified_ranges, dispatch.shader_hash});
    const auto boundaries = discover_resource_chain_candidates(passes);
    if (!off_shader_hashes.empty())
    {
        std::set<std::uint64_t> on_only_hashes;
        for (const auto &dispatch : trace.dispatches)
            if (dispatch.shader_hash != 0 &&
                !off_shader_hashes.contains(dispatch.shader_hash))
                on_only_hashes.insert(dispatch.shader_hash);
        const auto edges = discover_effect_output_edges(passes, on_only_hashes, off_shader_hashes);
        // The shared graph selects output relationships. Only this compiler
        // decodes root-table coordinates, barriers, versions and safe copy
        // anchors; D3D11 instead compiles its live immediate-context bindings.
        for (const auto &edge : edges)
            if (edge.selected_shared_exit)
                for (const auto input : passes[edge.producer].reads)
                {
                    auto plan = make_handoff_plan(trace, passes, edge.producer, edge.shared_consumer,
                        input, edge.resource, off_shader_hashes);
                    if (plan)
                        result.push_back(std::move(*plan));
                }
        for (const auto &edge : edges)
        {
            if (edge.consumer != passes.size() || edge.overwritten_before_read)
                continue;
            const auto &producer = trace.dispatches[edge.producer];
            if (!producer.has_declared_edges)
                continue;
            for (const auto input : producer.reads)
            {
                auto plan = make_handoff_plan(trace, passes, edge.producer, std::nullopt,
                    input, edge.resource, off_shader_hashes);
                if (plan)
                    result.push_back(std::move(*plan));
            }
        }
    }
    for (const auto &boundary : boundaries)
    {
        if (boundary.kind != resource_chain_kind::same_resource)
            continue;
        const auto shape = trace.resources.find(boundary.input);
        if (shape != trace.resources.end() && shape->second[1] != 0 &&
            shape->second[2] != 0)
        {
            const auto divisor = std::gcd(shape->second[1], shape->second[2]);
            resource_structures.insert(std::to_string(shape->second[0]) + ":" +
                std::to_string(shape->second[1] / divisor) + ":" +
                std::to_string(shape->second[2] / divisor));
        }
        auto plan = make_plan(trace, boundary.first, boundary.last, boundary.input);
        if (plan)
            result.push_back(std::move(*plan));
    }
    for (std::size_t index = 0; index < trace.actions.size(); ++index)
    {
        if (trace.actions[index].op == "clear_uav_float")
            if (auto plan = make_graphics_output_plan(trace, index))
                result.push_back(std::move(*plan));
        if (trace.actions[index].op == "transition_barrier")
            if (auto plan = make_peripheral_output_plan(trace, index))
                result.push_back(std::move(*plan));
    }
    return result;
}

bool collect_sweep(const fs::path &directory, std::string_view label,
    std::uint64_t sweep, std::map<std::string, resource_chain_ranked_program> &candidates,
    std::set<std::string> &resource_structures, std::uint32_t &list_count,
    std::uint32_t &cross_list_links, std::set<std::uint64_t> &shader_hashes,
    const std::set<std::uint64_t> &off_shader_hashes,
    std::string &error)
{
    const std::wstring prefix = L"Twinmeleon.Discovery." +
        (label == "off" ? std::wstring(L"OFF") : std::wstring(L"ON")) +
        L".Sweep." + std::to_wstring(sweep) + L".List.";
    std::error_code ec;
    fs::directory_iterator iterator(directory, ec);
    if (ec)
    {
        error = "Could not enumerate the discovery capture directory.";
        return false;
    }
    std::array<std::uint32_t, 3> frame_lists = {};
    std::vector<trace_list> traces;
    for (const auto &entry : iterator)
    {
        if (!entry.is_regular_file(ec) || ec)
        {
            if (ec) { error = "Could not inspect a discovery capture file."; return false; }
            continue;
        }
        const std::wstring name = entry.path().filename().wstring();
        if (name.starts_with(prefix) && entry.path().extension() == L".jsonl")
        {
            if (++list_count > maximum_list_files)
            {
                error = "Discovery capture exceeds the supported list capacity.";
                return false;
            }
            trace_list trace;
            if (!read_trace(entry.path(), label, sweep, trace, error))
                return false;
            ++frame_lists[trace.frame];
            for (const auto &[pipeline, hash] : trace.pipeline_hashes)
            {
                (void)pipeline;
                if (hash != 0)
                    shader_hashes.insert(hash);
            }
            traces.push_back(std::move(trace));
        }
    }
    if (std::any_of(frame_lists.begin(), frame_lists.end(),
            [](std::uint32_t count) { return count == 0; }))
    {
        error = "A discovery sweep is missing a submitted list in one of its three frames.";
        return false;
    }
    // Resource IDs and process-local identities are sweep-local, while a view can be
    // created or transitioned on a different command list in the same frame. Join
    // only unambiguous definitions; never persist the identity into a TWAB.
    std::array<std::unordered_map<std::uint64_t, shared_resource_definition>, 3> shared;
    for (const trace_list &trace : traces)
    {
        auto &frame = shared[trace.frame];
        for (const auto &[identity, ids] : trace.identities)
        {
            for (const std::uint64_t id : ids)
            {
                const auto shape = trace.resources.find(id);
                if (shape == trace.resources.end())
                    continue;
                auto [found, inserted] = frame.try_emplace(identity,
                    shared_resource_definition{id, shape->second, false});
                if (!inserted && (found->second.id != id || found->second.shape != shape->second))
                    found->second.ambiguous = true;
            }
        }
    }
    for (trace_list &trace : traces)
    {
        const auto &frame = shared[trace.frame];
        for (const descriptor_candidate &descriptor : trace.descriptors)
        {
            if (descriptor.identity == 0 || trace.identities.contains(descriptor.identity))
                continue;
            const auto found = frame.find(descriptor.identity);
            if (found == frame.end() || found->second.ambiguous)
                continue;
            const auto local = trace.resources.find(found->second.id);
            if (local != trace.resources.end() && local->second != found->second.shape)
                continue;
            trace.resources.try_emplace(found->second.id, found->second.shape);
            trace.identities[descriptor.identity].push_back(found->second.id);
            ++cross_list_links;
        }
        for (auto &plan : plans_for_trace(trace, resource_structures, off_shader_hashes))
        {
            candidates[plan.signature].observe(trace.frame, plan.site_score,
                {!plan.source_heap_unknown, !plan.output_version_uncertain,
                    !plan.descriptor_evidence_incomplete, plan.graphics_output_evidence},
                std::move(plan.program), plan.output_surface);
        }
    }
    return true;
}
} // namespace

d3d12_generation_result generate_d3d12_resource_chain_presets(
    const std::wstring &directory, std::uint64_t off_sweep, std::uint64_t on_sweep)
{
    d3d12_generation_result result;
    if (directory.empty() || off_sweep == 0 || on_sweep == 0 || off_sweep == on_sweep)
    {
        result.error = "Capture one OFF and one ON sweep before generating candidates.";
        return result;
    }
    std::map<std::string, resource_chain_ranked_program> off, on;
    std::set<std::string> off_structures, on_structures;
    std::set<std::uint64_t> off_shader_hashes, on_shader_hashes;
    std::uint32_t off_lists = 0, on_lists = 0;
    std::uint32_t off_cross_list_links = 0, on_cross_list_links = 0;
    if (!collect_sweep(directory, "off", off_sweep, off, off_structures,
            off_lists, off_cross_list_links, off_shader_hashes, {}, result.error) ||
        !collect_sweep(directory, "on", on_sweep, on, on_structures,
            on_lists, on_cross_list_links, on_shader_hashes, off_shader_hashes, result.error))
        return result;
    const auto ranked = rank_recurrent_candidates(on,
        [&](const auto &item) { return !off.contains(item.first); },
        [](const auto &candidate) { return candidate.score; },
        resource_chain_preview_capacity, result.qualified_count);
    for (std::size_t index = 0; index < ranked.size(); ++index)
    {
        const auto &[signature, candidate] = *ranked[index];
        d3d12_generated_preset generated;
        generated.label = std::string(signature.starts_with("graphics-output:")
            ? "Graphics output " : signature.starts_with("peripheral-output:")
                ? "Peripheral boundary " : signature.starts_with("handoff:")
                ? "Full-frame handoff " : "Resource chain ") +
            std::to_string(result.candidates.size() + 1);
        if (!candidate.evidence.source_identity_known)
            generated.label += " (source heap unverified)";
        if (!candidate.evidence.output_version_known)
            generated.label += " (intervening output writes unverified)";
        if (!candidate.evidence.accesses_complete)
            generated.label += " (partial descriptor evidence)";
        generated.program = candidate.program;
        generated.on_frames = 3;
        generated.off_samples_checked = off_lists;
        result.candidates.push_back(std::move(generated));
    }
    if (result.candidates.empty())
        result.error = "No three-frame resource-chain candidate distinct from OFF with supported capture anchors was found (ON structures " +
            std::to_string(on.size()) + ", OFF structures " + std::to_string(off.size()) +
            ", ON cross-list views " + std::to_string(on_cross_list_links) +
            ", OFF cross-list views " + std::to_string(off_cross_list_links) + ").";
    return result;
}
} // namespace twinmeleon
