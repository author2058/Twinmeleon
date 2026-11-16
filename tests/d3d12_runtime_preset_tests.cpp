#include "../src/discovery/d3d12_runtime_preset.hpp"
#include "../src/discovery/d3d12_provisional_anchor.hpp"
#include "../src/compositor/compositor_types.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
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

void require_streamline_preset(
    const std::filesystem::path &path,
    std::size_t expected_actions,
    std::size_t expected_a,
    std::size_t expected_b)
{
    twinmeleon::d3d12_runtime_preset preset;
    const twinmeleon::d3d12_runtime_preset_load_result result = preset.load(path.c_str());
    require(result.loaded, "A generated Streamline runtime preset could not be loaded.");
    require(preset.action_count() == expected_actions, "A Streamline preset action count changed.");
    require(preset.capture_a_index() == expected_a, "A Streamline preset A capture point changed.");
    require(preset.capture_b_index() == expected_b, "A Streamline preset B capture point changed.");
    require(preset.capture_a_resource_index() == 0, "A Streamline A resource binding changed.");
    require(preset.capture_b_resource_index() == 7, "A Streamline B resource binding changed.");
    require(preset.cluster_count() == 3, "A Streamline preset lost its independent clusters.");

    bool saw_copy = false;
    std::size_t cluster_starts = 0;
    for (std::size_t index = 0; index < preset.action_count(); ++index)
    {
        const twinmeleon::d3d12_runtime_token *token = preset.token(index);
        saw_copy |= token != nullptr && token->kind == twinmeleon::d3d12_runtime_action_kind::copy_resource;
        cluster_starts += preset.is_cluster_start(index) ? 1 : 0;
    }
    require(saw_copy, "A Streamline preset lost its copy-resource matcher token.");
    require(cluster_starts == 3, "A Streamline preset did not expose three cluster starts.");
}

std::string read_text(const std::filesystem::path &path)
{
    std::ifstream stream(path, std::ios::binary);
    return std::string(
        std::istreambuf_iterator<char>(stream),
        std::istreambuf_iterator<char>());
}

std::string make_schema3_preset(
    std::string source,
    std::string_view scope_kind,
    std::string_view executable_sha256)
{
    source.replace(
        source.find("TWINMELEON_D3D12_AB_PRESET_V2"),
        std::string("TWINMELEON_D3D12_AB_PRESET_V2").size(),
        "TWINMELEON_D3D12_AB_PRESET_V3");
    source.replace(source.find("schema=2"), std::string("schema=2").size(), "schema=3");
    const std::size_t api_end = source.find('\n', source.find("api=d3d12")) + 1;
    std::string metadata =
        "preset_id=twinmeleon.test.d3d12\n"
        "preset_version=1\n"
        "scope_kind=" + std::string(scope_kind) + "\n";
    if (!executable_sha256.empty())
        metadata += "scope_executable_sha256=" + std::string(executable_sha256) + "\n";
    metadata +=
        "confidence=high\n"
        "capture_semantics=pre_downstream_pair\n"
        "capabilities=full_a,full_b,wipe\n"
        "verification=off_absent,on_unique,repeat_on\n"
        "known_limitations=unit test scope only\n";
    source.insert(api_end, metadata);
    return source;
}
} // namespace

