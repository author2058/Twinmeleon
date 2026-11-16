#define NOMINMAX
#include "../src/discovery/d3d12_runtime_preset.hpp"
#include "../src/discovery/d3d12_provisional_anchor.hpp"
#include "../src/discovery/d3d12_input_origins.hpp"
#include "../src/discovery/d3d12_capture_safety.hpp"
#include "../src/discovery/runtime_cluster_matcher.hpp"
#include <Windows.h>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

// Replay adapters supply recorded identities instead of COM pointers. There is
// intentionally no GPU-success assertion. Product parser/scoring/cluster code
// is linked directly, not reimplemented in Python.
bool run_recorded_match_replay()
{
    std::array<wchar_t, 32768> input_path{}, preset_path{};
    if (!GetEnvironmentVariableW(L"TWMN_MATCH_REPLAY_INPUT", input_path.data(),
            static_cast<DWORD>(input_path.size()))) return false;
    if (!GetEnvironmentVariableW(L"TWMN_MATCH_REPLAY_PRESET", preset_path.data(),
            static_cast<DWORD>(preset_path.size()))) std::exit(2);
    using namespace twinmeleon;
    d3d12_runtime_preset preset;
    if (!preset.load(preset_path.data()).loaded || preset.condition_count() != 0 ||
        preset.capture_a_uses_lookback_selector()) std::exit(3);
    if (preset.token(preset.capture_a_index())->kind != d3d12_runtime_action_kind::dispatch ||
        preset.token(preset.capture_b_index())->kind != d3d12_runtime_action_kind::dispatch)
    {
        std::cout << "{\"verified\":false,\"reason\":\"capture boundary needs barrier-call grouping absent from this trace schema\",\"pairs\":null}\n";
        return true;
    }
    std::ifstream input{std::filesystem::path(input_path.data()), std::ios::binary};
    if (!input) std::exit(4);
    runtime_cluster_matcher matcher;
    d3d12_input_origins<std::uint64_t> origins;
    std::map<std::uint64_t, D3D12_RESOURCE_DESC> descriptions;
    std::array<std::uint64_t, 64> roles{}, snapshot{};
    d3d12_runtime_preferred_score origin_score{}, matched_score{};
    std::uint64_t origin = 0, a_seq = 0, a = 0, b = 0, selected = 0;
    std::uint64_t starts = 0, replacements = 0, missing = 0, conflicts = 0, pairs = 0;
    std::uint64_t score = 0, maximum = 0, snapshot_score = 0, snapshot_maximum = 0;
    unsigned frame = 0, list = 0;
    unsigned present_width = 0, present_height = 0;
    bool first_result = true;
    std::ostringstream results;
    std::ostringstream mismatches;
    for (std::string line; std::getline(input, line);)
    {
        std::istringstream row(line);
        char tag;
        row >> tag;
        if (tag == 'P')
        {
            row >> present_width >> present_height;
            if (preset.surface_follows_present() && (!present_width || !present_height)) std::exit(7);
            continue;
        }
        if (tag == 'L')
        {
            row >> frame >> list;
            matcher.reset(); roles.fill(0); origin = 0; a = 0; b = 0;
            origins.clear();
            descriptions.clear();
            continue;
        }
        if (tag == 'R')
        {
            std::array<std::uint64_t, 10> fields{};
            for (auto &field : fields) row >> field;
            if (!row) std::exit(5);
            auto &desc = descriptions[fields[0]];
            desc.Dimension = static_cast<D3D12_RESOURCE_DIMENSION>(fields[1]);
            desc.Width = fields[2]; desc.Height = static_cast<UINT>(fields[3]);
            desc.DepthOrArraySize = static_cast<UINT16>(fields[4]);
            desc.MipLevels = static_cast<UINT16>(fields[5]);
            desc.Format = static_cast<DXGI_FORMAT>(fields[6]);
            desc.Flags = static_cast<D3D12_RESOURCE_FLAGS>(fields[7]);
            desc.Alignment = fields[8]; desc.SampleDesc.Count = static_cast<UINT>(fields[9]);
            continue;
        }
        std::uint64_t seq, resource;
        unsigned kind_value;
        std::size_t count, binding_count;
        row >> seq >> kind_value >> resource >> count;
        std::vector<std::uint64_t> values(count);
        for (auto &value : values) row >> value;
        row >> binding_count;
        struct binding { unsigned root, offset, view; std::uint64_t id; };
        std::vector<binding> bindings(binding_count);
        for (auto &binding : bindings) row >> binding.root >> binding.offset >> binding.view >> binding.id;
        if (!row) std::exit(5);
        const auto kind = static_cast<d3d12_runtime_action_kind>(kind_value);
        const d3d12_input_origins<std::uint64_t>::entry *matched_origin = nullptr;
        if (matcher.state() == runtime_cluster_state::seeking_next_cluster &&
            can_reselect_input_anchor(preset, matcher.next_token()) && resource &&
            kind == d3d12_runtime_action_kind::transition_barrier)
        {
            d3d12_runtime_preferred_score candidate;
            if (preset.matches(0,kind,values,present_width,present_height,&candidate) &&
                preset.preferred_score_passes(0,candidate,true))
            {
                if (uses_descriptor_input_origin(preset))
                {
                    if (!origins.remember(resource,candidate,static_cast<std::uint32_t>(values[8])))
                        std::exit(6);
                }
                else if (runtime_candidate_wins(candidate, origin_score,
                    {runtime_candidate_phase::provisional,
                        runtime_candidate_phase::provisional,
                        runtime_candidate_tie::take_later}))
                {
                origin = resource; roles[preset.resource_role(0)] = resource;
                score = score - origin_score.score + candidate.score;
                maximum = maximum - origin_score.maximum + candidate.maximum;
                origin_score = candidate; ++replacements;
                }
            }
        }
        const auto result = matcher.observe(preset.action_count(),
            [&](std::size_t index) { return preset.is_cluster_start(index); },
            [&](std::size_t index) {
                selected = resource;
                matched_origin = nullptr;
                const auto *token = preset.token(index);
                if (token->uav_root != UINT32_MAX)
                {
                    if (kind != d3d12_runtime_action_kind::dispatch) return false;
                    selected = 0;
                    for (const auto &binding : bindings)
                        if (binding.root == token->uav_root && binding.offset == token->uav_offset &&
                            binding.view == token->descriptor_view_kind) selected = binding.id;
                    if (!selected) { ++missing; return false; }
                    if (uses_descriptor_input_origin(preset) && index == preset.capture_a_index())
                    {
                        matched_origin = origins.find(selected);
                        if (!matched_origin) { ++missing; return false; }
                        if (!descriptions.contains(selected) ||
                            !valid_runtime_capture_source_desc(descriptions.at(selected))) return false;
                        return preset.matches(index,kind,values,present_width,present_height,&matched_score) &&
                            preset.preferred_score_passes(index,matched_score,true);
                    }
                }
                if (!preset.matches(index,kind,values,present_width,present_height,&matched_score)) return false;
                const auto role = preset.resource_role(index);
                const auto &current_roles = index < matcher.next_token() ? snapshot : roles;
                const bool same = role == d3d12_runtime_token::no_resource_role ||
                    (selected && (!current_roles[role] || current_roles[role] == selected));
                if (!same && preset.resource_role_mode(index) == runtime_condition_mode::required)
                {
                    if (conflicts++) mismatches << ',';
                    mismatches << "{\"frame\":" << frame << ",\"list\":" << list
                        << ",\"seq\":" << seq << ",\"bound\":" << roles[role]
                        << ",\"observed\":" << selected << '}';
                    return false;
                }
                return preset.preferred_score_passes(index,matched_score,same);
            },
            [&]() { roles.fill(0); origins.clear(); origin = 0; score = 0; maximum = 0; ++starts; return true; },
            [&](std::size_t) { snapshot = roles; snapshot_score = score; snapshot_maximum = maximum; },
            [&](std::size_t index) {
                if (index == preset.capture_a_resource_index() || index == preset.capture_b_resource_index())
                    if (!resource || !descriptions.contains(resource) ||
                        !valid_runtime_capture_source_desc(descriptions.at(resource)) ||
                        (kind == d3d12_runtime_action_kind::transition_barrier &&
                            (values.size() != 11 || values[7] != 4294967295ULL || values[10] != 0)))
                        return runtime_token_acceptance::capture_failed;
                const auto role = preset.resource_role(index);
                if (matched_origin)
                {
                    origin = matched_origin->resource; roles[role] = origin;
                    score = score - origin_score.score + matched_origin->score.score;
                    maximum = maximum - origin_score.maximum + matched_origin->score.maximum;
                    origin_score = matched_origin->score; ++replacements;
                }
                if (role != d3d12_runtime_token::no_resource_role && !roles[role]) roles[role] = selected;
                if (index == 0)
                {
                    origin_score = matched_score;
                    if (uses_descriptor_input_origin(preset) &&
                        !origins.remember(resource,matched_score,static_cast<std::uint32_t>(values[8])))
                        std::exit(6);
                }
                if (index == preset.capture_a_resource_index()) origin = resource;
                score += matched_score.score; maximum += matched_score.maximum;
                if (index == preset.capture_a_index()) { a_seq = seq; a = origin; }
                if (index == preset.capture_b_resource_index()) b = resource;
                return runtime_token_acceptance::accepted;
            },
            [&](std::size_t) { roles = snapshot; score = snapshot_score; maximum = snapshot_maximum; },
            [&]() { roles.fill(0); origins.clear(); origin = 0; },
            [&]() { return matched_score; },
            [&](std::size_t index) {
                const auto *token = preset.token(index);
                return preset.scores_live_occurrences() && token->uav_root == UINT32_MAX &&
                    index != preset.capture_a_index() &&
                    index != preset.capture_a_resource_index() &&
                    index != preset.capture_b_resource_index() &&
                    (token->resource_role == d3d12_runtime_token::no_resource_role ||
                        snapshot[token->resource_role] == 0);
            });
        if (kind == d3d12_runtime_action_kind::transition_barrier)
            origins.transition(resource,static_cast<std::uint32_t>(values[9]),
                values[7] == 4294967295ULL && values[10] == 0);
        if (result.outcome == runtime_cluster_outcome::candidate_completed)
        {
            if (preset.capture_b_resource_index() == 0) b = origin;
            if (!first_result) results << ',';
            first_result = false;
            results << "{\"frame\":" << frame << ",\"list\":" << list
                << ",\"a_seq\":" << a_seq << ",\"b_seq\":" << seq
                << ",\"a_resource\":" << a << ",\"b_resource\":" << b
                << ",\"score\":" << (maximum ? (score * 100 + maximum / 2) / maximum : 100) << '}';
            ++pairs; roles.fill(0); origins.clear(); origin = 0;
        }
    }
    std::cout << "{\"verified\":true,\"starts\":" << starts << ",\"origin_replacements\":" << replacements
        << ",\"descriptor_missing\":" << missing << ",\"identity_conflicts\":" << conflicts
        << ",\"pairs\":" << pairs << ",\"candidates\":[" << results.str()
        << "],\"mismatches\":[" << mismatches.str() << "]}\n";
    return true;
}
