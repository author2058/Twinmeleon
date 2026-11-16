#include "../src/discovery/d3d11_runtime_preset.hpp"
#include "../src/discovery/d3d12_runtime_preset.hpp"
#include "../src/discovery/runtime_occurrence_resolver.hpp"
#include "../src/discovery/runtime_resource_similarity.hpp"
#include "../src/discovery/d3d11_resource_capabilities.hpp"
#include "../src/discovery/numeric_text.hpp"
#include "../src/backends/reshade/generated_preset_file.hpp"

#include <cstdlib>
#include <algorithm>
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

void test_shared_csv_fields()
{
    using namespace twinmeleon;
    std::array<std::uint64_t, 3> values = {};
    std::uint8_t count = 0;
    const auto parse = [&](std::string_view text) {
        count = 0;
        return parse_csv_fields(text, values.size(), count,
            [&](std::string_view field, std::size_t index) noexcept {
                return parse_unsigned_decimal(field, values[index]);
            });
    };
    require(parse("1,2,18446744073709551615") && count == 3 && values[2] == UINT64_MAX,
        "Shared CSV parser lost decimal fields or uint64 maximum.");
    require(!parse("1,2,3,4") && !parse("1,,2") && !parse("-1") &&
            !parse("18446744073709551616") && !parse("*") && !parse(" 1"),
        "Shared CSV parser accepted overflow, an empty field, or a non-decimal.");
    require(parse("1,") && count == 1 && parse("") && count == 0,
        "Shared CSV parser changed existing TWAB empty/trailing-field handling.");
    std::uint8_t mask = 0;
    require(parse_csv_fields("*,2,*", values.size(), count,
        [&](std::string_view field, std::size_t index) noexcept {
            if (field == "*")
                return true;
            mask |= static_cast<std::uint8_t>(1U << index);
            return parse_unsigned_decimal(field, values[index]);
        }) && count == 3 && mask == 2,
        "Shared CSV parser lost the DX11 caller's wildcard mask.");
}

