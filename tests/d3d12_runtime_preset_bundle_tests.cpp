#include "../src/discovery/d3d12_runtime_preset_bundle.hpp"
#include "../src/discovery/d3d12_runtime_bundle_selector.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>

namespace
{
void require(bool condition, const char *message)
{
    if (!condition)
    {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

std::string make_program()
{
    return
        "TWINMELEON_D3D12_AB_PRESET_V2\n"
        "schema=2\n"
        "api=d3d12\n"
        "scope_label=bundle parser test\n"
        "required_action_count=2\n"
        "feature_start_cluster=0\n"
        "feature_end_cluster=0\n"
        "capture_a=before_cluster,0\n"
        "capture_b=after_cluster,0\n"
        "capture_a_resource_action=0\n"
        "capture_b_resource_action=1\n"
        "cluster=0\n"
        "action=clear_uav_float|3,1280,720,1,1,10,4,0\n"
        "match=relation|resource=R0|required=7\n"
        "action=transition_barrier|3,1920,1080,1,1,10,4,4294967295,8,128,0\n"
        "match=relation|resource=R0|required=7,8,9,10\n";
}

std::string make_second_program()
{
    return
        "TWINMELEON_D3D12_AB_PRESET_V2\n"
        "schema=2\n"
        "api=d3d12\n"
        "scope_label=second bundle selector branch\n"
        "required_action_count=2\n"
        "feature_start_cluster=0\n"
        "feature_end_cluster=0\n"
        "capture_a=before_cluster,0\n"
        "capture_b=after_cluster,0\n"
        "capture_a_resource_action=0\n"
        "capture_b_resource_action=1\n"
        "cluster=0\n"
        "action=uav_barrier|1,4096,1,1,1,0,4,0\n"
        "match=relation|resource=R0|required=7\n"
        "action=transition_barrier|3,1920,1080,1,1,10,4,4294967295,8,128,0\n"
        "match=relation|resource=R0|required=7,8,9,10\n";
}

std::string make_upscale_program()
{
    return
        "TWINMELEON_D3D12_AB_PRESET_V2\n"
        "schema=2\n"
        "api=d3d12\n"
        "scope_label=generic upscale resource relation\n"
        "required_action_count=2\n"
        "feature_start_cluster=0\n"
        "feature_end_cluster=0\n"
        "capture_a=before_cluster,0\n"
        "capture_b=after_cluster,0\n"
        "capture_b_resource=at_cluster,1\n"
        "capture_a_resource_selector=largest_compatible_transition_before_first_action,32\n"
        "capture_b_resource_action=1\n"
        "condition=upstream_resource_strictly_smaller|mode=required|cost=resource_metadata|weight=25\n"
        "cluster=0\n"
        "action=set_descriptor_heaps|2,17\n"
        "cluster=1\n"
        "action=transition_barrier|3,1920,1080,1,1,10,4,4294967295,8,128,0\n"
        "match=relation|resource=R0|required=7,8,9,10\n";
}

void append_candidate(
    std::string &bundle,
    std::string_view candidate_id,
    const std::string &program,
    std::string_view program_hash)
{
    bundle +=
        "candidate_begin=" + std::string(candidate_id) + "\n"
        "candidate_score=95\n"
        "candidate_validation_coverage=synthetic\n"
        "candidate_program_sha256=" + std::string(program_hash) + "\n";
    std::istringstream lines(program);
    std::string line;
    while (std::getline(lines, line))
        bundle += "candidate_program_line=" + line + "\n";
    bundle += "candidate_end=" + std::string(candidate_id) + "\n";
}

std::string make_bundle(
    const std::string &program,
    const std::string &second_program = {},
    std::uint32_t minimum_consistent_observations = 1)
{
    std::string program_hash;
    require(twinmeleon::sha256_utf8(program, program_hash),
        "The unit test could not hash its embedded program.");
    std::string second_program_hash;
    if (!second_program.empty())
    {
        require(twinmeleon::sha256_utf8(second_program, second_program_hash),
            "The unit test could not hash its second embedded program.");
    }
    std::string canonical =
        "[{\"candidate_id\":\"branch-a\",\"program_sha256\":\"" + program_hash +
        "\",\"score\":95}";
    if (!second_program.empty())
    {
        canonical +=
            ",{\"candidate_id\":\"branch-b\",\"program_sha256\":\"" +
            second_program_hash + "\",\"score\":95}";
    }
    canonical += "]";
    std::string candidate_set_hash;
    require(twinmeleon::sha256_utf8(canonical, candidate_set_hash),
        "The unit test could not hash its candidate set.");

    std::string bundle =
        "TWINMELEON_D3D12_AB_PRESET_BUNDLE_V1\n"
        "schema=1\n"
        "api=d3d12\n"
        "preset_id=twinmeleon.synthetic.d3d12.technology\n"
        "preset_version=1\n"
        "scope_label=Synthetic D3D12 technology preset\n"
        "scope_kind=technology\n"
        "confidence=high\n"
        "capture_semantics=pre_downstream_pair\n"
        "capabilities=full_a,full_b,wipe\n"
        "verification=off_absent,on_unique,repeat_on,cross_environment\n"
        "known_limitations=unit test only\n"
        "selection_minimum_score=60\n"
        "selection_minimum_margin=15\n"
        "selection_minimum_consistent_observations=" +
        std::to_string(minimum_consistent_observations) + "\n"
        "candidate_count=" + std::to_string(second_program.empty() ? 1 : 2) + "\n"
        "required_candidate_set_sha256=" + candidate_set_hash + "\n";
    append_candidate(bundle, "branch-a", program, program_hash);
    if (!second_program.empty())
        append_candidate(bundle, "branch-b", second_program, second_program_hash);
    return bundle;
}
} // namespace

void run_d3d12_runtime_preset_bundle_tests()
{
    const std::string program = make_program();
    const std::string bundle_text = make_bundle(program);

    // A many-branch bundle is intentionally too large for the default Windows
    // test-thread stack. Keep this reusable fixture in static storage.
    static twinmeleon::d3d12_runtime_preset_bundle bundle;
    const twinmeleon::d3d12_runtime_bundle_load_result result =
        bundle.load_content(bundle_text);
    require(result.loaded && bundle.loaded(),
        "A complete D3D12 technology bundle was not accepted.");
    require(bundle.candidate_count() == 1 && bundle.minimum_score() == 60 &&
            bundle.minimum_margin() == 15 &&
            bundle.minimum_consistent_observations() == 1,
        "The D3D12 bundle selection policy was not preserved.");
    require(bundle.metadata().scope_kind() ==
            twinmeleon::runtime_preset_scope_kind::technology,
        "The D3D12 bundle did not preserve technology scope.");
    const twinmeleon::d3d12_runtime_bundle_candidate *candidate = bundle.candidate(0);
    require(candidate != nullptr && candidate->candidate_id == "branch-a" &&
            candidate->score == 95 && candidate->program.loaded() &&
            candidate->program.action_count() == 2 &&
            candidate->program_text == program,
        "The D3D12 bundle did not expose its validated inner program.");

    const std::string upscale_program = make_upscale_program();
    twinmeleon::d3d12_runtime_preset upscale_preset;
    require(upscale_preset.load_content(upscale_program).loaded &&
            upscale_preset.condition_count() == 1 &&
            upscale_preset.condition(0) != nullptr &&
            upscale_preset.condition(0)->mode ==
                twinmeleon::runtime_condition_mode::required,
        "A generic upstream-resource condition was not preserved by the preset parser.");

    std::string tampered_program = bundle_text;
    const std::string original_action =
        "candidate_program_line=action=clear_uav_float|3,1280,720,1,1,10,4,0";
    const std::size_t action_position = tampered_program.find(original_action);
    require(action_position != std::string::npos,
        "The program-tamper fixture did not find its action.");
    tampered_program.replace(
        action_position,
        original_action.size(),
        "candidate_program_line=action=clear_uav_float|3,1281,720,1,1,10,4,0");
    const twinmeleon::d3d12_runtime_bundle_load_result program_tamper_result =
        bundle.load_content(tampered_program);
    require(!program_tamper_result.loaded &&
            program_tamper_result.failure ==
                twinmeleon::d3d12_runtime_bundle_failure::candidate_hash_mismatch,
        "A bundle with a tampered embedded program did not fail closed.");

    std::string tampered_set = bundle_text;
    const std::string hash_key = "required_candidate_set_sha256=";
    const std::size_t hash_position = tampered_set.find(hash_key);
    require(hash_position != std::string::npos,
        "The candidate-set-tamper fixture did not find its hash.");
    const std::size_t first_hash_digit = hash_position + hash_key.size();
    tampered_set[first_hash_digit] =
        tampered_set[first_hash_digit] == '0' ? '1' : '0';
    const twinmeleon::d3d12_runtime_bundle_load_result set_tamper_result =
        bundle.load_content(tampered_set);
    require(!set_tamper_result.loaded &&
            set_tamper_result.failure ==
                twinmeleon::d3d12_runtime_bundle_failure::candidate_set_hash_mismatch,
        "A bundle with a tampered candidate-set identity did not fail closed.");

    require(bundle.load_content(make_bundle(program, make_second_program())).loaded,
        "The two-candidate selector fixture was not accepted.");
    twinmeleon::d3d12_runtime_bundle_selector selector;
    require(selector.configure(&bundle),
        "The runtime selector did not accept a loaded bundle.");
    const twinmeleon::d3d12_runtime_bundle_candidate *first_candidate =
        bundle.candidate(0);
    require(first_candidate != nullptr, "The selector fixture lost its first candidate.");
    for (std::size_t index = 0; index < first_candidate->program.action_count(); ++index)
    {
        const twinmeleon::d3d12_runtime_token *token = first_candidate->program.token(index);
        require(token != nullptr, "The selector fixture lost an inner token.");
        selector.observe(
            0x100,
            token->kind,
            std::span<const std::uint64_t>(token->values.data(), token->value_count),
            0x200);
    }
    const twinmeleon::runtime_candidate_selection selected =
        selector.finish_command_list(0x100, true);
    require(selected.reason == twinmeleon::runtime_candidate_selection_reason::selected &&
            selected.selected_candidate == 0 && selector.selected_candidate() == 0 &&
            selector.candidate_previewable(0) && !selector.candidate_previewable(1),
        "The bundle observer did not select the unique completed branch.");

    selector.configure(&bundle);
    for (std::size_t candidate_index = 0;
         candidate_index < bundle.candidate_count(); ++candidate_index)
    {
        const twinmeleon::d3d12_runtime_bundle_candidate *fixture_candidate =
            bundle.candidate(candidate_index);
        require(fixture_candidate != nullptr, "The ambiguity fixture lost a candidate.");
        for (std::size_t token_index = 0;
             token_index < fixture_candidate->program.action_count(); ++token_index)
        {
            const twinmeleon::d3d12_runtime_token *token =
                fixture_candidate->program.token(token_index);
            require(token != nullptr, "The ambiguity fixture lost an inner token.");
            selector.observe(
                0x300,
                token->kind,
                std::span<const std::uint64_t>(token->values.data(), token->value_count),
                0x400 + candidate_index);
        }
    }
    const twinmeleon::runtime_candidate_selection ambiguous =
        selector.finish_command_list(0x300, true);
    require(ambiguous.reason ==
                twinmeleon::runtime_candidate_selection_reason::insufficient_winning_margin &&
            selector.selected_candidate() ==
                twinmeleon::d3d12_runtime_bundle_selector::no_candidate,
        "Equal completed bundle branches did not fail closed as ambiguous.");

    std::string soft_program = make_program();
    std::size_t relation_position = soft_program.find("required=7\n");
    require(relation_position != std::string::npos, "The scored fixture lost its first relation.");
    soft_program.replace(relation_position, std::string("required=7\n").size(),
        "required=7|preferred=6\n");
    relation_position = soft_program.find("required=7,8,9,10\n");
    require(relation_position != std::string::npos, "The scored fixture lost its second relation.");
    soft_program.replace(relation_position, std::string("required=7,8,9,10\n").size(),
        "required=7,8,9,10|preferred=6\n");
    std::string alternative_program = soft_program;
    std::size_t flag_position = 0;
    for (std::size_t count = 0; count < 2; ++count)
    {
        flag_position = alternative_program.find("10,4,", flag_position);
        require(flag_position != std::string::npos, "The scored fixture lost a resource flag.");
        alternative_program.replace(flag_position, 5, "10,5,");
        flag_position += 5;
    }
    require(bundle.load_content(make_bundle(soft_program, alternative_program)).loaded &&
            selector.configure(&bundle),
        "The scored-field bundle did not load.");
    const twinmeleon::d3d12_runtime_bundle_candidate *preferred_branch = bundle.candidate(1);
    require(preferred_branch != nullptr, "The alternative scored branch was missing.");
    for (std::size_t index = 0; index < preferred_branch->program.action_count(); ++index)
    {
        const twinmeleon::d3d12_runtime_token *token = preferred_branch->program.token(index);
        require(token != nullptr, "The scored branch lost a token.");
        selector.observe(0x350, token->kind,
            std::span<const std::uint64_t>(token->values.data(), token->value_count), 0x450);
    }
    const twinmeleon::runtime_candidate_selection scored =
        selector.finish_command_list(0x350, true);
    require(scored.reason ==
                twinmeleon::runtime_candidate_selection_reason::insufficient_winning_margin &&
            scored.best_score > scored.runner_up_score &&
            scored.winning_margin < bundle.minimum_margin(),
        "A compatible resource-flag difference was not graded below an exact match.");

    const std::string hard_resource_program = make_program();
    std::string soft_resource_program = hard_resource_program;
    std::size_t resource_position = 0;
    for (std::size_t count = 0; count < 2; ++count)
    {
        resource_position = soft_resource_program.find("resource=R0", resource_position);
        require(resource_position != std::string::npos,
            "The soft-resource fixture lost a resource relation.");
        soft_resource_program.replace(resource_position,
            std::string("resource=R0").size(), "preferred_resource=R0");
        resource_position += std::string("preferred_resource=R0").size();
    }
    require(bundle.load_content(
                make_bundle(hard_resource_program, soft_resource_program)).loaded &&
            selector.configure(&bundle),
        "The scored-resource bundle did not load.");
    const auto *soft_resource_branch = bundle.candidate(1);
    require(soft_resource_branch != nullptr,
        "The scored-resource branch was missing.");
    for (std::size_t index = 0;
         index < soft_resource_branch->program.action_count(); ++index)
    {
        const auto *token = soft_resource_branch->program.token(index);
        require(token != nullptr, "The scored-resource branch lost a token.");
        selector.observe(0x360, token->kind,
            std::span<const std::uint64_t>(token->values.data(), token->value_count),
            index == 0 ? 0x460 : 0x461);
    }
    const twinmeleon::runtime_candidate_selection scored_resource =
        selector.finish_command_list(0x360, true);
    require(scored_resource.reason ==
                twinmeleon::runtime_candidate_selection_reason::selected &&
            scored_resource.selected_candidate == 1,
        "A resource-role mismatch remained an individual hard gate.");

    std::string present_program = make_program();
    present_program.insert(present_program.find("required_action_count="),
        "surface_dimensions=present\n");
    require(bundle.load_content(make_bundle(present_program)).loaded &&
            selector.configure(&bundle),
        "The Present-sized bundle fixture did not load.");
    const auto observe_present_branch = [&](std::uintptr_t command_list,
                                           std::uint32_t present_width,
                                           std::uint32_t present_height) {
        const auto *branch = bundle.candidate(0);
        require(branch != nullptr, "The Present-sized branch was missing.");
        for (std::size_t index = 0; index < branch->program.action_count(); ++index)
        {
            const auto *token = branch->program.token(index);
            require(token != nullptr, "The Present-sized branch lost a token.");
            std::array<std::uint64_t, 16> actual = token->values;
            if (index == 1)
            {
                actual[1] = 1280;
                actual[2] = 720;
            }
            selector.observe(command_list, token->kind,
                std::span<const std::uint64_t>(actual.data(), token->value_count),
                0x555, present_width, present_height);
        }
        return selector.finish_command_list(command_list, true);
    };
    require(observe_present_branch(0x380, 0, 0).reason ==
                twinmeleon::runtime_candidate_selection_reason::no_eligible_candidate,
        "A Present-sized branch incorrectly matched before output dimensions were known.");
    require(observe_present_branch(0x381, 1280, 720).reason ==
                twinmeleon::runtime_candidate_selection_reason::selected,
        "A Present-sized branch remained blocked after the output dimensions arrived.");

    require(bundle.load_content(make_bundle(upscale_program)).loaded,
        "The generic upscale relation fixture was not accepted.");
    const twinmeleon::d3d12_runtime_bundle_candidate *upscale_candidate =
        bundle.candidate(0);
    require(upscale_candidate != nullptr,
        "The generic upscale relation fixture lost its candidate.");
    const std::array<std::uint64_t, 11> smaller_upstream = {
        3, 1280, 720, 1, 1, 10, 4, 4294967295ULL, 4, 128, 0,
    };
    const std::array<std::uint64_t, 11> equal_upstream = {
        3, 1920, 1080, 1, 1, 10, 4, 4294967295ULL, 4, 128, 0,
    };
    const auto observe_upscale_candidate = [&](std::uintptr_t command_list,
                                              const auto &upstream) {
        selector.observe(
            command_list,
            twinmeleon::d3d12_runtime_action_kind::transition_barrier,
            upstream,
            0x501);
        for (std::size_t index = 0;
             index < upscale_candidate->program.action_count(); ++index)
        {
            const twinmeleon::d3d12_runtime_token *token =
                upscale_candidate->program.token(index);
            require(token != nullptr, "The upscale fixture lost an inner token.");
            selector.observe(
                command_list,
                token->kind,
                std::span<const std::uint64_t>(token->values.data(), token->value_count),
                index + 1 == upscale_candidate->program.action_count() ? 0x502 : 0);
        }
    };

    require(selector.configure(&bundle),
        "The selector rejected the generic upscale fixture.");
    observe_upscale_candidate(0x600, smaller_upstream);
    const twinmeleon::runtime_candidate_selection upscale_selected =
        selector.finish_command_list(0x600, true);
    require(upscale_selected.reason ==
                twinmeleon::runtime_candidate_selection_reason::selected &&
            upscale_selected.selected_candidate == 0,
        "A strictly smaller upstream resource did not satisfy the generic upscale condition.");

    require(selector.configure(&bundle),
        "The selector rejected the negative upscale fixture.");
    observe_upscale_candidate(0x700, equal_upstream);
    const twinmeleon::runtime_candidate_selection dlaa_rejected =
        selector.finish_command_list(0x700, true);
    require(dlaa_rejected.reason ==
                twinmeleon::runtime_candidate_selection_reason::no_eligible_candidate &&
            selector.selected_candidate() ==
                twinmeleon::d3d12_runtime_bundle_selector::no_candidate,
        "An equal-size upstream resource passed the required upscale condition.");

    require(bundle.load_content(make_bundle(program, {}, 3)).loaded,
        "The stable-observation selector fixture was not accepted.");
    require(selector.configure(&bundle),
        "The selector rejected the stable-observation fixture.");
    const twinmeleon::d3d12_runtime_bundle_candidate *stable_candidate =
        bundle.candidate(0);
    require(stable_candidate != nullptr,
        "The stable-observation fixture lost its candidate.");
    for (std::uint32_t observation = 0; observation < 3; ++observation)
    {
        const std::uintptr_t command_list = 0x800 + observation;
        for (std::size_t index = 0;
             index < stable_candidate->program.action_count(); ++index)
        {
            const twinmeleon::d3d12_runtime_token *token =
                stable_candidate->program.token(index);
            require(token != nullptr,
                "The stable-observation fixture lost an inner token.");
            selector.observe(
                command_list,
                token->kind,
                std::span<const std::uint64_t>(token->values.data(), token->value_count),
                0x900);
        }
        const twinmeleon::runtime_candidate_selection stable =
            selector.finish_command_list(command_list, true);
        if (observation < 2)
        {
            require(stable.reason == twinmeleon::runtime_candidate_selection_reason::
                        insufficient_consistent_observations &&
                    selector.selected_candidate() ==
                        twinmeleon::d3d12_runtime_bundle_selector::no_candidate,
                "The bundle selector locked before the declared stable observation count.");
        }
        else
        {
            require(stable.reason ==
                        twinmeleon::runtime_candidate_selection_reason::selected &&
                    stable.selected_candidate == 0 &&
                    selector.selected_candidate() == 0,
                "The bundle selector did not lock after stable repeated observations.");
        }
    }

    // Recorded-identity adapter: a weak producer bound R1 first. Its stronger
    // replacement must reset only that role, then let R1's consumer continue.
    const std::string competing_program =
        "TWINMELEON_D3D12_AB_PRESET_V2\nschema=2\napi=d3d12\n"
        "required_action_count=4\nfeature_start_cluster=0\nfeature_end_cluster=2\n"
        "capture_a=before_cluster,0\ncapture_b=after_cluster,2\n"
        "capture_b_resource=at_cluster,3\ncapture_a_resource_action=0\n"
        "capture_b_resource_action=3\ncluster=0\n"
        "action=clear_uav_float|3,1920,1080,1,1,10,4,0\n"
        "match=relation|resource=R0|required=7\ncluster=1\n"
        "action=uav_barrier|3,1920,1080,1,1,10,4,0\n"
        "match=relation|resource=R1|required=7|preferred=1,2,5,6\ncluster=2\n"
        "action=transition_barrier|3,1920,1080,1,1,10,4,4294967295,8,128,0\n"
        "match=relation|resource=R1|required=7,8,9,10\ncluster=3\n"
        "action=transition_barrier|3,1920,1080,1,1,10,4,4294967295,8,128,0\n"
        "match=relation|resource=R0|required=7,8,9,10\n";
    require(bundle.load_content(make_bundle(competing_program)).loaded && selector.configure(&bundle),
        "The competing D3D12 binding fixture could not be loaded.");
    const auto observe_token = [&](std::size_t index, std::uintptr_t resource, bool weak = false) {
        const auto *token = bundle.candidate(0)->program.token(index);
        auto values = token->values;
        if (weak) values[5] = 34;
        selector.observe(0xA00, token->kind,
            std::span<const std::uint64_t>(values.data(), token->value_count), resource);
    };
    observe_token(0, 0x101);
    observe_token(1, 0x202, true);
    observe_token(1, 0x303);
    observe_token(2, 0x303);
    observe_token(3, 0x101);
    require(selector.finish_command_list(0xA00, true).selected_candidate == 0 &&
        selector.completed_observations() == 1 && selector.last_candidate_score(0) == 96,
        "The D3D12 adapter kept a weak role identity or failed to roll back its score.");
}