void run_d3d12_runtime_preset_tests()
{
    require(
        twinmeleon::runtime_candidate_wins({8, 8}, {7, 8}) &&
            !twinmeleon::runtime_candidate_wins({8, 8}, {8, 8}) &&
            !twinmeleon::runtime_candidate_wins({6, 8}, {7, 8}),
        "An unfinished resource candidate must be superseded only by a strictly stronger start.");

    const std::string uav_program =
        "TWINMELEON_D3D12_AB_PRESET_V2\nschema=2\napi=d3d12\n"
        "required_action_count=3\nfeature_start_cluster=0\nfeature_end_cluster=2\n"
        "capture_a=before_cluster,0\ncapture_b=after_cluster,2\n"
        "capture_a_resource_action=0\ncapture_b_resource_action=2\n"
        "cluster=0\naction=transition_barrier|3,1920,1080,1,1,26,4,4294967295,8,192,0\n"
        "match=relation|resource=R0|required=8,9\n"
        "cluster=1\naction=dispatch|240,135,1\n"
        "match=relation|resource=R1|uav=2,7|preferred=0,1,2\n"
        "cluster=2\naction=transition_barrier|3,1920,1080,1,1,26,4,4294967295,8,192,0\n"
        "match=relation|resource=R1|required=8,9\n";
    twinmeleon::d3d12_runtime_preset uav_preset;
    require(uav_preset.load_content(uav_program).loaded, "UAV resource relation failed to parse.");
    require(uav_preset.token(1)->uav_root == 2 && uav_preset.token(1)->uav_offset == 7 &&
        uav_preset.resource_role(1) == uav_preset.resource_role(2),
        "Producer UAV and B lost their shared resource role.");
    for (const std::string replacement : {"uav=64,7", "uav=2,4294967296", "uav=2,7|uav=2,7"})
    {
        auto invalid = uav_program;
        invalid.replace(invalid.find("uav=2,7"), 7, replacement);
        require(!uav_preset.load_content(invalid).loaded, "Invalid UAV selector was accepted.");
    }
    auto srv_program = uav_program;
    srv_program.replace(srv_program.find("uav=2,7"), 7, "srv=2,7");
    require(uav_preset.load_content(srv_program).loaded &&
        uav_preset.token(1)->descriptor_view_kind == 2, "SRV relation lost its view type.");
    srv_program.replace(srv_program.find("srv=2,7"), 7, "srv=2,7|uav=2,7");
    require(!uav_preset.load_content(srv_program).loaded, "Mixed duplicate descriptor selectors accepted.");
    const std::string present_sized_text =
        "TWINMELEON_D3D12_AB_PRESET_V2\n"
        "schema=2\napi=d3d12\nsurface_dimensions=present\nrequired_action_count=3\n"
        "feature_start_cluster=0\nfeature_end_cluster=0\n"
        "capture_a=before_cluster,0\ncapture_b=after_cluster,0\n"
        "capture_a_resource_action=0\ncapture_b_resource_action=2\ncluster=0\n"
        "action=transition_barrier|3,1920,1080,1,1,10,37,4294967295,8,64,0\n"
        "match=relation|resource=R0|required=0,1,2,3,4,5,6,7,8,9,10\n"
        "action=dispatch|240,135,1\n"
        "action=transition_barrier|3,1920,1080,1,1,10,37,4294967295,64,8,0\n"
        "match=relation|resource=R0|required=0,1,2,3,4,5,6,7,8,9,10\n";
    twinmeleon::d3d12_runtime_preset present_sized;
    require(present_sized.load_content(present_sized_text).loaded &&
            present_sized.surface_follows_present(),
        "A Present-sized runtime preset did not load.");
    const std::string live_score_text = present_sized_text +
        "occurrence_selection=live_score\n";
    twinmeleon::d3d12_runtime_preset live_score_preset;
    require(live_score_preset.load_content(live_score_text).loaded &&
            live_score_preset.scores_live_occurrences(),
        "A live-scored occurrence preset did not load.");
    require(!live_score_preset.load_content(live_score_text +
            "occurrence_selection=live_score\n").loaded,
        "Duplicate occurrence selection was accepted.");
    const auto matches_present = [&](std::size_t index, std::uint32_t width,
                                     std::uint32_t height, std::span<const std::uint64_t> values) {
        return present_sized.matches(index, present_sized.token(index)->kind,
            values, width, height);
    };
    const std::uint64_t reference_barrier[] =
        { 3,1920,1080,1,1,10,37,4294967295,8,64,0 };
    const std::uint64_t small_barrier[] =
        { 3,1280,720,1,1,10,37,4294967295,8,64,0 };
    const std::uint64_t large_barrier[] =
        { 3,2560,1369,1,1,10,37,4294967295,8,64,0 };
    const std::uint64_t small_dispatch[] = { 160,90,1 };
    const std::uint64_t large_dispatch[] = { 320,172,1 };
    const std::uint64_t wrong_dispatch[] = { 240,135,1 };
    require(matches_present(0, 1920, 1080, reference_barrier) &&
            matches_present(0, 1280, 720, small_barrier) &&
            matches_present(1, 1280, 720, small_dispatch) &&
            matches_present(0, 2560, 1369, large_barrier) &&
            matches_present(1, 2560, 1369, large_dispatch),
        "Output-sized barriers or dispatch tiles did not follow the first/current Present.");
    require(!matches_present(0, 0, 0, reference_barrier) &&
            !matches_present(0, 1280, 720, reference_barrier) &&
            !matches_present(1, 1280, 720, wrong_dispatch),
        "A Present-sized preset accepted an unknown or stale output size.");
    std::string soft_text = present_sized_text;
    const std::string hard_fields = "required=0,1,2,3,4,5,6,7,8,9,10";
    const std::size_t soft_position = soft_text.find(hard_fields);
    require(soft_position != std::string::npos, "The soft-field fixture lost its relation.");
    soft_text.replace(soft_position, hard_fields.size(),
        "required=0,1,2,3,4,5,7,8,10|preferred=6,9");
    twinmeleon::d3d12_runtime_preset soft_preset;
    require(soft_preset.load_content(soft_text).loaded,
        "A relation with preferred fields did not load.");
    const std::uint64_t other_flags_and_state[] =
        { 3,1280,720,1,1,10,36,4294967295,8,192,0 };
    twinmeleon::d3d12_runtime_preferred_score preferred_score;
    require(soft_preset.matches(0, twinmeleon::d3d12_runtime_action_kind::transition_barrier,
                other_flags_and_state, 1280, 720, &preferred_score) &&
            preferred_score.score > 0 &&
            preferred_score.score < preferred_score.maximum &&
            soft_preset.matches(0, twinmeleon::d3d12_runtime_action_kind::transition_barrier,
                small_barrier, 1280, 720, &preferred_score) &&
            preferred_score.score == 200 &&
            preferred_score.maximum == 200 &&
            !soft_preset.matches(0, twinmeleon::d3d12_runtime_action_kind::transition_barrier,
                reference_barrier, 1280, 720, &preferred_score),
        "Soft fields rejected a valid relation, hid their score, or ignored a hard mismatch.");
    std::string overlapping_text = soft_text;
    overlapping_text.replace(overlapping_text.find("preferred=6,9"),
        std::string("preferred=6,9").size(), "preferred=5,9");
    require(!soft_preset.load_content(overlapping_text).loaded,
        "A duplicate required/preferred field was accepted.");
    std::string preferred_only_text = present_sized_text;
    const std::size_t preferred_only_position = preferred_only_text.find(
        "resource=R0|required=0,1,2,3,4,5,6,7,8,9,10");
    require(preferred_only_position != std::string::npos,
        "The preferred-only fixture lost its relation.");
    preferred_only_text.replace(preferred_only_position,
        std::string("resource=R0|required=0,1,2,3,4,5,6,7,8,9,10").size(),
        "preferred_resource=R0|preferred=0,1,2,3,4,5,6,7,8,9,10");
    twinmeleon::d3d12_runtime_preset preferred_only_preset;
    require(preferred_only_preset.load_content(preferred_only_text).loaded &&
            preferred_only_preset.resource_role_mode(0) ==
                twinmeleon::runtime_condition_mode::preferred,
        "A relation containing only scored fields and a scored resource role did not load.");
    const std::uint64_t unrelated_barrier[] =
        { 2,640,360,4,3,26,1,0,1024,2048,1 };
    preferred_score = {};
    require(preferred_only_preset.matches(0,
                twinmeleon::d3d12_runtime_action_kind::transition_barrier,
                unrelated_barrier, 1280, 720, &preferred_score) &&
            preferred_score.score > 0 &&
            preferred_score.score < preferred_score.maximum &&
            preferred_only_preset.preferred_score_passes(
                0, preferred_score, false),
        "A scored field became a hard match, or a preset without an explicit threshold invented a rejection gate.");
    std::string scored_threshold_text = preferred_only_text;
    const std::string preferred_fields =
        "preferred=0,1,2,3,4,5,6,7,8,9,10";
    const std::size_t threshold_position = scored_threshold_text.find(preferred_fields);
    require(threshold_position != std::string::npos,
        "The aggregate-score fixture lost its preferred fields.");
    scored_threshold_text.insert(
        threshold_position + preferred_fields.size(), "|minimum_score=80");
    twinmeleon::d3d12_runtime_preset scored_threshold_preset;
    require(scored_threshold_preset.load_content(scored_threshold_text).loaded,
        "An aggregate preferred-score threshold did not load.");
    preferred_score = {};
    require(scored_threshold_preset.matches(0,
                twinmeleon::d3d12_runtime_action_kind::transition_barrier,
                unrelated_barrier, 1280, 720, &preferred_score) &&
            !scored_threshold_preset.preferred_score_passes(
                0, preferred_score, false),
        "An aggregate score threshold was not separated from field matching.");
    preferred_score = {};
    require(scored_threshold_preset.matches(0,
                twinmeleon::d3d12_runtime_action_kind::transition_barrier,
                small_barrier, 1280, 720, &preferred_score) &&
            scored_threshold_preset.preferred_score_passes(
                0, preferred_score, true),
        "A high-scoring token did not pass its aggregate threshold.");
    const std::string anchored_text = present_sized_text + "surface_dimensions=present\n";
    twinmeleon::d3d12_runtime_preset invalid_present_sized;
    require(!invalid_present_sized.load_content(anchored_text).loaded,
        "A duplicated Present-size directive was accepted.");

    const std::string anchor_text =
        "TWINMELEON_D3D12_AB_PRESET_V2\n"
        "schema=2\napi=d3d12\nrequired_action_count=4\n"
        "feature_start_cluster=0\nfeature_end_cluster=0\n"
        "capture_a=before_cluster,0\ncapture_b=after_cluster,0\n"
        "capture_a_resource_action=0\ncapture_b_resource_action=2\n"
        "cluster=0\n"
        "action=transition_barrier|3,1920,1080,1,1,10,5,4294967295,8,64,0\n"
        "action=transition_barrier|3,1280,720,1,1,44,0,4294967295,8,64,0\n"
        "action=uav_barrier|3,1920,1080,1,1,10,4,0\n"
        "action=transition_barrier|3,1920,1080,1,1,10,4,4294967295,8,64,0\n";
    twinmeleon::d3d12_runtime_preset anchor_preset;
    require(anchor_preset.load_content(anchor_text).loaded,
        "Anchor preview fixture did not load.");
    require(anchor_preset.derive_anchor_interval(1, 3) &&
            anchor_preset.action_count() == 4 && anchor_preset.cluster_count() == 2 &&
            anchor_preset.capture_a_index() == 1 && anchor_preset.capture_b_index() == 3 &&
            anchor_preset.capture_b_resource_index() == 2 &&
            anchor_preset.is_cluster_start(1),
        "An A/B anchor pair did not preserve the earlier B resource and later B boundary.");
    twinmeleon::d3d12_runtime_preset early_b;
    require(early_b.load_content(anchor_text).loaded &&
            early_b.derive_anchor_interval(0, 1) &&
            early_b.action_count() == 2 && early_b.capture_b_index() == 1 &&
            early_b.capture_b_resource_index() == 1 &&
            early_b.token(1)->values[1] == 1280 &&
            early_b.token(1)->values[2] == 720,
        "An early B boundary did not bind its own resource and truncate the matcher.");
    require(!early_b.derive_anchor_interval(2, 1),
        "A B-before-A anchor pair was accepted.");
    twinmeleon::d3d12_runtime_preset shared_output;
    require(shared_output.load_content(anchor_text).loaded &&
            shared_output.derive_anchor_interval(0, 3, 0) &&
            shared_output.capture_a_index() == 0 &&
            shared_output.capture_b_index() == 3 &&
            shared_output.capture_a_resource_index() == 0 &&
            shared_output.capture_b_resource_index() == 0,
        "The first A boundary and final B boundary could not share the original output resource.");
    std::string non_texture_text = anchor_text;
    const std::string old_second =
        "action=transition_barrier|3,1280,720,1,1,44,0,4294967295,8,64,0";
    const std::size_t second_action = non_texture_text.find(old_second);
    require(second_action != std::string::npos, "The non-texture fixture lost action 1.");
    non_texture_text.replace(second_action, old_second.size(),
        "action=set_descriptor_heaps|1,123");
    twinmeleon::d3d12_runtime_preset non_texture_boundary;
    require(non_texture_boundary.load_content(non_texture_text).loaded &&
            non_texture_boundary.derive_anchor_interval(1, 3, 0) &&
            non_texture_boundary.capture_a_index() == 1 &&
            non_texture_boundary.capture_a_resource_index() == 0 &&
            !non_texture_boundary.derive_anchor_interval(0, 3, 2),
        "Capture timing was coupled to a texture action or accepted a resource after A.");

    std::string segmented_text = anchor_text;
    const std::size_t third_action = segmented_text.find(
        "action=uav_barrier|3,1920,1080,1,1,10,4,0");
    require(third_action != std::string::npos, "The segmented fixture lost its third action.");
    segmented_text.insert(third_action, "cluster=1\n");
    segmented_text.replace(
        segmented_text.find("feature_end_cluster=0"),
        std::string("feature_end_cluster=0").size(),
        "feature_end_cluster=1");
    segmented_text.replace(
        segmented_text.find("capture_b=after_cluster,0"),
        std::string("capture_b=after_cluster,0").size(),
        "capture_b=after_cluster,1");
    twinmeleon::d3d12_runtime_preset segmented;
    require(segmented.load_content(segmented_text).loaded &&
            segmented.derive_anchor_interval(1, 3) &&
            segmented.cluster_count() == 3 &&
            segmented.is_cluster_start(0) &&
            segmented.is_cluster_start(1) &&
            segmented.is_cluster_start(2) &&
            segmented.capture_a_index() == 1 &&
            segmented.capture_b_index() == 3,
        "A/B derivation collapsed an independently observed source cluster.");

    const twinmeleon::temporal_jitter_axis_flip automatic =
        twinmeleon::temporal_jitter_axis_flip_for(
            twinmeleon::temporal_jitter_compensation_mode::automatic);
    require(automatic.automatic && automatic.enabled && !automatic.x && !automatic.y,
        "Automatic temporal alignment flags changed.");

    const twinmeleon::temporal_jitter_axis_flip zero =
        twinmeleon::temporal_jitter_axis_flip_for(
            twinmeleon::temporal_jitter_compensation_mode::zero);
    require(!zero.automatic && !zero.enabled && !zero.x && !zero.y,
        "Zero temporal alignment flags changed.");

    const twinmeleon::temporal_jitter_axis_flip no_flip =
        twinmeleon::temporal_jitter_axis_flip_for(
            twinmeleon::temporal_jitter_compensation_mode::no_flip);
    require(!no_flip.automatic && no_flip.enabled && !no_flip.x && !no_flip.y,
        "No-flip temporal alignment flags changed.");

    const twinmeleon::temporal_jitter_axis_flip flip_x =
        twinmeleon::temporal_jitter_axis_flip_for(
            twinmeleon::temporal_jitter_compensation_mode::flip_x);
    require(!flip_x.automatic && flip_x.enabled && flip_x.x && !flip_x.y,
        "Flip-X temporal alignment flags changed.");

    const twinmeleon::temporal_jitter_axis_flip flip_y =
        twinmeleon::temporal_jitter_axis_flip_for(
            twinmeleon::temporal_jitter_compensation_mode::flip_y);
    require(!flip_y.automatic && flip_y.enabled && !flip_y.x && flip_y.y,
        "Flip-Y temporal alignment flags changed.");

    const twinmeleon::temporal_jitter_axis_flip flip_xy =
        twinmeleon::temporal_jitter_axis_flip_for(
            twinmeleon::temporal_jitter_compensation_mode::flip_xy);
    require(!flip_xy.automatic && flip_xy.enabled && flip_xy.x && flip_xy.y,
        "Flip-XY temporal alignment flags changed.");

    const std::filesystem::path source_file = std::filesystem::weakly_canonical(__FILE__);
    const std::filesystem::path preset_path =
        source_file.parent_path().parent_path() / "presets" / "d3d12" / "optiscaler.d3d12.twab";

    twinmeleon::d3d12_runtime_preset preset;
    const twinmeleon::d3d12_runtime_preset_load_result result = preset.load(preset_path.c_str());
    require(result.loaded, "The generated D3D12 runtime preset could not be loaded by the C++ consumer.");
    require(preset.action_count() == 38, "The runtime preset did not preserve its required action count.");
    require(preset.capture_a_index() == 0, "The runtime preset did not preserve the A capture point.");
    require(preset.capture_b_index() == 37, "The runtime preset did not preserve the B capture point.");
    require(
        preset.capture_a_resource_index() == preset.capture_a_index(),
        "A legacy runtime preset did not default its A resource binding to the A capture action.");
    require(
        preset.capture_b_resource_index() == preset.capture_a_resource_index(),
        "The OptiScaler NR B resource must be the game output captured before and after the effect.");

    const twinmeleon::d3d12_runtime_token *first = preset.token(0);
    require(first != nullptr, "The runtime preset did not expose its first token.");
    require(
        first->kind == twinmeleon::d3d12_runtime_action_kind::transition_barrier,
        "The first runtime token was not the expected transition barrier.");
    require(
        preset.matches(
            0,
            first->kind,
            std::span<const std::uint64_t>(first->values.data(), first->value_count)),
        "The runtime matcher rejected the exact first-token signature.");

    auto wrong_values = first->values;
    wrong_values[0] ^= 1;
    require(
        !preset.matches(
            0,
            first->kind,
            std::span<const std::uint64_t>(wrong_values.data(), first->value_count)),
        "The runtime matcher accepted a modified resource signature.");

    const std::filesystem::path schema3_path =
        std::filesystem::temp_directory_path() / "twinmeleon-d3d12-schema3-preset.twab";
    const std::string matching_hash(64, 'A');
    {
        std::ofstream schema3_file(schema3_path, std::ios::binary | std::ios::trunc);
        schema3_file << make_schema3_preset(
            read_text(preset_path), "game_version", matching_hash);
    }
    twinmeleon::runtime_preset_environment matching_environment;
    matching_environment.executable_sha256 = matching_hash;
    twinmeleon::d3d12_runtime_preset schema3_preset;
    const twinmeleon::d3d12_runtime_preset_load_result schema3_result =
        schema3_preset.load(schema3_path.c_str(), &matching_environment);
    require(schema3_result.loaded && schema3_result.schema_version == 3 &&
            schema3_result.requires_environment_gate,
        "A complete D3D12 V3 preset did not pass its matching executable gate.");
    require(schema3_preset.metadata().preset_id() == "twinmeleon.test.d3d12",
        "The D3D12 V3 preset identity was not preserved.");
    require(schema3_preset.metadata().capabilities() ==
            (twinmeleon::runtime_capability_full_a |
                twinmeleon::runtime_capability_full_b |
                twinmeleon::runtime_capability_wipe),
        "The D3D12 V3 capabilities were not parsed.");

    twinmeleon::runtime_preset_environment wrong_environment;
    wrong_environment.executable_sha256 = std::string(64, 'B');
    const twinmeleon::d3d12_runtime_preset_load_result mismatch_result =
        schema3_preset.load(schema3_path.c_str(), &wrong_environment);
    require(!mismatch_result.loaded &&
            mismatch_result.failure ==
                twinmeleon::d3d12_runtime_preset_failure::environment_mismatch,
        "A D3D12 V3 preset loaded in the wrong executable environment.");
    {
        std::ofstream technology_file(schema3_path, std::ios::binary | std::ios::trunc);
        technology_file << make_schema3_preset(
            read_text(preset_path), "technology", {});
    }
    const twinmeleon::d3d12_runtime_preset_load_result technology_result =
        schema3_preset.load(schema3_path.c_str(), &wrong_environment);
    require(technology_result.loaded && !technology_result.requires_environment_gate &&
            schema3_preset.metadata().scope_kind() ==
                twinmeleon::runtime_preset_scope_kind::technology,
        "A technology-scope D3D12 V3 preset incorrectly required an executable gate.");

    std::string derived_text = make_schema3_preset(
        read_text(preset_path), "game", {});
    const std::string derived_anchor = "known_limitations=unit test scope only\n";
    const std::size_t derived_position = derived_text.find(derived_anchor);
    require(derived_position != std::string::npos,
        "The derivation fixture could not find its metadata anchor.");
    derived_text.insert(
        derived_position + derived_anchor.size(),
        "derived_from_preset_sha256=" + std::string(64, 'C') + "\n"
        "derived_from_template_candidate_id=branch-a\n"
        "derived_from_binding_id=branch-a@0011223344556677\n"
        "derived_from_trace_sha256=" + std::string(64, 'D') + "\n");
    require(schema3_preset.load_content(derived_text).loaded &&
            schema3_preset.metadata().derived_from_preset_sha256() ==
                std::string(64, 'C') &&
            schema3_preset.metadata().derived_from_template_candidate_id() == "branch-a" &&
            schema3_preset.metadata().derived_from_binding_id() ==
                "branch-a@0011223344556677" &&
            schema3_preset.metadata().derived_from_trace_sha256() ==
                std::string(64, 'D'),
        "A complete derived D3D12 V3 preset did not preserve its provenance.");

    std::string partial_derivation = make_schema3_preset(
        read_text(preset_path), "game", {});
    const std::size_t partial_position = partial_derivation.find(derived_anchor);
    require(partial_position != std::string::npos,
        "The partial derivation fixture could not find its metadata anchor.");
    partial_derivation.insert(
        partial_position + derived_anchor.size(),
        "derived_from_preset_sha256=" + std::string(64, 'C') + "\n");
    const twinmeleon::d3d12_runtime_preset_load_result partial_derivation_result =
        schema3_preset.load_content(partial_derivation);
    require(!partial_derivation_result.loaded &&
            partial_derivation_result.failure ==
                twinmeleon::d3d12_runtime_preset_failure::incomplete_metadata,
        "A partially derived D3D12 V3 preset was accepted.");

    std::string incomplete_text = make_schema3_preset(
        read_text(preset_path), "game_version", matching_hash);
    const std::string limitation_line = "known_limitations=unit test scope only\n";
    incomplete_text.erase(incomplete_text.find(limitation_line), limitation_line.size());
    {
        std::ofstream incomplete_file(schema3_path, std::ios::binary | std::ios::trunc);
        incomplete_file << incomplete_text;
    }
    const twinmeleon::d3d12_runtime_preset_load_result incomplete_result =
        schema3_preset.load(schema3_path.c_str());
    require(!incomplete_result.loaded &&
            incomplete_result.failure ==
                twinmeleon::d3d12_runtime_preset_failure::incomplete_metadata,
        "An incomplete D3D12 V3 preset was accepted.");
    std::filesystem::remove(schema3_path);

    const std::filesystem::path preset_directory = preset_path.parent_path();
    twinmeleon::d3d12_runtime_preset encode_resolve;
    require(encode_resolve.load(
                (preset_directory /
                    "optiscaler-nr-encode-resolve.d3d12.twab").c_str()).loaded &&
            encode_resolve.action_count() == 15 &&
            encode_resolve.cluster_count() == 5 &&
            encode_resolve.capture_a_index() == 5 &&
            encode_resolve.capture_b_index() == 14 &&
            encode_resolve.capture_a_resource_index() == 0 &&
            encode_resolve.capture_b_resource_index() == 0,
        "The encode/resolve preset must capture the same output before encode and after resolve.");
    require_streamline_preset(
        preset_directory / "streamline-sample-dlss-sr.d3d12.twab", 13, 2, 12);
    require_streamline_preset(
        preset_directory / "streamline-sample-dlaa.d3d12.twab", 36, 5, 35);

    twinmeleon::d3d12_runtime_preset nr_boundaries;
    require(nr_boundaries.load(
                (preset_directory /
                    "optiscaler-nr-dx12-shared.d3d12.twab").c_str()).loaded &&
            nr_boundaries.action_count() == 8 && nr_boundaries.cluster_count() == 2 &&
            nr_boundaries.capture_a_index() == 0 && nr_boundaries.capture_b_index() == 7 &&
            nr_boundaries.capture_a_resource_index() == 0 &&
            nr_boundaries.capture_b_resource_index() == 0 &&
            nr_boundaries.is_cluster_start(7) &&
            nr_boundaries.resource_role(0) == 0 && nr_boundaries.resource_role(7) == 0,
        "The shared DX12 NR output boundary preset did not preserve independent, resource-related clusters.");
    const std::uint64_t sample_nr_entry[] =
        { 3,1920,1080,1,1,10,5,4294967295,8,64,0 };
    const std::uint64_t jwe3_nr_entry[] =
        { 3,1920,1080,1,1,26,4,4294967295,8,64,0 };
    const std::uint64_t sample_nr_exit[] =
        { 3,1920,1080,1,1,10,5,4294967295,8,4,0 };
    const std::uint64_t jwe3_nr_exit[] =
        { 3,1920,1080,1,1,26,4,4294967295,8,192,0 };
    const auto shared_boundary_passes = [&](std::size_t index,
                                            std::span<const std::uint64_t> values) {
        twinmeleon::d3d12_runtime_preferred_score score;
        return nr_boundaries.matches(index,
                   twinmeleon::d3d12_runtime_action_kind::transition_barrier,
                   values, 1920, 1080, &score) &&
            nr_boundaries.preferred_score_passes(index, score, true);
    };
    require(shared_boundary_passes(0, sample_nr_entry) &&
            shared_boundary_passes(0, jwe3_nr_entry) &&
            shared_boundary_passes(7, sample_nr_exit) &&
            shared_boundary_passes(7, jwe3_nr_exit),
        "The shared DX12 NR preset did not admit both observed games through the same 90-point boundary rules.");

    twinmeleon::d3d12_runtime_preset qube_dlss_preset;
    const twinmeleon::d3d12_runtime_preset_load_result qube_dlss_result =
        qube_dlss_preset.load(
            (preset_directory / "qube-remastered-dlss.d3d12.twab").c_str());
    require(qube_dlss_result.loaded, "The QUBE DLSS runtime preset could not be loaded.");
    require(qube_dlss_preset.action_count() == 27, "The QUBE DLSS action count changed.");
    require(qube_dlss_preset.cluster_count() == 3,
        "The QUBE DLSS preset lost its cross-environment independent clusters.");
    require(qube_dlss_preset.capture_a_index() == 0, "The QUBE DLSS A capture point changed.");
    require(qube_dlss_preset.feature_end_index() == 25,
        "The QUBE DLSS logical feature end changed.");
    require(qube_dlss_preset.capture_b_index() == 26,
        "The QUBE DLSS physical B capture point changed.");
    require(
        qube_dlss_preset.capture_a_uses_lookback_selector() &&
            qube_dlss_preset.capture_a_lookback_limit() == 32,
        "The QUBE DLSS A relation selector changed.");
    require(
        qube_dlss_preset.capture_b_resource_index() == 26,
        "The QUBE DLSS B resource binding changed.");
    require(
        qube_dlss_preset.token(0) != nullptr &&
            qube_dlss_preset.token(0)->kind ==
                twinmeleon::d3d12_runtime_action_kind::set_pipeline_state,
        "The QUBE DLSS cross-environment effect anchor changed.");
    require(
        qube_dlss_preset.token(25) != nullptr &&
            qube_dlss_preset.token(25)->kind ==
                twinmeleon::d3d12_runtime_action_kind::set_descriptor_heaps,
        "The QUBE DLSS logical feature cluster end changed.");
    require(
        qube_dlss_preset.token(25)->match_mode ==
            twinmeleon::d3d12_runtime_match_mode::relation,
        "The QUBE DLSS logical end is no longer relation-matched.");
    require(
        qube_dlss_preset.token(26) != nullptr &&
            qube_dlss_preset.token(26)->kind ==
                twinmeleon::d3d12_runtime_action_kind::transition_barrier,
        "The QUBE DLSS downstream B resource anchor changed.");
    require(
        qube_dlss_preset.resource_role(26) == 2,
        "The QUBE DLSS downstream B resource role changed.");

    const std::filesystem::path relation_path =
        std::filesystem::temp_directory_path() / "twinmeleon-d3d12-relation-preset.twab";
    {
        std::ofstream relation_file(relation_path, std::ios::binary | std::ios::trunc);
        relation_file <<
            "TWINMELEON_D3D12_AB_PRESET_V2\n"
            "schema=2\n"
            "api=d3d12\n"
            "scope_label=relation parser test\n"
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
    twinmeleon::d3d12_runtime_preset relation_preset;
    const twinmeleon::d3d12_runtime_preset_load_result relation_result =
        relation_preset.load(relation_path.c_str());
    std::filesystem::remove(relation_path);
    require(relation_result.loaded, "A relation-mode D3D12 preset could not be loaded.");
    require(relation_preset.resource_role(0) == 0 && relation_preset.resource_role(1) == 0,
        "A relation-mode preset lost its resource role.");
    const twinmeleon::d3d12_runtime_token *relation_first = relation_preset.token(0);
    require(relation_first != nullptr, "A relation-mode preset lost its first token.");
    auto relation_values = relation_first->values;
    relation_values[1] = 2560;
    relation_values[2] = 1440;
    require(
        relation_preset.matches(
            0,
            relation_first->kind,
            std::span<const std::uint64_t>(relation_values.data(), relation_first->value_count)),
        "A relation-mode token rejected unrequired descriptor dimensions.");
    relation_values[7] = 1;
    require(
        !relation_preset.matches(
            0,
            relation_first->kind,
            std::span<const std::uint64_t>(relation_values.data(), relation_first->value_count)),
        "A relation-mode token accepted a modified required field.");
}