template <typename Preset, typename Failure>
void test_shared_preset_structure(std::string_view api, std::string_view actions)
{
    const std::string header = "TWINMELEON_" + std::string(api == "d3d11" ? "D3D11" : "D3D12") +
        "_AB_PRESET_V2\nschema=2\napi=" + std::string(api) + "\n";
    const std::string program = header +
        "required_action_count=2\nfeature_start_cluster=0\nfeature_end_cluster=0\n"
        "capture_a=before_cluster,0\ncapture_b=after_cluster,0\n"
        "capture_b_resource=at_cluster,0\ncluster=0\n" + std::string(actions);
    Preset preset;
    const auto last_line = [](const std::string &text) {
        return static_cast<std::uint32_t>(std::count(text.begin(), text.end(), '\n') + 1);
    };
    const auto change = [&](std::string_view from, std::string_view to) {
        auto text = program;
        text.replace(text.find(from), from.size(), to);
        return text;
    };
    const auto rejected = [&](const std::string &text, Failure failure, std::uint32_t line) {
        const auto result = preset.load_content(text);
        if (result.loaded || preset.loaded() || result.failure != failure || result.line != line)
            std::cerr << api << " expected " << static_cast<unsigned>(failure) << ':' << line
                << ", actual " << static_cast<unsigned>(result.failure) << ':' << result.line
                << ", loaded " << result.loaded << '\n' << text << '\n';
        require(!result.loaded && !preset.loaded() && result.failure == failure && result.line == line,
            "Shared preset parser changed a failure diagnostic or accepted invalid topology.");
    };
    require(preset.load_content(program).loaded && preset.cluster_count() == 1 &&
            preset.action_count() == 2 && preset.capture_a_index() == 0 && preset.capture_b_index() == 1,
        "Shared topology did not derive the authored A/B cluster boundaries.");
    auto crlf = program;
    for (std::size_t position = 0; (position = crlf.find('\n', position)) != std::string::npos; position += 2)
        crlf.insert(position, 1, '\r');
    require(preset.load_content(crlf + "\r\n").loaded &&
            preset.load_content(program.substr(0, program.size() - 1)).loaded,
        "Shared envelope changed CRLF, blank-line or final-newline handling.");
    require(preset.load_content(program + "schema=wrong\nschema=2\napi=wrong\napi=" +
            std::string(api) + "\noccurrence_selection=live_score\n").loaded &&
            preset.scores_live_occurrences(),
        "Shared envelope lost last-declaration-wins or live occurrence selection.");
    rejected("", Failure::invalid_header, 1);
    rejected("wrong\n", Failure::invalid_header, 1);
    rejected("\xEF\xBB\xBF" + program, Failure::invalid_utf8_bom, 0);
    rejected(program + "missing_equals\n", Failure::invalid_field, last_line(program));
    rejected(program + "unknown=value=with_equals\n", Failure::invalid_field, last_line(program));
    rejected(program + "occurrence_selection=wrong\n", Failure::invalid_field, last_line(program));
    rejected(program + "occurrence_selection=live_score\noccurrence_selection=live_score\n",
        Failure::invalid_field, last_line(program) + 1);
    for (const auto suffix : {"schema=wrong\n", "api=wrong\n", "api=wrong=extra\n"})
    {
        const auto invalid = program + suffix;
        rejected(invalid, Failure::inconsistent_action_count, last_line(invalid));
    }
    for (const auto replacement : {"feature_start_cluster=128", "feature_end_cluster=128",
        "capture_a=before_cluster,128", "capture_b=after_cluster,128",
        "capture_b_resource=at_cluster,128", "required_action_count=1"})
    {
        const std::string_view field(replacement);
        const auto equals = field.find('=');
        const auto begin = program.find(field.substr(0, equals + 1));
        auto invalid = program;
        invalid.replace(begin, program.find('\n', begin) - begin, field);
        rejected(invalid, Failure::inconsistent_action_count, last_line(invalid));
    }
    rejected(change("capture_a=before_cluster,0", "capture_a=after_cluster,0"), Failure::invalid_field, 7);
    rejected(change("\ncluster=0\n", "\ncluster=1\n"), Failure::invalid_field, 10);
    rejected(header + "cluster=0\ncluster=1\n", Failure::invalid_field, 5);
    rejected(header + "action=dispatch|1,1,1\n", Failure::action_capacity, 4);
    rejected(program + "cluster=1\n", Failure::inconsistent_action_count, last_line(program) + 1);
    const auto omitted_resource = change("capture_b_resource=at_cluster,0\n", "");
    if (api == "d3d11")
        rejected(omitted_resource, Failure::inconsistent_action_count, last_line(omitted_resource));
    else
        require(preset.load_content(omitted_resource).loaded && preset.capture_b_index() == 1,
            "DX12 lost its optional B resource cluster default.");
    const auto malformed_count = change("required_action_count=2", "required_action_count=bad");
    rejected(malformed_count, api == "d3d11" ? Failure::inconsistent_action_count : Failure::invalid_field,
        api == "d3d11" ? last_line(malformed_count) : 4);

    // Multiple actions per independent cluster: not just singleton topology.
    const auto split = change("capture_b_resource=at_cluster,0\ncluster=0\n",
        "capture_b_resource=at_cluster,1\ncluster=0\n");
    auto multi = split;
    const auto second_action = multi.find("action=", multi.find("action=") + 1);
    multi.insert(second_action, "cluster=1\n");
    require(preset.load_content(multi).loaded && preset.cluster_count() == 2 &&
            preset.capture_a_index() == 0 && preset.capture_b_index() == 1,
        "Shared topology merged a later resource cluster into the feature cluster.");
}

void test_both_preset_structures()
{
    using namespace twinmeleon;
    test_shared_preset_structure<d3d11_runtime_preset, d3d11_runtime_preset_failure>("d3d11",
        "action=cs_shader_resource|0,1,1,1280,720,10,168|bind=a\n"
        "action=ps_shader_resource|0,1,1,1920,1080,10,136|bind=b\n");
    test_shared_preset_structure<d3d12_runtime_preset, d3d12_runtime_preset_failure>("d3d12",
        "action=transition_barrier|3,1280,720,1,1,10,4,4294967295,8,192,0\n"
        "action=transition_barrier|3,1920,1080,1,1,10,4,4294967295,8,192,0\n");
}

