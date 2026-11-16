#include "../src/discovery/d3d11_resource_chain_adapter.hpp"
#include "../src/discovery/d3d11_resource_trace.hpp"
#include "../src/discovery/d3d11_embedded_preset_generator.hpp"
#include "../src/discovery/d3d11_runtime_preset.hpp"
#include "../src/discovery/d3d11_action_serialization.hpp"
#include "../src/discovery/runtime_cluster_matcher.hpp"
#include "../src/discovery/runtime_candidate_competition.hpp"
#include "../src/discovery/resource_chain_candidates.hpp"
#include "../src/discovery/resource_chain_recurrence.hpp"
#include "../src/discovery/resource_chain_site_policy.hpp"
#include "../src/discovery/d3d11_resource_capabilities.hpp"
#include "../src/backends/reshade/generated_preset_workflow.hpp"
#include "../src/backends/reshade/generated_preset_file.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

namespace
{
void require(bool condition)
{
    if (!condition)
    {
        std::cerr << "Shared resource-chain regression.\n";
        std::exit(EXIT_FAILURE);
    }
}

template <typename Candidate>
auto stable_on_only_candidates(const std::map<std::string, Candidate> &on,
    const std::map<std::string, Candidate> &off, std::size_t maximum)
{
    std::size_t qualified = 0;
    return twinmeleon::rank_recurrent_candidates(on,
        [&](const auto &item) { return !off.contains(item.first); },
        [](const auto &) { return 0; }, maximum, qualified);
}

twinmeleon::preset_generation_result one_preview(
    const std::wstring &, std::uint64_t, std::uint64_t)
{
    twinmeleon::preset_generation_result result;
    result.candidates.push_back({"test", "preset", 3, 3});
    return result;
}

twinmeleon::preset_generation_result out_of_memory(
    const std::wstring &, std::uint64_t, std::uint64_t)
{
    throw std::bad_alloc();
}

twinmeleon::preset_generation_result unexpected_failure(
    const std::wstring &, std::uint64_t, std::uint64_t)
{
    throw std::runtime_error("generation diagnostic preserved");
}

template <typename Preview>
void finish_generation(twinmeleon::generated_preset_workflow &workflow, Preview &&preview)
{
    for (int attempt = 0; attempt < 1000 && workflow.generation_running(); ++attempt)
    {
        workflow.poll_generation(preview);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    require(!workflow.generation_running());
}

void test_generated_preset_workflow()
{
    using namespace twinmeleon;
    generated_preset_workflow workflow;
    workflow.capture_requested(false, 11);
    workflow.capture_completed(false, 11);
    workflow.capture_requested(true, 12);
    workflow.capture_completed(true, 12);
    require(workflow.begin_generation(L".", &one_preview, false));
    finish_generation(workflow, [&](std::size_t index) {
        return workflow.preview(index, 4, [](const std::string &) {
            return std::pair{true, 0U};
        });
    });
    require(workflow.preview_index() == 0 && !workflow.preview_ready(4) &&
        workflow.preview_ready(5));

    require(workflow.begin_generation(L".", &one_preview, false));
    unsigned int premature_previews = 0;
    for (int attempt = 0; attempt < 1000 && workflow.generation_running(); ++attempt)
    {
        workflow.poll_generation([&](std::size_t) {
            ++premature_previews;
            return true;
        }, false);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    require(!workflow.generation_running() && workflow.generated().candidates.size() == 1 &&
        workflow.preview_index() == SIZE_MAX && premature_previews == 0);

    require(workflow.begin_generation(L".", &out_of_memory, false));
    finish_generation(workflow, [](std::size_t) { return false; });
    require(workflow.generated().error == "Preset generation exhausted available memory.");

    require(workflow.begin_generation(L".", &unexpected_failure, false));
    bool original_error_escaped = false;
    try
    {
        finish_generation(workflow, [](std::size_t) { return false; });
    }
    catch (const std::runtime_error &error)
    {
        original_error_escaped = std::string_view(error.what()) ==
            "generation diagnostic preserved";
    }
    require(original_error_escaped);
}

std::uint64_t first_bound_resource(const twinmeleon::d3d11_trace_binding &binding)
{
    if (binding.count < 4)
        return 0;
    if (binding.kind == "om_set_render_targets")
        return binding.values[1] != 0 ? binding.values[2] : 0;
    return binding.values[2] != 0 ? binding.values[3] : 0;
}

struct d3d11_replay_result
{
    std::uint64_t count = 0;
    std::uint32_t best_score = 0;
    std::uint32_t worst_score = 100;
    std::uint64_t replacements = 0;
    std::uint64_t binding_replacements = 0;
    std::array<std::uint64_t, 2> a_shape = {};
};

d3d11_replay_result replay_d3d11_matches(const twinmeleon::d3d11_runtime_preset &preset,
    const twinmeleon::d3d11_resource_trace &trace, bool verbose = false,
    bool binding_competition = true)
{
    using namespace twinmeleon;
    runtime_cluster_matcher matcher;
    d3d11_replay_result result;
    runtime_candidate_score accumulated, first_score, matched_score, snapshot_score;
    std::array<std::uint64_t, 2> a_shape = {}, output_shape = {}, snapshot_a = {}, snapshot_output = {};
    std::uint64_t first_resource = 0;
    const auto clear = [&]() noexcept {
        accumulated = {}; first_score = {}; first_resource = 0;
        a_shape = {}; output_shape = {};
    };
    for (const auto &binding : trace.bindings)
    {
        if (binding.snapshot)
            continue;
        d3d11_runtime_action_kind kind;
        std::array<std::uint64_t, 7> values = {};
        std::size_t count = 0;
        bool described_texture = false;
        if (binding.kind == "cs_set_shader_resources" ||
            binding.kind == "ps_set_shader_resources" ||
            binding.kind == "cs_set_unordered_access_views")
        {
            kind = binding.kind == "cs_set_shader_resources"
                ? d3d11_runtime_action_kind::cs_shader_resource :
                binding.kind == "ps_set_shader_resources"
                ? d3d11_runtime_action_kind::ps_shader_resource :
                d3d11_runtime_action_kind::cs_unordered_access;
            const auto resource = first_bound_resource(binding);
            const auto shape = trace.resources.find(resource);
            const auto flags = trace.resource_bind_flags.find(resource);
            described_texture = shape != trace.resources.end() && shape->second[0] == 3 &&
                shape->second[1] != 0 && shape->second[2] != 0 &&
                shape->second[3] == 1 && shape->second[4] == 1;
            // Match describe_srv/uav_texture: buffer views and texture arrays
            // do not supply a Texture2D description to the runtime matcher.
            values = {binding.values[0], binding.values[1], resource != 0 ? 1ULL : 0ULL,
                described_texture ? shape->second[1] : 0,
                described_texture ? shape->second[2] : 0,
                described_texture ? shape->second[5] : 0,
                described_texture && flags != trace.resource_bind_flags.end() ? flags->second : 0};
            count = 7;
        }
        else if (binding.kind == "cs_set_shader")
        {
            kind = d3d11_runtime_action_kind::cs_shader;
            values = {binding.values[0] != 0 ? 1ULL : 0ULL,
                binding.values[1], binding.values[2]};
            count = 3;
        }
        else if (binding.kind == "ps_set_shader")
        {
            kind = d3d11_runtime_action_kind::ps_shader;
            values = {binding.values[0] != 0 ? 1ULL : 0ULL, binding.values[1]};
            count = 2;
        }
        else if (binding.kind == "om_set_render_targets")
        {
            kind = d3d11_runtime_action_kind::om_render_targets;
            std::uint64_t occupied = 0;
            for (std::uint64_t index = 0; index < binding.values[1]; ++index)
                occupied += binding.values[2 + index * 2] != 0;
            const std::uint64_t depth = 2 + binding.values[1] * 2;
            if (binding.count > depth)
                occupied += binding.values[depth] != 0;
            values = {binding.values[0], occupied == 0 ? 1ULL : 0ULL, occupied};
            count = 3;
            // The production OM callback describes its first RTV separately
            // from the three event arguments. Replay must retain that same
            // resource metadata; count remains 3, not a fabricated SRV event.
            const auto resource = first_bound_resource(binding);
            const auto shape = trace.resources.find(resource);
            const auto flags = trace.resource_bind_flags.find(resource);
            described_texture = shape != trace.resources.end() && shape->second[0] == 3 &&
                shape->second[1] != 0 && shape->second[2] != 0 &&
                shape->second[3] == 1 && shape->second[4] == 1;
            if (described_texture)
            {
                values[3] = shape->second[1]; values[4] = shape->second[2];
                values[5] = shape->second[5];
                values[6] = flags != trace.resource_bind_flags.end() ? flags->second : 0;
            }
        }
        else
            continue;
        const auto matches = [&](std::size_t index) noexcept {
            runtime_candidate_score score;
            const auto *token = preset.token(index);
            if (token == nullptr || !preset.matches(index, kind,
                    std::span<const std::uint64_t>(values.data(), count), &score))
                return false;
            bool related = true;
            using relation = d3d11_runtime_resource_relation;
            if (token->relation == relation::same_dimensions_as_a)
                related = a_shape[0] != 0 && values[3] == a_shape[0] && values[4] == a_shape[1];
            else if (token->relation == relation::larger_than_a)
                related = a_shape[0] != 0 && values[3] > a_shape[0] && values[4] > a_shape[1];
            else if (token->relation == relation::same_dimensions_as_output)
                related = output_shape[0] != 0 && values[3] == output_shape[0] && values[4] == output_shape[1];
            if ((token->relation_mode == runtime_condition_mode::required && !related) ||
                !preset.preferred_score_passes(index, score, related))
                return false;
            matched_score = preset.include_relation_score(index, score, related);
            return true;
        };
        const auto resource = described_texture ? first_bound_resource(binding) : 0;
        const auto next = matcher.next_token();
        if (first_resource != 0 && resource != 0 && resource != first_resource &&
            preset.token(0)->relation == d3d11_runtime_resource_relation::any && matches(0))
        {
            const runtime_candidate_competition competition = {
                runtime_candidate_phase::provisional, runtime_candidate_phase::provisional,
                matched_score.maximum != 0 ? runtime_candidate_tie::keep_earlier : runtime_candidate_tie::take_later,
                next <= preset.capture_a_index(),
                runtime_candidate_identity_replaceable(next, [&](std::size_t index) noexcept {
                    return preset.token(index)->bind_role != d3d11_runtime_resource_role::none;
                })};
            if (runtime_replace_unfinished_candidate(matcher,
                    matched_score.maximum != 0 ? matched_score : runtime_candidate_progress_score(1, preset.action_count()),
                    matched_score.maximum != 0 ? first_score : runtime_candidate_progress_score(next, preset.action_count()),
                    competition, clear))
                ++result.replacements;
        }
        const auto observed = matcher.observe(preset.action_count(),
            [&](std::size_t token) noexcept { return preset.is_cluster_start(token); }, matches,
            [&]() noexcept { clear(); return true; },
            [&](std::size_t) noexcept {
                snapshot_score = accumulated; snapshot_a = a_shape; snapshot_output = output_shape;
            },
            [&](std::size_t index) noexcept {
                const auto role = preset.token(index)->bind_role;
                if (role != d3d11_runtime_resource_role::none && !described_texture)
                    return runtime_token_acceptance::bind_failed;
                if (verbose)
                    std::cout << "  accepted action=" << binding.action << " token=" << index
                        << " resource=" << resource << " shape=" << values[3] << 'x' << values[4]
                        << " format=" << values[5] << " score=" << matched_score.score
                        << '/' << matched_score.maximum << '\n';
                if (index == 0) { first_resource = resource; first_score = matched_score; }
                accumulated.score += matched_score.score;
                accumulated.maximum += matched_score.maximum;
                if (role == d3d11_runtime_resource_role::capture_a) a_shape = {values[3], values[4]};
                if (role == d3d11_runtime_resource_role::output_extent) output_shape = {values[3], values[4]};
                return runtime_token_acceptance::accepted;
            },
            [&](std::size_t) noexcept {
                accumulated = snapshot_score; a_shape = snapshot_a; output_shape = snapshot_output;
            }, clear,
            [&]() noexcept { return matched_score; },
            [&](std::size_t index) noexcept {
                return binding_competition && preset.scores_live_occurrences() &&
                    preset.token(index)->bind_role == d3d11_runtime_resource_role::output_extent &&
                    index < preset.capture_b_index();
            });
        if (observed.outcome == runtime_cluster_outcome::candidate_completed)
        {
            ++result.count;
            result.a_shape = a_shape;
            result.best_score = (std::max)(result.best_score, runtime_normalized_score(accumulated));
            result.worst_score = (std::min)(result.worst_score, runtime_normalized_score(accumulated));
            clear();
        }
    }
    result.binding_replacements = matcher.binding_replacements();
    return result;
}
}

void test_capture_site_policy()
{
    using namespace twinmeleon;
    const resource_chain_surface color = {1280,720,10,d3d11_resource_capabilities(40)};
    const resource_chain_surface descriptor_color = {1280,720,10,1};
    require(color.capabilities == descriptor_color.capabilities);
    const resource_chain_surface output = {1920,1080,10,1};
    resource_chain_site_scope scope;
    scope.effect_begin = 50; scope.output_begin = 80;
    scope.output_resource = 3; scope.output = scope.display = output;
    scope.input_related = {1}; scope.output_related = {3,4};
    std::vector<resource_chain_capture_site> inputs = {
        {0,12,1,color}, {1,20,2,{1280,720,54,2}}, {2,40,1,color},
        {3,50,8,color}, {4,70,9,color},
    };
    std::vector<resource_chain_capture_site> outputs = {
        {5,80,3,output}, {6,81,4,{640,360,26,4}}, {7,90,3,output},
        {8,79,10,output},
    };
    bool limited = false;
    const auto pairs = pair_capture_sites(inputs, outputs, scope, 32, limited);
    require(!limited && pairs.size() == 4 && pairs.front().a.anchor == 2 &&
        pairs.front().b.anchor == 5);
    // Physical anchor indices belong to each API. Identical decoded surfaces,
    // chronology and resource links must yield identical pairing and scores.
    auto descriptor_inputs = inputs, descriptor_outputs = outputs;
    for (auto &site : descriptor_inputs)
    {
        site.anchor += 100;
        if (site.resource == 1) site.surface = descriptor_color;
    }
    for (auto &site : descriptor_outputs) site.anchor += 100;
    const auto descriptor_pairs = pair_capture_sites(descriptor_inputs,
        descriptor_outputs, scope, 32, limited);
    require(descriptor_pairs.size() == pairs.size());
    for (std::size_t index = 0; index < pairs.size(); ++index)
        require(pairs[index].a.resource == descriptor_pairs[index].a.resource &&
            pairs[index].b.resource == descriptor_pairs[index].b.resource &&
            pairs[index].a.anchor + 100 == descriptor_pairs[index].a.anchor &&
            pairs[index].b.anchor + 100 == descriptor_pairs[index].b.anchor &&
            pairs[index].score == descriptor_pairs[index].score);
    // Same-resource effects and low-resolution/different-format outputs are
    // legal candidates. Unknown relation/format is low evidence, not a veto.
    const auto in_place = pair_capture_sites({{0,40,3,color}},
        {{1,80,3,output}}, scope, 32, limited);
    require(in_place.size() == 1 && in_place.front().a.resource == in_place.front().b.resource);
    const auto uncertain = pair_capture_sites({{0,40,20,{1,1,0,0}}},
        {{1,80,21,{32,16,0,0}}}, scope, 32, limited);
    require(uncertain.size() == 1);
    require(pair_capture_sites({}, outputs, scope, 32, limited).empty());
    require(pair_capture_sites(inputs, {}, scope, 32, limited).empty());
    std::vector<resource_chain_capture_site> many;
    for (std::size_t index = 0; index < 40; ++index)
        many.push_back({index,index,100 + index,{1,1,0,0}});
    many.push_back({100,45,1,color});
    const auto capped = rank_capture_sites(many, scope, true, 32, limited);
    require(limited && capped.size() == 32 && capped.front().resource == 1);
    // Compiler evidence is also a shared soft score. Preserve the strongest
    // representative without hiding any observed anchor uncertainty.
    resource_chain_ranked_program recurrent;
    recurrent.observe(0, 50, {}, "strong", output);
    recurrent.observe(1, 30, {false,false,false,false}, "weak", output);
    recurrent.observe(2, 40, {}, "middle", output);
    require(recurrent.recurrence.stable() && recurrent.program == "strong" &&
        recurrent.score == 50 && !recurrent.evidence.source_identity_known &&
        !recurrent.evidence.output_version_known && !recurrent.evidence.accesses_complete);
    resource_chain_ranked_program separate_uncertainties;
    separate_uncertainties.observe(0, 40, {false,true,true,false}, "one", output);
    separate_uncertainties.observe(1, 40, {true,false,true,false}, "two", output);
    require(separate_uncertainties.score == 60); // union of both unknown facts
    require(resource_chain_anchor_evidence{false,false,false,false}.score() == 0);
}

void run_resource_chain_candidates_tests()
{
    using namespace twinmeleon;
    test_capture_site_policy();
    test_generated_preset_workflow();
    const std::vector<resource_chain_pass> d3d12_passes = {
        {10, {1}, {2}, true},
        {14, {2}, {3}, true},
        {20, {3}, {1}, true},
    };
    const auto d3d12 = discover_resource_chain_candidates(d3d12_passes);
    const auto unwritten = discover_unwritten_reads({
        {1, {7, 0}, {8}, false}, {2, {7, 8, 9}, {9}, false},
        {3, {9}, {10}, false}});
    require(unwritten.size() == 2 && unwritten[0].consumer == 0 &&
        unwritten[0].resource == 7 && unwritten[1].consumer == 1 &&
        unwritten[1].resource == 9);
    const auto cleared = discover_unwritten_reads({
        {1, {}, {7}, true, 0, true}, {2, {7}, {8}, false}});
    require(cleared.size() == 1 && cleared.front().resource == 7);

    // No target name, shader difference, extension, action distance or absolute
    // resource identity. ON's cleared output has no public content producer;
    // OFF fills the same output by a public copy. Discovery must retain the
    // peripheral candidate and choose the input AFTER its last visible write.
    const auto peripheral_directory = std::filesystem::temp_directory_path() /
        ("twinmeleon-d3d11-peripheral-" + std::to_string(GetCurrentProcessId()));
    require(std::filesystem::create_directory(peripheral_directory));
    std::vector<std::filesystem::path> peripheral_files;
    for (const bool enabled : {false, true})
        for (std::size_t frame = 0; frame < resource_chain_sweep_frames; ++frame)
        {
            using action = std::pair<std::string, std::string>;
            std::vector<action> actions = {
                {"resource_definition", "1,3,640,360,1,1,10,1,0,0,168"},
                {"resource_definition", "2,3,1280,720,1,1,10,1,0,0,168"},
                {"resource_definition", "3,3,1280,720,1,1,28,1,0,0,168"},
                {"clear_uav_float", "2,100,0,0,0,0"},
                {"ps_set_shader_resources", "0,1,1,1,100"},
                {"initial_binding_snapshot", ""},
                {"om_set_render_targets", "1,1,1,100,0,0,0"},
                {"draw_instanced", "4,1,0,0"}};
            if (!enabled) actions.emplace_back("copy_resource", "2,1");
            actions.emplace_back("om_set_render_targets",
                "8,8,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0");
            actions.emplace_back("cs_set_shader_resources", "0,1,1,2,100");
            actions.emplace_back("initial_binding_snapshot", "");
            actions.emplace_back("cs_set_shader_resources", "0,1,1,2,100");
            actions.emplace_back("cs_set_unordered_access_views", "0,1,1,3,100,4294967295");
            actions.emplace_back("cs_set_shader", "1,0,222");
            actions.emplace_back("dispatch", "160,90,1");
            actions.emplace_back("present_target", "3");
            const std::string label = enabled ? "ON" : "OFF";
            const auto id = enabled ? 124 : 123;
            const auto path = peripheral_directory / ("Twinmeleon.D3D11Probe." + label +
                ".Sweep." + std::to_string(id) + ".Frame." + std::to_string(frame) + ".jsonl");
            peripheral_files.push_back(path);
            std::ofstream file(path, std::ios::binary);
            file << "{\"api\":\"d3d11\",\"capture\":\"" << label << "\",\"frame_id\":"
                << 100 + frame << ",\"action_count\":" << actions.size()
                << ",\"overflowed\":false,\"coverage_incomplete\":false,"
                << "\"observer_events_dropped\":0,\"sweep_id\":" << id
                << ",\"sweep_frame\":" << frame << "}\n";
            for (std::size_t index = 0; index < actions.size(); ++index)
            {
                const auto &[kind, values] = actions[index];
                const auto count = values.empty() ? 0 : 1 + std::count(values.begin(), values.end(), ',');
                file << "{\"type\":\"action\",\"i\":" << index << ",\"kind\":\""
                    << kind << "\",\"v\":[" << values << "],\"n\":" << count << "}\n";
            }
            file << "{\"complete\":true}\n";
            require(file.good());
        }
    const auto peripheral_generated = generate_d3d11_resource_chain_presets(
        peripheral_directory.wstring(), 123, 124);
    require(peripheral_generated.error.empty() && peripheral_generated.candidates.size() == 1);
    const auto &peripheral_program = peripheral_generated.candidates.front().program;
    require(peripheral_program.find("action=ps_shader_resource|0,1,1,640,360,10,168|bind=a") !=
        std::string::npos && peripheral_program.find("capture_a=before_cluster,1") != std::string::npos &&
        peripheral_program.find("action=om_render_targets|8,1,0") != std::string::npos &&
        peripheral_program.find("action=cs_shader_resource|0,1,1,1280,720,10,168|bind=b") !=
        std::string::npos);
    for (const auto &path : peripheral_files) require(std::filesystem::remove(path));
    require(std::filesystem::remove(peripheral_directory));
    bool found_cycle = false;
    for (const auto &candidate : d3d12)
        found_cycle |= candidate.kind == resource_chain_kind::same_resource &&
            candidate.first == 0 && candidate.last == 2 && candidate.input == 1;
    require(found_cycle);

    // Input and output are different resources; their sizes are intentionally
    // absent from the API-neutral graph and must not be required to match.
    d3d11_resource_chain_adapter d3d11;
    const std::array<std::uint64_t, 5> read_input = {0, 1, 1, 7, 123};
    const std::array<std::uint64_t, 6> write_first = {0, 1, 1, 8, 456, UINT32_MAX};
    const std::array<std::uint64_t, 5> read_output = {0, 1, 1, 8, 789};
    const std::array<std::uint64_t, 6> write_second = {0, 1, 1, 9, 456, UINT32_MAX};
    d3d11.observe(11, "cs_set_shader_resources", read_input);
    d3d11.observe(12, "cs_set_unordered_access_views", write_first);
    const std::array<std::uint64_t, 3> compute_shader = {1, 0, 12345};
    d3d11.observe(12, "cs_set_shader", compute_shader);
    d3d11.observe(13, "dispatch", {});
    d3d11.observe(14, "cs_set_shader_resources", read_output);
    d3d11.observe(15, "cs_set_unordered_access_views", write_second);
    d3d11.observe(16, "dispatch", {});
    const auto d3d11_candidates = discover_resource_chain_candidates(d3d11.passes());
    bool found_handoff = false;
    for (const auto &candidate : d3d11_candidates)
        found_handoff |= candidate.kind == resource_chain_kind::handoff &&
            candidate.first == 0 && candidate.last == 1 &&
            candidate.input == 7 && candidate.output == 8 &&
            !candidate.bindings_complete;
    require(found_handoff);
    require(d3d11.passes()[0].shader_hash == 12345);

    const std::vector<resource_chain_pass> effect_versions = {
        {1, {1}, {2}, true, 101},
        {2, {2}, {3}, true, 102},
        {3, {}, {4}, true, 0},
        {4, {3}, {5}, true, 103},
        {5, {2}, {6}, true, 0},
        {6, {4}, {7}, true, 0},
        {7, {8}, {2}, true, 0},
    };
    const auto effect_edges = discover_effect_output_edges(
        effect_versions, {101, 102});
    require(effect_edges.size() == 2 &&
        effect_edges[0].producer == 0 && effect_edges[0].consumer == 1 &&
        effect_edges[0].resource == 2 && !effect_edges[0].overwritten_before_read &&
        effect_edges[1].producer == 1 && effect_edges[1].consumer == 3 &&
        effect_edges[1].resource == 3 && !effect_edges[1].overwritten_before_read);
    const auto overwritten_edge = discover_effect_output_edges(
        {{1, {}, {2}, true, 101}, {2, {}, {2}, true, 0},
            {3, {2}, {3}, true, 0}}, {101});
    require(overwritten_edge.size() == 1 &&
        overwritten_edge[0].consumer == 3 &&
        overwritten_edge[0].overwritten_before_read);

    // P08: the API is absent from resource-flow decisions. The same decoded
    // observations must produce the same first reader and shared/OFF exit,
    // including an effect that reads its own intermediate before that exit.
    d3d11_resource_chain_adapter paired_api;
    paired_api.observe(0, "initial_binding_snapshot", {});
    const auto compute_pass = [&](std::size_t action, std::uint64_t input,
        std::uint64_t output, std::uint64_t hash) {
        paired_api.observe(action - 3, "cs_set_shader_resources",
            std::array<std::uint64_t, 5>{0, 1, 1, input, input + 100});
        paired_api.observe(action - 2, "cs_set_unordered_access_views",
            std::array<std::uint64_t, 6>{0, 1, 1, output, output + 100, UINT32_MAX});
        paired_api.observe(action - 1, "cs_set_shader",
            std::array<std::uint64_t, 3>{1, 0, hash});
        paired_api.observe(action, "dispatch", {});
    };
    compute_pass(4, 1, 2, 101);
    compute_pass(8, 2, 3, 102);
    compute_pass(12, 2, 4, 201);
    const auto dx11_edges = discover_effect_output_edges(paired_api.passes(), {101, 102}, {201});
    const std::vector<resource_chain_pass> equivalent_descriptor_facts = {
        {4, {1}, {2}, true, 101}, {8, {2}, {3}, true, 102}, {12, {2}, {4}, true, 201},
    };
    const auto dx12_edges = discover_effect_output_edges(equivalent_descriptor_facts,
        {101, 102}, {201});
    require(dx11_edges.size() == 2 && dx11_edges.size() == dx12_edges.size());
    for (std::size_t index = 0; index < dx11_edges.size(); ++index)
    {
        const auto &a = dx11_edges[index];
        const auto &b = dx12_edges[index];
        require(a.producer == b.producer && a.consumer == b.consumer &&
            a.resource == b.resource && a.bindings_complete == b.bindings_complete &&
            a.overwritten_before_read == b.overwritten_before_read &&
            a.shared_consumer == b.shared_consumer &&
            a.shared_consumer_version_uncertain == b.shared_consumer_version_uncertain &&
            a.selected_shared_exit == b.selected_shared_exit);
        require(effect_output_resource_linked(paired_api.passes(), a, 4) ==
            effect_output_resource_linked(equivalent_descriptor_facts, b, 4));
    }
    require(dx11_edges[0].consumer == 1 && dx11_edges[0].shared_consumer == 2 &&
        dx11_edges[0].selected_shared_exit &&
        effect_output_resource_linked(paired_api.passes(), dx11_edges[0], 4) &&
        !effect_output_resource_linked(paired_api.passes(), dx11_edges[0], 3));
    require(dx11_edges[1].consumer == paired_api.passes().size() &&
        dx11_edges[1].shared_consumer == paired_api.passes().size() &&
        !dx11_edges[1].selected_shared_exit);

    const std::vector<resource_chain_pass> multiple_outputs = {
        {1, {1}, {2, 3}, true, 101}, {2, {}, {9}, true, 0},
        {3, {2}, {4}, true, 201}, {4, {3}, {5}, true, 202},
    };
    const auto ranked_outputs = discover_effect_output_edges(multiple_outputs, {101}, {201, 202});
    require(ranked_outputs.size() == 2 && ranked_outputs[0].selected_shared_exit &&
        !ranked_outputs[1].selected_shared_exit &&
        !ranked_outputs[0].shared_consumer_version_uncertain);
    // Replaced or incompletely observed versions are uncertainty, not an
    // invented absence of the effect. Do not boost a downstream B association.
    auto replaced_outputs = multiple_outputs;
    replaced_outputs[1].writes = {2};
    const auto replaced = discover_effect_output_edges(replaced_outputs, {101}, {201, 202});
    require(replaced.size() == 2 && replaced[0].selected_shared_exit &&
        replaced[0].overwritten_before_read && replaced[0].shared_consumer_version_uncertain &&
        !effect_output_resource_linked(replaced_outputs, replaced[0], 4));
    auto unknown_outputs = multiple_outputs;
    unknown_outputs[1].bindings_complete = false;
    const auto unknown = discover_effect_output_edges(unknown_outputs, {101}, {201, 202});
    require(unknown.size() == 2 && unknown[0].selected_shared_exit &&
        unknown[0].shared_consumer_version_uncertain &&
        !effect_output_resource_linked(unknown_outputs, unknown[0], 4));
    const auto without_shared_identity = discover_effect_output_edges(multiple_outputs, {101});
    require(without_shared_identity.size() == 2 &&
        !without_shared_identity[0].selected_shared_exit &&
        without_shared_identity[0].shared_consumer == multiple_outputs.size() &&
        effect_output_resource_linked(multiple_outputs, without_shared_identity[0], 4));
    const std::vector<resource_chain_pass> upstream_writers = {
        {4, {10}, {1}, true, 101}, {8, {11}, {1}, true, 102},
        {12, {12}, {1}, true, 201}, {16, {1}, {2}, true, 103},
    };
    require(latest_effect_input_writer(upstream_writers, 3, 16, {201}) == 1 &&
        latest_effect_input_writer(upstream_writers, 3, 8, {201}) == 0 &&
        !latest_effect_input_writer(upstream_writers, 3, 4, {201}) &&
        !latest_effect_input_writer(upstream_writers, 0, 16, {201}) &&
        !latest_effect_input_writer(upstream_writers, upstream_writers.size(), 16, {201}));
    // Anchor bounds are supplied by each API; identical decoded observations
    // must select identical upstream context without an API-specific search.
    require(latest_effect_input_writer(paired_api.passes(), 1, 8, {201}) ==
        latest_effect_input_writer(equivalent_descriptor_facts, 1, 8, {201}));

    // A rendering target binding alone is not a write. Without a draw event,
    // the adapter must not invent a producer or pretend the trace is complete.
    d3d11_resource_chain_adapter no_draw;
    const std::array<std::uint64_t, 6> rtv = {1, 1, 42, 321, 0, 0};
    no_draw.observe(20, "om_set_render_targets", rtv);
    require(no_draw.passes().empty());
    const std::array<std::uint64_t, 5> pixel_input = {0, 1, 1, 41, 123};
    no_draw.observe(21, "ps_set_shader_resources", pixel_input);
    const std::array<std::uint64_t, 2> pixel_shader = {1, 67890};
    no_draw.observe(21, "ps_set_shader", pixel_shader);
    no_draw.observe(22, "draw_instanced", {});
    require(no_draw.passes().size() == 1 &&
        no_draw.passes()[0].reads.contains(41) &&
        no_draw.passes()[0].writes.contains(42) &&
        no_draw.passes()[0].shader_hash == 67890);
    const std::array<std::uint64_t, 2> copy = {43, 42};
    no_draw.observe(23, "copy_resource", copy);
    require(no_draw.passes().size() == 2 &&
        no_draw.passes()[1].reads.contains(42) &&
        no_draw.passes()[1].writes.contains(43));

    // A live execution snapshot replaces stale SRV state (including D3D11's
    // implicit unbinds), and graphics-stage reads plus OM UAVs remain visible.
    d3d11_resource_chain_adapter execution;
    execution.observe(0, "initial_binding_snapshot", {});
    const std::array<std::uint64_t, 6> vertex_read = {1, 0, 1, 1, 51, 123};
    const std::array<std::uint64_t, 6> pixel_write = {0, 1, 1, 52, 456, UINT32_MAX};
    execution.observe(1, "graphics_shader_stage_resources", vertex_read);
    execution.observe(2, "om_set_unordered_access_views", pixel_write);
    execution.observe(3, "draw_instanced", {});
    require(execution.passes().size() == 1 &&
        execution.passes()[0].reads.contains(51) &&
        execution.passes()[0].writes.contains(52) &&
        execution.passes()[0].bindings_complete);
    execution.observe(4, "initial_binding_snapshot", {});
    execution.observe(5, "draw_instanced", {});
    require(execution.passes().size() == 2 &&
        execution.passes()[1].reads.empty() &&
        execution.passes()[1].writes.empty() &&
        execution.passes()[1].bindings_complete);

    const auto incomplete_path = std::filesystem::temp_directory_path() /
        ("twinmeleon-d3d11-dropped-" + std::to_string(GetCurrentProcessId()) + ".jsonl");
    {
        std::ofstream file(incomplete_path, std::ios::binary);
        file << "{\"api\":\"d3d11\",\"action_count\":0,\"overflowed\":false,"
                "\"observer_events_dropped\":1}\n"
                "{\"complete\":true}\n";
    }
    require(!read_d3d11_resource_trace(incomplete_path.wstring()).error.empty());
    {
        std::ofstream file(incomplete_path, std::ios::binary | std::ios::trunc);
        file << "{\"api\":\"d3d11\",\"capture\":\"ON\",\"action_count\":1,"
                "\"overflowed\":false,\"coverage_incomplete\":false,"
                "\"observer_events_dropped\":0}\n"
                "{\"type\":\"action\",\"i\":0,\"kind\":\"present_target\","
                "\"v\":[1,2],\"n\":1}\n"
                "{\"complete\":true}\n";
    }
    require(!read_d3d11_resource_trace(incomplete_path.wstring()).error.empty());
    {
        std::ofstream file(incomplete_path, std::ios::binary | std::ios::trunc);
        file << "{\"api\":\"d3d11\",\"capture\":\"ON\",\"action_count\":0,"
                "\"overflowed\":false,\"coverage_incomplete\":true,"
                "\"observer_events_dropped\":0}\n"
                "{\"complete\":true}\n";
    }
    require(!read_d3d11_resource_trace(incomplete_path.wstring()).error.empty());
    {
        std::ofstream file(incomplete_path, std::ios::binary | std::ios::trunc);
        file << "{\"api\":\"d3d11\",\"capture\":\"ON\",\"action_count\":1,"
                "\"overflowed\":false,\"coverage_incomplete\":false,"
                "\"observer_events_dropped\":0}\n"
                "{\"type\":\"action\",\"i\":0,\"kind\":\"execute_command_list\","
                "\"v\":[1,0],\"n\":2}\n"
                "{\"complete\":true}\n";
    }
    require(!read_d3d11_resource_trace(incomplete_path.wstring()).error.empty());
    {
        std::ofstream file(incomplete_path, std::ios::binary | std::ios::trunc);
        file << "{\"api\":\"d3d11\",\"capture\":\"ON\",\"action_count\":1,"
                "\"overflowed\":false,\"coverage_incomplete\":false,"
                "\"observer_events_dropped\":0}\n";
        std::array<std::uint64_t, 32> payload = {};
        for (std::size_t index = 0; index < payload.size(); ++index)
            payload[index] = index;
        std::array<char, 4096> encoded = {};
        const auto bytes = format_d3d11_action_line(encoded.data(), encoded.size(),
            0, "resource_definition", payload);
        require(bytes != 0);
        require(format_d3d11_action_line(encoded.data(), 24,
            0, "resource_definition", payload) == 0);
        require(format_d3d11_action_line(encoded.data(), encoded.size(),
            0, "resource_definition", payload) == bytes);
        file.write(encoded.data(), static_cast<std::streamsize>(bytes));
        file << "{\"complete\":true}\n";
    }
    require(read_d3d11_resource_trace(incomplete_path.wstring()).error.empty());
    {
        std::ofstream file(incomplete_path, std::ios::binary | std::ios::trunc);
        file << "{\"api\":\"d3d11\",\"capture\":\"ON\",\"action_count\":1,"
                "\"overflowed\":false,\"coverage_incomplete\":false,"
                "\"observer_events_dropped\":0}\n"
                "{\"type\":\"action\",\"i\":0,\"kind\":\"shader_stage_constant_buffers\","
                "\"v\":[32,0,14,14,0,0,0,0,0,0,0,0,0,0,0,0],\"n\":18}\n"
                "{\"complete\":true}\n";
    }
    require(!read_d3d11_resource_trace(incomplete_path.wstring()).error.empty());
    {
        std::ofstream file(incomplete_path, std::ios::binary | std::ios::trunc);
        file << "{\"api\":\"d3d11\",\"capture\":\"ON\",\"action_count\":0,"
                "\"overflowed\":false,\"observer_events_dropped\":0,"
                "\"sweep_id\":123,\"sweep_frame\":2}\n"
                "{\"complete\":true}\n";
    }
    const auto sweep = read_d3d11_resource_trace(incomplete_path.wstring());
    require(sweep.error.empty() && sweep.capture_label == "ON" &&
        sweep.sweep_id == 123 && sweep.sweep_frame == 2);
    std::filesystem::remove(incomplete_path);

    const auto sweep_directory = std::filesystem::temp_directory_path() /
        ("twinmeleon-d3d11-sweep-" + std::to_string(GetCurrentProcessId()) +
            "-" + std::to_string(GetTickCount64()));
    require(std::filesystem::create_directory(sweep_directory));
    std::array<std::filesystem::path, resource_chain_sweep_frames> sweep_files;
    for (std::size_t frame = 0; frame < sweep_files.size(); ++frame)
    {
        sweep_files[frame] = sweep_directory /
            ("Twinmeleon.D3D11Probe.ON.Sweep.123.Frame." +
                std::to_string(frame) + ".jsonl");
        std::ofstream file(sweep_files[frame], std::ios::binary);
        file << "{\"api\":\"d3d11\",\"capture\":\"ON\",\"frame_id\":"
             << 100 + frame << ",\"action_count\":4,\"overflowed\":false,"
                "\"coverage_incomplete\":false,"
                "\"observer_events_dropped\":0,\"sweep_id\":123,\"sweep_frame\":"
             << frame << "}\n"
                "{\"type\":\"action\",\"i\":0,\"kind\":\"initial_binding_snapshot\","
                "\"v\":[],\"n\":0}\n"
                "{\"type\":\"action\",\"i\":1,\"kind\":\"resource_definition\","
                "\"v\":[1,3,100,100,1,1,10],\"n\":7}\n"
                "{\"type\":\"action\",\"i\":2,\"kind\":\"dispatch\","
                "\"v\":[1,1,1],\"n\":3}\n"
                "{\"type\":\"action\",\"i\":3,\"kind\":\"present_target\","
                "\"v\":[1],\"n\":1}\n"
                "{\"complete\":true}\n";
    }
    const auto synthetic_frame = read_d3d11_resource_trace(sweep_files[0].wstring());
    require(synthetic_frame.observation_complete && synthetic_frame.present_resource == 1);
    require(read_d3d11_resource_sweep(sweep_directory.wstring(), "ON", 123).error.empty());
    std::filesystem::remove(sweep_files[2]);
    require(!read_d3d11_resource_sweep(sweep_directory.wstring(), "ON", 123).error.empty());
    std::filesystem::remove(sweep_files[0]);
    std::filesystem::remove(sweep_files[1]);
    std::filesystem::remove(sweep_directory);

    struct candidate { resource_chain_recurrence recurrence; int score = 0; };
    std::map<std::string, candidate> on, off;
    for (std::size_t frame = 0; frame < resource_chain_sweep_frames; ++frame)
    {
        on["stable"].recurrence.observe(frame);
        on["present-in-off"].recurrence.observe(frame);
        off["present-in-off"].recurrence.observe(frame);
    }
    on["single-frame"].recurrence.observe(0);
    const auto confirmed = stable_on_only_candidates(on, off, 20);
    require(confirmed.size() == 1 && confirmed.front()->first == "stable");

    // Both adapters share eligibility -> score -> limit, without changing
    // their difference evidence. A high score beyond lexicographic slot 20
    // must survive; incomplete/OFF candidates cannot inflate the total.
    on["stable"].score = 2;
    on["present-in-off"].score = 1000;
    on["single-frame"].score = 1000;
    for (int index = 0; index < 25; ++index)
    {
        auto &item = on["ranked-" + std::to_string(index)];
        item.score = 1;
        for (std::size_t frame = 0; frame < resource_chain_sweep_frames; ++frame)
            item.recurrence.observe(frame);
    }
    on["ranked-9"].score = 100;
    std::size_t qualified = 0;
    const auto rank = [&](std::size_t capacity) {
        return rank_recurrent_candidates(on,
            [&](const auto &item) { return !off.contains(item.first); },
            [](const candidate &item) { return item.score; }, capacity, qualified);
    };
    const auto ranked = rank(resource_chain_preview_capacity);
    require(qualified == 26 && ranked.size() == 20 &&
        ranked[0]->first == "ranked-9" && ranked[1]->first == "stable" &&
        ranked[2]->first == "ranked-0" && ranked[3]->first == "ranked-1");
    require(rank(0).empty() && qualified == 26);
    require(rank(100).size() == 26 && qualified == 26);

    std::array<wchar_t, 32768> replay_path = {};
    const auto length = GetEnvironmentVariableW(L"TWMN_D3D11_TRACE",
        replay_path.data(), static_cast<DWORD>(replay_path.size()));
    if (length != 0)
    {
        require(length < replay_path.size());
        const auto replay = read_d3d11_resource_trace(replay_path.data());
        require(replay.error.empty() && replay.action_count != 0);
        const auto discovered = discover_resource_chain_candidates(replay.passes);
        std::cout << "D3D11 shared graph: actions=" << replay.action_count
            << " passes=" << replay.passes.size()
            << " candidates=" << discovered.size() << '\n';
    }

    std::array<wchar_t, 32768> sweep_directory_path = {};
    const auto directory_length = GetEnvironmentVariableW(L"TWMN_D3D11_SWEEP_DIRECTORY",
        sweep_directory_path.data(), static_cast<DWORD>(sweep_directory_path.size()));
    if (directory_length != 0)
    {
        require(directory_length < sweep_directory_path.size());
        std::array<wchar_t, 32> on_id_text = {}, off_id_text = {};
        require(GetEnvironmentVariableW(L"TWMN_D3D11_ON_SWEEP", on_id_text.data(),
            static_cast<DWORD>(on_id_text.size())) != 0);
        require(GetEnvironmentVariableW(L"TWMN_D3D11_OFF_SWEEP", off_id_text.data(),
            static_cast<DWORD>(off_id_text.size())) != 0);
        const auto on_sweep = read_d3d11_resource_sweep(sweep_directory_path.data(),
            "ON", _wcstoui64(on_id_text.data(), nullptr, 10));
        const auto off_sweep = read_d3d11_resource_sweep(sweep_directory_path.data(),
            "OFF", _wcstoui64(off_id_text.data(), nullptr, 10));
        if (!on_sweep.error.empty() || !off_sweep.error.empty())
            std::cerr << "D3D11 sweep read: ON=" << on_sweep.error
                << " (" << on_sweep.frames[0].error << ", complete="
                << on_sweep.frames[0].observation_complete << ") OFF="
                << off_sweep.error << " (" << off_sweep.frames[0].error
                << ", complete=" << off_sweep.frames[0].observation_complete << ")\n";
        require(on_sweep.error.empty() && off_sweep.error.empty());
        const auto generated = generate_d3d11_resource_chain_presets(
            sweep_directory_path.data(), _wcstoui64(off_id_text.data(), nullptr, 10),
            _wcstoui64(on_id_text.data(), nullptr, 10));
        std::cout << "D3D11 generated candidates=" << generated.candidates.size()
            << "/" << generated.qualified_count
            << " error=" << generated.error << '\n';
        for (const auto &candidate : generated.candidates)
            std::cout << "  " << candidate.label << '\n';
        require(generated.error.empty() && !generated.candidates.empty());
        std::cout << "D3D11 highest-ranked program:\n"
            << generated.candidates.front().program;
        std::size_t on_replayable = 0, off_replayable = 0;
        std::uint64_t highest_replay_count = 0;
        std::uint64_t maximum_replay_count = 0;
        std::uint32_t highest_on_score = 0, highest_off_score = 0;
        std::array<bool, resource_chain_sweep_frames> binding_competition_verified = {};
        const bool g15_regression_pair = _wcstoui64(on_id_text.data(), nullptr, 10) == 277338375 &&
            _wcstoui64(off_id_text.data(), nullptr, 10) == 277330406;
        for (const auto &candidate : generated.candidates)
        {
            d3d11_runtime_preset preset;
            require(preset.load_content(candidate.program).loaded);
            bool all_on = true, any_off = false;
            for (const auto &frame : on_sweep.frames)
            {
                const auto replay = replay_d3d11_matches(preset, frame,
                    &candidate == &generated.candidates.front() && &frame == &on_sweep.frames.front());
                all_on &= replay.count != 0;
                maximum_replay_count = (std::max)(maximum_replay_count, replay.count);
                if (g15_regression_pair && replay.binding_replacements != 0)
                {
                    const auto without = replay_d3d11_matches(preset, frame, false, false);
                    binding_competition_verified[&frame - on_sweep.frames.data()] |=
                        replay.count != 0 && replay.best_score > without.best_score;
                }
                if (&candidate == &generated.candidates.front())
                {
                    const auto without = replay_d3d11_matches(preset, frame, false, false);
                    std::cout << "  ON without binding competition: count=" << without.count
                        << " best=" << without.best_score << '\n';
                    if (g15_regression_pair)
                    {
                        require(replay.count != 0 && replay.best_score > highest_off_score);
                        if (replay.a_shape != std::array<std::uint64_t, 2>{1116,628})
                            std::cerr << "Generated first candidate selected auxiliary A "
                                << replay.a_shape[0] << 'x' << replay.a_shape[1]
                                << " instead of the accepted 1116x628 frame input.\n";
                        require(replay.a_shape == std::array<std::uint64_t, 2>{1116,628});
                    }
                    highest_replay_count = (std::max)(highest_replay_count, replay.count);
                    highest_on_score = (std::max)(highest_on_score, replay.best_score);
                    std::cout << "  ON ranked: best=" << replay.best_score << " worst=" << replay.worst_score
                        << " replacements=" << replay.replacements
                        << " binding-replacements=" << replay.binding_replacements
                        << " A=" << replay.a_shape[0] << 'x' << replay.a_shape[1] << '\n';
                }
            }
            for (const auto &frame : off_sweep.frames)
            {
                const auto replay = replay_d3d11_matches(preset, frame);
                any_off |= replay.count != 0;
                if (&candidate == &generated.candidates.front())
                    highest_off_score = (std::max)(highest_off_score, replay.best_score);
            }
            on_replayable += all_on;
            off_replayable += any_off;
            std::cout << "  Candidate replay: " << candidate.label
                << " all-ON=" << all_on << " any-OFF=" << any_off << '\n';
        }
        std::cout << "D3D11 runtime-token replay: all-ON=" << on_replayable
            << " any-OFF=" << off_replayable << " first-max-per-frame="
            << highest_replay_count << " all-max-per-frame="
            << maximum_replay_count << " ON-best=" << highest_on_score
            << " OFF-best=" << highest_off_score << '\n';
        // ON-only shader or opaque peripheral evidence supplies the boundary.
        // Resource format/geometry remain graded rather than exact gates.
        const bool peripheral = generated.candidates.front().program.find(
            "scope_label=Discovered opaque-work peripheral boundary") != std::string::npos;
        // An OFF public blit can share the same SRV/unbind coordinates as an
        // opaque ON producer. Its images may then be identical. Difference
        // evidence belongs to discovery; do not claim the sparse runtime
        // grammar proves the producer exists or force an extent veto here.
        require(on_replayable != 0 && highest_on_score >= highest_off_score);
        if (!peripheral) require(highest_on_score > highest_off_score);
        if (g15_regression_pair)
            require(on_replayable == generated.candidates.size() && off_replayable == 0 &&
                std::all_of(binding_competition_verified.begin(), binding_competition_verified.end(),
                    [](bool value) { return value; }));
        std::array<wchar_t, 32768> export_directory = {};
        if (GetEnvironmentVariableW(L"TWMN_D3D11_GENERATED_DIRECTORY", export_directory.data(),
                static_cast<DWORD>(export_directory.size())) != 0)
        {
            std::wstring saved;
            const auto save_error = write_confirmed_preset(export_directory.data(),
                "G15.DLSS.d3d11.twab", generated.candidates.front().program, saved);
            if (!save_error.empty()) std::cerr << save_error << '\n';
            require(save_error.empty());
            std::wcout << L"Exported generated DX11 preview: " << saved << L'\n';
            for (std::size_t i = 0; i < generated.candidates.size(); ++i)
            {
                const auto name = "Generated.Candidate." + std::to_string(i + 1) + ".d3d11.twab";
                const auto error = write_confirmed_preset(export_directory.data(), name,
                    generated.candidates[i].program, saved);
                if (!error.empty()) std::cerr << error << '\n';
                require(error.empty());
            }
        }
        std::set<std::uint64_t> stable_on_shader_hashes;
        for (const auto &pass : on_sweep.frames[0].passes)
            if (pass.shader_hash != 0)
                stable_on_shader_hashes.insert(pass.shader_hash);
        for (std::size_t frame = 1; frame < on_sweep.frames.size(); ++frame)
        {
            std::set<std::uint64_t> current;
            for (const auto &pass : on_sweep.frames[frame].passes)
                if (pass.shader_hash != 0)
                    current.insert(pass.shader_hash);
            std::erase_if(stable_on_shader_hashes,
                [&](std::uint64_t hash) { return !current.contains(hash); });
        }
        for (const auto &frame : off_sweep.frames)
            for (const auto &pass : frame.passes)
                stable_on_shader_hashes.erase(pass.shader_hash);
        std::cout << "D3D11 stable ON-only shader hashes="
            << stable_on_shader_hashes.size() << '\n';
        for (std::size_t frame = 0; frame < on_sweep.frames.size(); ++frame)
        {
            const auto &trace = on_sweep.frames[frame];
            const auto edges = discover_effect_output_edges(
                trace.passes, stable_on_shader_hashes);
            std::size_t texture_edges = 0;
            std::size_t terminal_edges = 0;
            std::size_t overwritten_edges = 0;
            for (const auto &edge : edges)
            {
                if (const auto shape = trace.resources.find(edge.resource);
                    shape != trace.resources.end() && shape->second[0] == 3)
                    ++texture_edges;
                if (edge.consumer == trace.passes.size() &&
                    !edge.overwritten_before_read)
                    ++terminal_edges;
                if (edge.overwritten_before_read)
                    ++overwritten_edges;
                if (frame == 0)
                {
                    std::cout << "  ON output action="
                        << trace.passes[edge.producer].action << " resource="
                        << edge.resource;
                    if (const auto shape = trace.resources.find(edge.resource);
                        shape != trace.resources.end())
                        std::cout << " extent=" << shape->second[1] << 'x'
                            << shape->second[2];
                    std::cout << " first reader action="
                        << (edge.consumer == trace.passes.size() ? 0 :
                            trace.passes[edge.consumer].action)
                        << " overwritten=" << edge.overwritten_before_read
                        << '\n';
                }
            }
            std::cout << "ON frame " << frame << " version-aware effect edges="
                << edges.size() << " textures=" << texture_edges
                << " terminal=" << terminal_edges
                << " overwritten=" << overwritten_edges << '\n';

            // Offline-only diagnostic: follow the last observed writer of each
            // resource backwards from the actual present surface. A bound SRV
            // is still only a possible read, never proof of pixel contribution.
            std::set<std::uint64_t> needed = {trace.present_resource};
            std::set<std::uint64_t> linked_on_hashes;
            std::size_t linked_passes = 0;
            std::size_t linked_on_outputs = 0;
            for (std::size_t index = trace.passes.size(); index-- > 0;)
            {
                const auto &pass = trace.passes[index];
                std::vector<std::uint64_t> outputs;
                for (const auto resource : pass.writes)
                    if (needed.contains(resource))
                        outputs.push_back(resource);
                if (outputs.empty())
                    continue;
                ++linked_passes;
                if (frame == 0)
                {
                    std::cout << "  present ancestry action=" << pass.action
                        << " hash=" << pass.shader_hash << " writes=";
                    for (const auto resource : outputs)
                    {
                        std::cout << resource;
                        if (const auto shape = trace.resources.find(resource);
                            shape != trace.resources.end())
                            std::cout << '(' << shape->second[1] << 'x'
                                << shape->second[2] << ')';
                        std::cout << ',';
                    }
                    std::cout << " reads=";
                    for (const auto resource : pass.reads)
                        std::cout << resource << ',';
                    std::cout << '\n';
                }
                if (stable_on_shader_hashes.contains(pass.shader_hash))
                {
                    linked_on_hashes.insert(pass.shader_hash);
                    linked_on_outputs += outputs.size();
                    std::cout << "  present-linked ON action=" << pass.action
                        << " hash=" << pass.shader_hash << " outputs=";
                    for (const auto resource : outputs)
                        std::cout << resource << ',';
                    std::cout << '\n';
                }
                for (const auto resource : outputs)
                    needed.erase(resource);
                needed.insert(pass.reads.begin(), pass.reads.end());
            }
            std::cout << "ON frame " << frame << " present resource="
                << trace.present_resource << " linked passes=" << linked_passes
                << " linked ON hashes=" << linked_on_hashes.size()
                << " linked ON outputs=" << linked_on_outputs
                << " unresolved roots=" << needed.size() << '\n';
        }
        struct grouped_candidate { resource_chain_recurrence recurrence; };
        std::map<std::string, grouped_candidate> on_groups, off_groups;
        std::map<std::string, grouped_candidate> on_textures, off_textures;
        std::map<std::string, grouped_candidate> on_shader_textures, off_shader_textures;
        const auto collect = [](const auto &sweep, auto &groups, auto &textures,
            auto &shader_textures,
            const char *label) {
            for (std::size_t frame = 0; frame < sweep.frames.size(); ++frame)
            {
                const auto &trace = sweep.frames[frame];
                const auto candidates = discover_resource_chain_candidates(trace.passes);
                for (const auto &candidate : candidates)
                {
                    const auto input = trace.resources.find(candidate.input);
                    const auto output = trace.resources.find(candidate.output);
                    if (input == trace.resources.end() || output == trace.resources.end())
                        continue;
                    std::string signature = candidate.kind == resource_chain_kind::same_resource
                        ? "same" : "handoff";
                    for (const auto value : input->second)
                        signature += ':' + std::to_string(value);
                    signature += "->";
                    for (const auto value : output->second)
                        signature += ':' + std::to_string(value);
                    groups[signature].recurrence.observe(frame);
                    if (input->second[0] == 3 && output->second[0] == 3)
                    {
                        textures[signature].recurrence.observe(frame);
                        const auto producer_hash = trace.passes[candidate.first].shader_hash;
                        const auto consumer_hash = trace.passes[candidate.last].shader_hash;
                        if (producer_hash != 0 && consumer_hash != 0)
                        {
                            signature += ":p" + std::to_string(producer_hash) +
                                ":c" + std::to_string(consumer_hash);
                            shader_textures[signature].recurrence.observe(frame);
                        }
                    }
                }
                std::cout << label << " frame " << frame << ": actions=" << trace.action_count
                    << " passes=" << trace.passes.size() << " candidates="
                    << candidates.size() << '\n';
            }
        };
        collect(on_sweep, on_groups, on_textures, on_shader_textures, "ON");
        collect(off_sweep, off_groups, off_textures, off_shader_textures, "OFF");
        const auto distinct = stable_on_only_candidates(on_groups, off_groups, on_groups.size());
        const auto texture_distinct = stable_on_only_candidates(
            on_textures, off_textures, on_textures.size());
        const auto shader_distinct = stable_on_only_candidates(
            on_shader_textures, off_shader_textures, on_shader_textures.size());
        std::cout << "D3D11 shape-only groups: ON=" << on_groups.size()
            << " OFF=" << off_groups.size() << " stable ON-only=" << distinct.size()
            << " texture-only=" << texture_distinct.size() << '\n';
        std::cout << "D3D11 shader-anchored texture groups: ON=" << on_shader_textures.size()
            << " OFF=" << off_shader_textures.size() << " stable ON-only="
            << shader_distinct.size() << '\n';
        std::size_t shown = 0;
        for (const auto *entry : shader_distinct)
        {
            std::cout << "  " << entry->first << '\n';
            if (++shown == 20)
                break;
        }
    }
}
