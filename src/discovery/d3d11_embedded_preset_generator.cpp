#include "d3d11_embedded_preset_generator.hpp"

#include "d3d11_resource_trace.hpp"
#include "d3d11_runtime_preset.hpp"
#include "resource_chain_candidates.hpp"
#include "resource_chain_recurrence.hpp"
#include "resource_chain_site_policy.hpp"
#include "d3d11_resource_capabilities.hpp"

#include <algorithm>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace twinmeleon
{
namespace
{
constexpr std::size_t maximum_ranked_sites_per_side = 32;
constexpr std::uint64_t shader_resource_bind = 8;

const std::array<std::uint64_t, 6> *shape_of(
    const d3d11_resource_trace &trace, std::uint64_t resource)
{
    const auto found = trace.resources.find(resource);
    return found == trace.resources.end() ? nullptr : &found->second;
}

std::uint64_t flags_of(const d3d11_resource_trace &trace, std::uint64_t resource)
{
    const auto found = trace.resource_bind_flags.find(resource);
    return found == trace.resource_bind_flags.end() ? 0 : found->second;
}

bool texture(const std::array<std::uint64_t, 6> *shape)
{
    return shape != nullptr && (*shape)[0] == 3 && (*shape)[1] != 0 &&
        (*shape)[2] != 0 && (*shape)[3] == 1 && (*shape)[4] == 1;
}

resource_chain_surface surface_of(const d3d11_resource_trace &trace, std::uint64_t resource)
{
    const auto &shape = *shape_of(trace, resource);
    return {shape[1], shape[2], shape[5], d3d11_resource_capabilities(flags_of(trace, resource))};
}

std::uint64_t first_resource(const d3d11_trace_binding &binding)
{
    if (binding.count < 4)
        return 0;
    if (binding.kind == "om_set_render_targets")
        return binding.values[1] != 0 ? binding.values[2] : 0;
    if (binding.kind == "cs_set_shader_resources" ||
        binding.kind == "ps_set_shader_resources" ||
        binding.kind == "cs_set_unordered_access_views")
        return binding.values[2] != 0 ? binding.values[3] : 0;
    return 0;
}

bool input_binding(const d3d11_trace_binding &binding)
{
    return binding.kind == "cs_set_shader_resources" ||
        binding.kind == "ps_set_shader_resources";
}

bool output_binding(const d3d11_trace_binding &binding)
{
    return binding.kind == "cs_set_unordered_access_views" ||
        binding.kind == "om_set_render_targets";
}

std::string aspect_key(const std::array<std::uint64_t, 6> &shape)
{
    const auto divisor = std::gcd(shape[1], shape[2]);
    return std::to_string(shape[1] / divisor) + ':' +
        std::to_string(shape[2] / divisor);
}

std::string action_line(const d3d11_resource_trace &trace,
    const d3d11_trace_binding &binding, std::string_view role,
    std::string_view relation)
{
    std::ostringstream line;
    if (binding.kind == "cs_set_shader")
        line << "action=cs_shader|" << (binding.values[0] != 0 ? 1 : 0)
            << ',' << binding.values[1] << ',' << binding.values[2];
    else if (binding.kind == "ps_set_shader")
        line << "action=ps_shader|" << (binding.values[0] != 0 ? 1 : 0)
            << ',' << binding.values[1];
    else if (binding.kind == "om_set_render_targets")
    {
        const auto count = binding.values[1];
        std::uint64_t occupied = 0;
        for (std::uint64_t index = 0; index < count; ++index)
            occupied += binding.values[2 + index * 2] != 0;
        const auto depth = 2 + count * 2;
        if (binding.count > depth)
            occupied += binding.values[depth] != 0;
        line << "action=om_render_targets|" << binding.values[0]
            << ',' << (occupied == 0 ? 1 : 0) << ',' << occupied;
    }
    else
    {
        const auto resource = first_resource(binding);
        const auto *shape = shape_of(trace, resource);
        if (!texture(shape))
            return {};
        const char *kind = binding.kind == "cs_set_unordered_access_views"
            ? "cs_unordered_access" : binding.kind == "cs_set_shader_resources"
            ? "cs_shader_resource" : "ps_shader_resource";
        line << "action=" << kind << '|' << binding.values[0] << ','
            << binding.values[1] << ",1," << (*shape)[1] << ',' << (*shape)[2] << ',' << (*shape)[5] << ','
            << flags_of(trace, resource);
    }
    if (!role.empty())
        line << "|bind=" << role;
    if (!relation.empty())
        line << "|relation=" << relation;
    // API coordinates and any supplied shader identity identify the operation; texture
    // description uses the shared graded evidence policy. A later stronger
    // unconsumed output binding now competes in the shared cluster matcher.
    if (binding.kind != "cs_set_shader" && binding.kind != "ps_set_shader" &&
        binding.kind != "om_set_render_targets")
        line << "\nmatch=relation|required=0,1,2|preferred=3,4,5,6";
    return line.str();
}

std::string program_header(std::string_view scope, std::size_t action_count,
    std::size_t b_resource)
{
    std::ostringstream header;
    header << "TWINMELEON_D3D11_AB_PRESET_V2\nschema=2\napi=d3d11\n"
        << "occurrence_selection=live_score\nscope_label=" << scope << '\n'
        << "required_action_count=" << action_count << '\n'
        << "feature_start_cluster=1\nfeature_end_cluster=2\n"
        << "capture_a=before_cluster,1\ncapture_b=after_cluster,2\n"
        << "capture_b_resource=at_cluster," << b_resource << '\n';
    return header.str();
}

std::vector<resource_chain_capture_site> live_srv_sites(const d3d11_resource_trace &trace)
{
    // D3D11 exposes live view bindings; execution/initial snapshots cannot be
    // runtime anchors. Pair chronology and score remain the shared policy.
    std::vector<resource_chain_capture_site> sites;
    for (std::size_t index = 0; index < trace.bindings.size(); ++index)
    {
        const auto &binding = trace.bindings[index];
        const auto resource = first_resource(binding);
        if (!binding.snapshot && input_binding(binding) && texture(shape_of(trace, resource)) &&
            (flags_of(trace, resource) & shader_resource_bind) != 0)
            sites.push_back({index, binding.action, resource, surface_of(trace, resource)});
    }
    return sites;
}

std::string compile_program(const d3d11_resource_trace &trace,
    const d3d11_trace_binding &a, const d3d11_trace_binding &output,
    const d3d11_trace_binding &shader, const d3d11_trace_binding &b,
    const std::array<std::uint64_t, 6> &a_shape,
    const std::array<std::uint64_t, 6> &output_shape,
    const std::array<std::uint64_t, 6> &b_shape)
{
    if (a.action >= std::min(output.action, shader.action) ||
        std::max(output.action, shader.action) >= b.action)
        return {};
    const std::string a_line = action_line(trace, a, "a", {});
    const std::string output_relation = output_shape[1] > a_shape[1] &&
        output_shape[2] > a_shape[2] ? "larger_than_a" :
        output_shape[1] == a_shape[1] && output_shape[2] == a_shape[2]
            ? "same_dimensions_as_a" : "";
    const std::string output_line = action_line(trace, output,
        "output", output_relation);
    const std::string shader_line = action_line(trace, shader, {}, {});
    const std::string b_line = action_line(trace, b, "b",
        b_shape[1] == output_shape[1] && b_shape[2] == output_shape[2]
            ? "same_dimensions_as_output" : "");
    if (a_line.empty() || output_line.empty() || shader_line.empty() || b_line.empty())
        return {};

    std::ostringstream program;
    program << program_header("Discovered D3D11 resource chain", 4, 3)
        << "cluster=0\n" << a_line << '\n'
        << "cluster=1\n" << (output.action < shader.action ? output_line : shader_line) << '\n'
        << "cluster=2\n" << (output.action < shader.action ? shader_line : output_line) << '\n'
        << "cluster=3\n" << b_line << '\n';
    return program.str();
}

void collect_peripheral_frame(const d3d11_resource_trace &trace, std::size_t frame,
    std::map<std::string, resource_chain_ranked_program> &groups, bool &site_limit_reached)
{
    const auto *present = shape_of(trace, trace.present_resource);
    if (!texture(present)) return;
    const auto ancestry = discover_resource_chain_ancestry(trace.passes, trace.present_resource);
    const auto sites = live_srv_sites(trace);
    for (const auto &exit : discover_unwritten_reads(trace.passes))
    {
        if (!texture(shape_of(trace, exit.resource))) continue;
        const auto &consumer = trace.passes[exit.consumer];
        const auto found = std::find_if(sites.begin(), sites.end(), [&](const auto &site) {
            return site.resource == exit.resource && site.action < consumer.action;
        });
        if (found == sites.end()) continue;
        const auto &b = *found;
        resource_chain_site_scope scope;
        scope.effect_begin = scope.output_begin = b.action;
        scope.output_resource = exit.resource;
        scope.output = b.surface;
        scope.display = surface_of(trace, trace.present_resource);
        scope.output_related.insert(exit.resource);
        scope.contributes_to_display = ancestry.passes.contains(exit.consumer);
        for (const auto &pass : trace.passes)
            if (pass.action < b.action)
                scope.input_related.insert(pass.writes.begin(), pass.writes.end());
        const auto pairs = pair_capture_sites(sites, {b}, scope,
            maximum_ranked_sites_per_side, site_limit_reached);
        for (const auto &pair : pairs)
        {
            if (pair.a.resource == exit.resource) continue;
            std::optional<std::size_t> last_write;
            for (const auto &pass : trace.passes)
                if (pass.action < b.action && pass.writes.contains(pair.a.resource))
                    last_write = pass.action;
            if (!last_write) continue;
            // D3D11 has implicit state transitions, not D3D12 barriers. A live
            // OM unbind after the last public input write is an encodable
            // boundary; later SRV consumption exposes the opaque output.
            // Keep A's resource from its earlier SRV bind, but snapshot it here,
            // AFTER all those input writes, not at the earlier binding itself.
            const d3d11_trace_binding *unbind = nullptr;
            for (const auto &binding : trace.bindings)
                if (!binding.snapshot && binding.action > *last_write &&
                    binding.action > pair.a.action && binding.action < b.action &&
                    binding.kind == "om_set_render_targets" && first_resource(binding) == 0 &&
                    binding.count >= 2 && std::all_of(binding.values.begin() + 2,
                        binding.values.begin() + binding.count, [](auto value) { return value == 0; }))
                {
                    unbind = &binding;
                    break;
                }
            if (unbind == nullptr) continue;
            const auto &a_binding = trace.bindings[pair.a.anchor];
            const auto &b_binding = trace.bindings[b.anchor];
            const auto &a_shape = *shape_of(trace, pair.a.resource);
            const auto &b_shape = *shape_of(trace, b.resource);
            std::ostringstream program;
            program << program_header("Discovered opaque-work peripheral boundary", 3, 2)
                << "cluster=0\n"
                << action_line(trace, a_binding, "a", {}) << "\ncluster=1\n"
                << action_line(trace, *unbind, {}, {}) << "\ncluster=2\n"
                << action_line(trace, b_binding, "b", {}) << '\n';
            d3d11_runtime_preset parsed;
            if (!parsed.load_content(program.str()).loaded) continue;
            const std::string signature = "peripheral:" + aspect_key(a_shape) + ':' +
                std::to_string(a_shape[5]) + ':' + aspect_key(b_shape) + ':' +
                std::to_string(b_shape[5]) + ':' + a_binding.kind + ':' + b_binding.kind + ':' +
                std::to_string(a_binding.values[0]) + ':' + std::to_string(b_binding.values[0]);
            // The hidden producer/read association remains unknown. The shared
            // evidence score must retain that uncertainty, as on DX12.
            groups[signature].observe(frame, pair.score,
                {true, true, false, false}, program.str(), scope.output);
        }
    }
}

void collect_frame(const d3d11_resource_trace &trace, std::size_t frame,
    const std::set<std::uint64_t> &on_only_hashes,
    const std::set<std::uint64_t> &off_hashes,
    std::map<std::string, resource_chain_ranked_program> &groups, bool &site_limit_reached)
{
    const auto *present = shape_of(trace, trace.present_resource);
    if (!texture(present))
        return;
    const auto ancestry = discover_resource_chain_ancestry(
        trace.passes, trace.present_resource);
    const auto sites = live_srv_sites(trace);
    const auto edges = discover_effect_output_edges(trace.passes, on_only_hashes, off_hashes);
    for (const auto &edge : edges)
    {
        const auto pass_index = edge.producer;
        const auto &pass = trace.passes[pass_index];
        const auto output_id = edge.resource;
        {
            const auto *output_shape = shape_of(trace, output_id);
            if (!texture(output_shape))
                continue;
            const d3d11_trace_binding *output = nullptr;
            for (const auto &binding : trace.bindings)
                if (!binding.snapshot && binding.action < pass.action &&
                    output_binding(binding) && first_resource(binding) == output_id)
                    output = &binding;
            if (output == nullptr)
                continue; // No live event at which the GPU resource can be bound.

            const bool compute = output->kind == "cs_set_unordered_access_views";
            const d3d11_trace_binding *shader = nullptr;
            for (const auto &binding : trace.bindings)
            {
                if (binding.snapshot || binding.action >= pass.action)
                    continue;
                if (compute && binding.kind == "cs_set_shader" &&
                    binding.values[2] == pass.shader_hash)
                    shader = &binding;
                if (!compute && binding.kind == "ps_set_shader" &&
                    binding.values[1] != 0)
                    shader = &binding;
            }
            if (shader == nullptr)
                continue;

            const auto first_feature = std::min(output->action, shader->action);
            auto scope = effect_capture_site_scope(trace.passes, edge,
                first_feature, off_hashes, ancestry);
            scope.output = surface_of(trace, output_id);
            scope.display = surface_of(trace, trace.present_resource);
            const auto pairs = pair_capture_sites(sites, sites, scope,
                maximum_ranked_sites_per_side, site_limit_reached);
            for (const auto &pair : pairs)
            {
                const auto &a = pair.a, &b = pair.b;
                const auto &a_binding = trace.bindings[a.anchor];
                const auto &b_binding = trace.bindings[b.anchor];
                const auto *a_shape = shape_of(trace, a.resource);
                const auto *b_shape = shape_of(trace, b.resource);
                std::string program = compile_program(trace, a_binding,
                    *output, *shader, b_binding, *a_shape, *output_shape, *b_shape);
                if (program.empty())
                    continue;
                d3d11_runtime_preset parsed;
                if (!parsed.load_content(program).loaded)
                    continue;
                const std::string signature = std::to_string(pass.shader_hash) + ':' +
                    aspect_key(*a_shape) + ':' + std::to_string(a_shape->at(5)) + ':' +
                    aspect_key(*output_shape) + ':' + std::to_string(output_shape->at(5)) + ':' +
                    aspect_key(*b_shape) + ':' + std::to_string(b_shape->at(5)) + ':' +
                    std::to_string(a_binding.values[0]) + ':' +
                    std::to_string(output->values[0]) + ':' +
                    std::to_string(b_binding.values[0]) + ':' +
                    a_binding.kind + ':' + output->kind + ':' + b_binding.kind;
                // Immediate-context views prove the offered anchors' identity,
                // unlike a D3D12 source descriptor heap. Incomplete pass access
                // observations are still uncertainty in the common score.
                groups[signature].observe(frame, pair.score,
                    {true,true,pass.bindings_complete,false}, std::move(program), scope.output);
            }
        }
    }
}
} // namespace

preset_generation_result generate_d3d11_resource_chain_presets(
    const std::wstring &directory, std::uint64_t off_sweep, std::uint64_t on_sweep)
{
    preset_generation_result result;
    if (directory.empty() || off_sweep == 0 || on_sweep == 0 ||
        off_sweep == on_sweep)
    {
        result.error = "Capture one complete OFF and ON sweep before generating.";
        return result;
    }
    const auto off = read_d3d11_resource_sweep(directory, "OFF", off_sweep);
    const auto on = read_d3d11_resource_sweep(directory, "ON", on_sweep);
    if (!off.error.empty() || !on.error.empty())
    {
        result.error = "An OFF or ON three-frame D3D11 sweep is incomplete.";
        return result;
    }
    std::set<std::uint64_t> on_only_hashes;
    for (const auto &pass : on.frames[0].passes)
        if (pass.shader_hash != 0)
            on_only_hashes.insert(pass.shader_hash);
    for (std::size_t frame = 1; frame < on.frames.size(); ++frame)
    {
        std::set<std::uint64_t> current;
        for (const auto &pass : on.frames[frame].passes)
            if (pass.shader_hash != 0)
                current.insert(pass.shader_hash);
        std::erase_if(on_only_hashes,
            [&](std::uint64_t hash) { return !current.contains(hash); });
    }
    std::set<std::uint64_t> off_hashes;
    for (const auto &frame : off.frames)
        for (const auto &pass : frame.passes)
        {
            if (pass.shader_hash != 0)
                off_hashes.insert(pass.shader_hash);
            on_only_hashes.erase(pass.shader_hash);
        }
    std::map<std::string, resource_chain_ranked_program> groups, off_peripheral;
    for (std::size_t frame = 0; frame < on.frames.size(); ++frame)
    {
        collect_frame(on.frames[frame], frame, on_only_hashes, off_hashes, groups,
            result.site_limit_reached);
        collect_peripheral_frame(on.frames[frame], frame, groups, result.site_limit_reached);
        bool off_limited = false;
        collect_peripheral_frame(off.frames[frame], frame, off_peripheral, off_limited);
    }
    // Visible work uses ON-only execution; opaque work uses absent-in-OFF
    // peripheral structure. Both retain the common recurrence and ranking.
    const auto ranked = rank_recurrent_candidates(groups,
        [&](const auto &item) { return !off_peripheral.contains(item.first); },
        [](const resource_chain_ranked_program &group) { return group.score; },
        resource_chain_preview_capacity, result.qualified_count);
    for (std::size_t index = 0; index < ranked.size(); ++index)
    {
        const auto &group = ranked[index]->second;
        generated_preset candidate;
        candidate.label = "Resource-chain candidate " + std::to_string(index + 1) +
            " (score " + std::to_string(group.score) + ", output " +
            std::to_string(group.output_width) + "x" +
            std::to_string(group.output_height) + ')';
        candidate.program = group.program;
        candidate.on_frames = 3;
        candidate.off_samples_checked = 3;
        result.candidates.push_back(std::move(candidate));
    }
    if (result.candidates.empty())
        result.error = "No recurring previewable D3D11 binding chain was found; the trace remains available for diagnosis.";
    return result;
}
} // namespace twinmeleon