void test_preferred_resource_evidence()
{
    using namespace twinmeleon;
    using runtime_resource_similarity::frame_input_evidence;
    require(d3d11_resource_capabilities(168) == 5 &&
            frame_input_evidence(10, d3d11_resource_capabilities(168)) == frame_input_evidence(10, 5),
        "Frame evidence disagrees between equivalent DX11 and DX12 capabilities.");
    require(frame_input_evidence(10, 5) > frame_input_evidence(10, 4) &&
            frame_input_evidence(10, 4) != 0 && frame_input_evidence(41, 4) != 0,
        "Frame-input evidence lost color preference or filtered compute-only intermediates.");
    const std::string program =
        "TWINMELEON_D3D11_AB_PRESET_V2\nschema=2\napi=d3d11\n"
        "occurrence_selection=live_score\nrequired_action_count=3\n"
        "feature_start_cluster=1\nfeature_end_cluster=1\n"
        "capture_a=before_cluster,1\ncapture_b=after_cluster,1\n"
        "capture_b_resource=at_cluster,2\ncluster=0\n"
        "action=cs_shader_resource|0,1,1,1280,720,10,168|bind=a\n"
        "match=relation|required=2|preferred=0,1,3,4,5,6\ncluster=1\n"
        "action=cs_shader|1,200,12345\nmatch=relation|required=0|preferred=1,2\n"
        "cluster=2\naction=ps_shader_resource|0,1,1,1920,1080,10,136|bind=b"
        "|relation=same_dimensions_as_output|relation_mode=preferred\n"
        "match=relation|required=2|preferred=0,1,3,4,5,6\n";
    d3d11_runtime_preset preset;
    require(preset.load_content(program).loaded && preset.scores_live_occurrences(),
        "DX11 preferred-evidence program did not load.");
    const std::array<std::uint64_t, 7> original = {0,1,1,1280,720,10,168};
    auto scaled = original;
    scaled[3] = 640; scaled[4] = 360;
    runtime_candidate_score score;
    require(preset.matches(0, d3d11_runtime_action_kind::cs_shader_resource, scaled, &score) &&
        runtime_normalized_score(score) == 100,
        "DX11 penalized uniform model-resolution scaling.");
    auto similar_format = scaled;
    similar_format[5] = 11;
    require(preset.matches(0, d3d11_runtime_action_kind::cs_shader_resource, similar_format, &score) &&
        score.score == 595 && score.maximum == 600,
        "DX11 same-family formats did not use shared graded similarity.");
    auto altered = original;
    altered[3] = 720; altered[4] = 1280;
    altered[6] = 136;
    require(preset.matches(0, d3d11_runtime_action_kind::cs_shader_resource, altered, &score) &&
        runtime_normalized_score(score) < 100 && preset.preferred_score_passes(0, score, true),
        "Preferred aspect/usage differences became implicit DX11 hard gates.");
    const auto weaker_score = score;
    const auto related = preset.include_relation_score(2, score, true);
    const auto unrelated = preset.include_relation_score(2, score, false);
    require(related.score == unrelated.score + 100 && related.maximum == unrelated.maximum &&
        preset.preferred_score_passes(2, score, false),
        "DX11 preferred resource relations rejected instead of ranking.");
    auto missing = original;
    missing[2] = 0;
    require(!preset.matches(0, d3d11_runtime_action_kind::cs_shader_resource, missing, &score),
        "DX11 accepted a missing required resource.");
    const std::array<std::uint64_t, 3> changed_shader = {1,200,67890};
    require(preset.matches(1, d3d11_runtime_action_kind::cs_shader, changed_shader, &score) &&
        score.score == 100 && score.maximum == 200,
        "DX11 shader identity difference did not contribute preferred evidence.");
    runtime_occurrence_resolver resolver;
    for (const auto candidate_score : {weaker_score, runtime_candidate_score{600,600}})
    {
        runtime_occurrence_probe probe;
        probe.ordinal = resolver.begin_candidate();
        probe.a_width = 1280; probe.a_height = 720; probe.completed = true;
        probe.preferred_score = candidate_score.score;
        probe.preferred_maximum = candidate_score.maximum;
        resolver.record_completed(probe);
    }
    require(resolver.finish_scope(true, true) == runtime_occurrence_scope_result::selected &&
        resolver.selected_ordinal() == 1 && resolver.selected_score() == 100,
        "DX11 evidence failed to select a later higher-scored occurrence.");
    auto threshold = program;
    const auto preferred = threshold.find("preferred=0,1,3,4,5,6");
    threshold.insert(preferred + std::string("preferred=0,1,3,4,5,6").size(), "|minimum_score=100");
    require(preset.load_content(threshold).loaded &&
        preset.matches(0, d3d11_runtime_action_kind::cs_shader_resource, altered, &score) &&
        !preset.preferred_score_passes(0, score, true),
        "DX11 explicit minimum score was ignored.");
    for (const std::string invalid : {"required=2|preferred=2", "preferred=7", "preferred=0,", "preferred=0|minimum_score=101"})
    {
        auto malformed = program;
        const auto begin = malformed.find("match=relation|") + 15;
        malformed.replace(begin, malformed.find('\n', begin) - begin, invalid);
        require(!preset.load_content(malformed).loaded, "DX11 accepted a malformed scoring rule.");
    }
}
} // namespace

void run_d3d11_runtime_preset_tests()
{
    test_shared_csv_fields();
    test_both_preset_structures();
    test_preferred_resource_evidence();
    const std::filesystem::path source_file = std::filesystem::weakly_canonical(__FILE__);
    const std::filesystem::path preset_path = source_file.parent_path().parent_path() /
        "presets" / "d3d11" / "qube-remastered-dlss.d3d11.twab";

    twinmeleon::d3d11_runtime_preset preset;
    const twinmeleon::d3d11_runtime_preset_load_result result = preset.load(preset_path.c_str());
    require(result.loaded, "The generated D3D11 runtime preset could not be loaded.");
    require(preset.action_count() == 5, "The D3D11 preset action count changed.");
    require(preset.cluster_count() == 5, "The D3D11 preset did not preserve five independent clusters.");
    require(preset.feature_start_index() == 2, "The D3D11 feature start changed.");
    require(preset.feature_end_index() == 3, "The D3D11 feature end changed.");
    require(preset.capture_a_index() == 2, "D3D11 A is not before the selected feature cluster.");
    require(preset.capture_b_index() == 4, "D3D11 B is not after the selected end cluster.");
    require(
        preset.is_cluster_start(0) && preset.is_cluster_start(1) &&
            preset.is_cluster_start(2) && preset.is_cluster_start(3) &&
            preset.is_cluster_start(4),
        "The D3D11 cluster boundaries changed.");

    const twinmeleon::d3d11_runtime_token *first = preset.token(0);
    require(first != nullptr, "The D3D11 preset did not expose its first token.");
    require(
        first->bind_role == twinmeleon::d3d11_runtime_resource_role::capture_a,
        "The D3D11 preset lost its pre-entry color-resource A role.");
    require(
        preset.kind_matches(0, twinmeleon::d3d11_runtime_action_kind::cs_shader_resource) &&
            preset.kind_matches(0, twinmeleon::d3d11_runtime_action_kind::ps_shader_resource) &&
            !preset.kind_matches(0, twinmeleon::d3d11_runtime_action_kind::cs_unordered_access),
        "The generic A token did not accept exactly the CS/PS shader-resource stages.");
    require(
        (first->value_mask & (1U << 3)) == 0 &&
            (first->value_mask & (1U << 4)) == 0,
        "The D3D11 preset accidentally fixed the input resolution.");

    const std::uint64_t first_1080p[] = { 0, 1, 1, 1129, 636, 10, 168 };
    const std::uint64_t first_1440p[] = { 0, 1, 1, 1506, 847, 10, 168 };
    require(
        preset.matches(0, twinmeleon::d3d11_runtime_action_kind::cs_shader_resource, first_1080p),
        "The D3D11 preset rejected its observed input relation.");
    require(
        preset.matches(0, twinmeleon::d3d11_runtime_action_kind::ps_shader_resource, first_1440p),
        "The D3D11 preset is resolution-specific.");
    auto wrong_format = std::array<std::uint64_t, 7>{ 0, 1, 1, 1129, 636, 11, 168 };
    require(
        !preset.matches(0, twinmeleon::d3d11_runtime_action_kind::cs_shader_resource, wrong_format),
        "The D3D11 preset accepted a changed required format.");

    const twinmeleon::d3d11_runtime_token *output = preset.token(1);
    require(
        output != nullptr &&
            output->bind_role == twinmeleon::d3d11_runtime_resource_role::output_extent &&
            output->relation == twinmeleon::d3d11_runtime_resource_relation::larger_than_a,
        "The D3D11 preset lost its output resource relation.");

    const twinmeleon::d3d11_runtime_token *last = preset.token(4);
    require(
        last != nullptr &&
            last->bind_role == twinmeleon::d3d11_runtime_resource_role::capture_b &&
            last->relation == twinmeleon::d3d11_runtime_resource_relation::same_dimensions_as_output,
        "The D3D11 preset lost its post-cluster B selector.");

    std::ifstream source_stream(preset_path, std::ios::binary);
    std::string schema3_text{
        std::istreambuf_iterator<char>(source_stream),
        std::istreambuf_iterator<char>()};
    const std::string original_hash_line =
        "scope_executable_sha256=" + preset.metadata().scope_executable_sha256();
    schema3_text.replace(
        schema3_text.find(original_hash_line),
        original_hash_line.size(),
        "scope_executable_sha256=" + std::string(64, 'C'));
    const std::filesystem::path schema3_path =
        std::filesystem::temp_directory_path() / "twinmeleon-d3d11-schema3-preset.twab";
    {
        std::ofstream schema3_file(schema3_path, std::ios::binary | std::ios::trunc);
        schema3_file << schema3_text;
    }
    twinmeleon::runtime_preset_environment matching_environment;
    matching_environment.executable_sha256 = std::string(64, 'C');
    twinmeleon::d3d11_runtime_preset schema3_preset;
    const twinmeleon::d3d11_runtime_preset_load_result schema3_result =
        schema3_preset.load(schema3_path.c_str(), &matching_environment);
    require(schema3_result.loaded && schema3_result.schema_version == 3 &&
            schema3_result.requires_environment_gate,
        "A complete D3D11 V3 preset did not pass its matching executable gate.");
    require(schema3_preset.metadata().preset_id() ==
            "twinmeleon.qube-remastered.d3d11.dlss",
        "The D3D11 V3 preset identity was not preserved.");

    twinmeleon::runtime_preset_environment wrong_environment;
    wrong_environment.executable_sha256 = std::string(64, 'D');
    const twinmeleon::d3d11_runtime_preset_load_result mismatch_result =
        schema3_preset.load(schema3_path.c_str(), &wrong_environment);
    require(!mismatch_result.loaded &&
            mismatch_result.failure ==
                twinmeleon::d3d11_runtime_preset_failure::environment_mismatch,
        "A game-version D3D11 V3 preset loaded in the wrong executable environment.");

    std::string technology_text = schema3_text;
    technology_text.replace(
        technology_text.find("scope_kind=game_version"),
        std::string("scope_kind=game_version").size(),
        "scope_kind=technology");
    const std::string scope_hash_field =
        "scope_executable_sha256=" + std::string(64, 'C');
    const auto scope_hash_position = technology_text.find(scope_hash_field);
    require(scope_hash_position != std::string::npos,
        "The technology-scope fixture lost its executable hash field.");
    // Keep the existing LF/CRLF as a blank line; the parser accepts either.
    technology_text.erase(scope_hash_position, scope_hash_field.size());
    {
        std::ofstream technology_file(schema3_path, std::ios::binary | std::ios::trunc);
        technology_file << technology_text;
    }
    const twinmeleon::d3d11_runtime_preset_load_result technology_result =
        schema3_preset.load(schema3_path.c_str(), &wrong_environment);
    require(technology_result.loaded && !technology_result.requires_environment_gate &&
            schema3_preset.metadata().scope_kind() ==
                twinmeleon::runtime_preset_scope_kind::technology,
        "A technology-scope D3D11 V3 preset incorrectly required an executable gate.");
    twinmeleon::d3d11_runtime_preset in_memory;
    const auto content_result = in_memory.load_content(technology_text, &wrong_environment);
    require(content_result.loaded &&
            in_memory.action_count() == schema3_preset.action_count(),
        "The in-memory D3D11 preview parser differs from file import.");
    std::filesystem::remove(schema3_path);

    const std::filesystem::path save_directory = std::filesystem::temp_directory_path() /
        ("twinmeleon-confirmed-preset-test-" + std::to_string(GetTickCount64()));
    std::filesystem::create_directory(save_directory);
    std::wstring directory = save_directory.wstring() + L"\\";
    std::wstring saved;
    require(twinmeleon::write_confirmed_preset(directory, "MyEffect.d3d11.twab",
                technology_text, saved).empty(),
        "A confirmed D3D11 preset was not written.");
    require(twinmeleon::write_confirmed_preset(directory, "MyEffect.d3d11.twab",
                technology_text, saved).size() != 0,
        "A confirmed preset unexpectedly overwrote an existing file.");
    require(twinmeleon::write_confirmed_preset(directory, "..\\escape.twab",
                technology_text, saved).size() != 0,
        "A confirmed preset accepted path traversal.");
    twinmeleon::d3d11_runtime_preset saved_preset;
    require(saved_preset.load(saved.c_str(), &wrong_environment).loaded,
        "The saved human-readable D3D11 TWAB could not be imported.");
    std::filesystem::remove_all(save_directory);

}
