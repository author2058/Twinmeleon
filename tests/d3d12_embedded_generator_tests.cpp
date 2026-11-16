#include "../src/discovery/d3d12_embedded_preset_generator.hpp"
#include "../src/discovery/d3d12_runtime_preset.hpp"
#include "../src/discovery/d3d12_provisional_anchor.hpp"
#include "../src/discovery/d3d12_input_origins.hpp"

#include <Windows.h>

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace
{
void provisional_input_anchor_scoring()
{
    using namespace twinmeleon;
    d3d12_runtime_preset preset;
    const std::string program =
        "TWINMELEON_D3D12_AB_PRESET_V2\nschema=2\napi=d3d12\n"
        "scope_label=provisional anchor test\noccurrence_selection=live_score\n"
        "required_action_count=3\nfeature_start_cluster=1\nfeature_end_cluster=2\n"
        "capture_a=before_cluster,1\ncapture_b=after_cluster,2\n"
        "capture_a_resource_action=0\ncapture_b_resource_action=0\n"
        "cluster=0\naction=transition_barrier|3,1920,1080,1,1,10,4,4294967295,8,64,0\n"
        "match=relation|resource=R0|required=8,9|preferred=0,1,2,3,4,5,6,7,10\n"
        "cluster=1\naction=dispatch|240,135,1\nmatch=relation|preferred=0,1,2\n"
        "cluster=2\naction=dispatch|240,135,1\n"
        "match=relation|resource=R0|uav=0,5|preferred=0,1,2\n";
    const auto check = [](bool ok) {
        if (!ok) { std::cerr << "Provisional anchor selection regression.\n"; std::exit(EXIT_FAILURE); }
    };
    check(preset.load_content(program).loaded);
    const std::array<std::uint64_t, 11> tiny = {3,1,1,1,1,54,5,4294967295,8,64,0};
    auto image = tiny;
    image[1] = 1920; image[2] = 1080; image[5] = 26; image[6] = 4;
    auto reduced = image;
    reduced[1] = 1280; reduced[2] = 720;
    d3d12_runtime_preferred_score tiny_score, image_score, reduced_score;
    check(preset.matches(0, d3d12_runtime_action_kind::transition_barrier, tiny, 1920,1080,&tiny_score));
    check(preset.matches(0, d3d12_runtime_action_kind::transition_barrier, image,1920,1080,&image_score));
    check(preset.matches(0, d3d12_runtime_action_kind::transition_barrier,reduced,1920,1080,&reduced_score));
    const runtime_candidate_competition later = {
        runtime_candidate_phase::provisional, runtime_candidate_phase::provisional,
        runtime_candidate_tie::take_later};
    check(runtime_candidate_wins(image_score,tiny_score,later));
    check(!runtime_candidate_wins(tiny_score,image_score,later));
    check(runtime_candidate_wins(reduced_score,tiny_score,later));
    check(runtime_candidate_wins(image_score,image_score,later));
    check(can_reselect_input_anchor(preset,1));
    check(!can_reselect_input_anchor(preset,2));
    d3d12_input_origins<std::uint64_t, 2> origins;
    check(origins.remember(299, {900,900}, 64));
    check(origins.remember(230, image_score, 64));
    // A descriptor chooses identity 230 even if a different texture scores higher.
    check(origins.find(230) && origins.find(230)->resource == 230);
    check(!origins.find(999));
    check(!origins.remember(999, image_score, 64));
    origins.transition(230, 8, false);
    check(!origins.find(230));
    origins.transition(230, 64, true);
    check(origins.find(230) && origins.find(230)->state == 64);
    origins.clear();
    check(!origins.find(230));
}

void resource_chain_without_nr_choreography()
{
    // Two bridging resources, no intermediate UAV/read/restore sequence, and
    // a 4->192 input state instead of the former mandatory 8->64 transition.
    using action = std::pair<std::string, std::string>;
    std::vector<action> actions;
    const auto add = [&](std::string op, std::string values) {
        const auto seq = actions.size();
        actions.emplace_back(std::move(op), std::move(values));
        return seq;
    };
    add("resource_definition", "1,3,1920,1080,1,1,10,4,0,0,0,0,0,101");
    add("resource_definition", "2,3,1920,1080,1,1,10,4,0,0,0,0,0,102");
    add("resource_definition", "3,3,1920,1080,1,1,10,4,0,0,0,0,0,103");
    add("pipeline_definition", "10,0,1000,0,0,0,111");
    add("pipeline_definition", "20,0,2000,0,0,0,222");
    add("transition_barrier", "1,4294967295,4,192,0");
    add("set_pipeline_state", "10");
    const auto table_a = add("set_compute_root_descriptor_table", "0");
    add("descriptor_candidate", std::to_string(table_a) + ",0,0,2,101,1,1,0");
    add("descriptor_candidate", std::to_string(table_a) + ",0,1,3,102,1,1,0");
    add("descriptor_candidate", std::to_string(table_a) + ",0,2,3,103,1,1,0");
    add("descriptor_candidate", std::to_string(table_a) + ",0,3,2,9999,1,1,0");
    add("dispatch", "4,4,1");
    add("set_marker", "0,0,0");
    add("transition_barrier", "1,4294967295,192,8,0");
    add("set_pipeline_state", "20");
    const auto table_b = add("set_compute_root_descriptor_table", "0");
    add("descriptor_candidate", std::to_string(table_b) + ",0,0,2,102,1,1,0");
    add("descriptor_candidate", std::to_string(table_b) + ",0,1,2,103,1,1,0");
    add("descriptor_candidate", std::to_string(table_b) + ",0,2,3,101,1,1,0");
    add("dispatch", "4,4,1");
    const auto directory = std::filesystem::temp_directory_path() /
        ("twinmeleon-chain-generation-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directory(directory);
    std::vector<std::filesystem::path> files;
    const auto write = [&](bool enabled, unsigned frame, unsigned list,
                           const std::vector<action> &rows, bool truncated = false) {
        const auto path = directory / (std::string("Twinmeleon.Discovery.") +
            (enabled ? "ON.Sweep.2" : "OFF.Sweep.1") + ".List." +
            std::to_string(list) + ".Repeat." + std::to_string(frame) + ".jsonl");
        files.push_back(path);
        std::ofstream file(path, std::ios::binary); // ASCII is UTF-8, no BOM.
        file << "{\"anchor\":\"generic_frame_list_batch\",\"capture\":\""
            << (enabled ? "on" : "off") << "\",\"submission_verified\":true,\"sweep_id\":"
            << (enabled ? 2 : 1) << ",\"sweep_repetition\":" << frame
            << ",\"action_count\":" << rows.size() << "}\n";
        for (std::size_t seq = 0; seq < rows.size(); ++seq)
            file << "{\"seq\":" << seq << ",\"op\":\"" << rows[seq].first
                << "\",\"v\":[" << rows[seq].second << "]}\n";
        file << "{\"complete\":true,\"close_hresult\":0,\"descriptor_candidates_truncated\":"
            << (truncated ? 1 : 0) << "}\n";
    };
    for (unsigned frame = 0; frame != 3; ++frame)
    {
        write(true, frame, 0, actions);
        write(true, frame, 1, actions); // Multiple instances must not erase a rule.
        auto different_effect = actions;
        different_effect[3].second = "10,0,1000,0,0,0,333";
        different_effect[4].second = "20,0,2000,0,0,0,444";
        write(false, frame, 0, different_effect);
    }
    const auto result = twinmeleon::generate_d3d12_resource_chain_presets(directory.wstring(), 1, 2);
    bool passed = result.error.empty() && result.candidates.size() == 1 &&
        result.qualified_count == 1;
    if (passed)
    {
        twinmeleon::d3d12_runtime_preset preset;
        passed = preset.load_content(result.candidates[0].program).loaded &&
            result.candidates[0].label.find("partial descriptor evidence") != std::string::npos &&
            result.candidates[0].program.find("|resource=R0|uav=0,2") != std::string::npos &&
            result.candidates[0].program.find("|resource=R0|srv=") != std::string::npos;
    }
    for (unsigned frame = 0; frame != 3; ++frame) write(false, frame, 0, actions);
    const auto unchanged = twinmeleon::generate_d3d12_resource_chain_presets(directory.wstring(), 1, 2);
    passed = passed && unchanged.candidates.empty();
    write(false, 1, 0, actions, true);
    const auto truncated = twinmeleon::generate_d3d12_resource_chain_presets(directory.wstring(), 1, 2);
    passed = passed && truncated.error.find("descriptor candidate capacity") != std::string::npos;
    for (const auto &file : files) std::filesystem::remove(file);
    std::filesystem::remove(directory);
    if (!passed)
    {
        std::cerr << "Resource-chain generation still depends on the NR choreography: "
            << result.error << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void differently_shaped_handoff()
{
    using action = std::pair<std::string, std::string>;
    std::vector<action> on;
    const auto add = [&](std::string op, std::string values) {
        const auto seq = on.size();
        on.emplace_back(std::move(op), std::move(values));
        return seq;
    };
    add("resource_definition", "1,3,1280,720,1,1,10,4,0,0,0,0,0,101");
    add("resource_definition", "2,3,1920,1080,1,1,11,4,0,0,0,0,0,102");
    add("resource_definition", "3,3,1920,1080,1,1,11,4,0,0,0,0,0,103");
    add("resource_definition", "4,3,1280,720,1,1,10,4,0,0,0,0,0,104");
    const auto upstream_pipeline = add("pipeline_definition", "10,0,1000,0,0,0,111");
    const auto producer_pipeline = add("pipeline_definition", "20,0,2000,0,0,0,222");
    add("pipeline_definition", "30,0,3000,0,0,0,555");
    add("set_pipeline_state", "10");
    const auto upstream_table = add("set_compute_root_descriptor_table", "0");
    add("descriptor_candidate", std::to_string(upstream_table) + ",0,0,2,104,1,1,0");
    add("descriptor_candidate", std::to_string(upstream_table) + ",0,1,3,101,1,1,0");
    add("dispatch", "4,4,1");
    add("transition_barrier", "1,4294967295,8,64,0");
    add("set_pipeline_state", "20");
    const auto producer_table = add("set_compute_root_descriptor_table", "0");
    add("descriptor_candidate", std::to_string(producer_table) + ",0,0,2,101,1,1,0");
    add("descriptor_candidate", std::to_string(producer_table) + ",0,1,3,102,1,1,0");
    add("dispatch", "4,4,1");
    add("transition_barrier", "2,4294967295,8,64,0");
    add("set_pipeline_state", "30");
    const auto consumer_table = add("set_compute_root_descriptor_table", "0");
    add("descriptor_candidate", std::to_string(consumer_table) + ",0,0,2,102,1,1,0");
    add("descriptor_candidate", std::to_string(consumer_table) + ",0,1,3,103,1,1,0");
    add("dispatch", "4,4,1");
    auto off = on;
    off[upstream_pipeline].second = "10,0,1000,0,0,0,333";
    off[producer_pipeline].second = "20,0,2000,0,0,0,444";
    const auto directory = std::filesystem::temp_directory_path() /
        ("twinmeleon-different-size-handoff-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directory(directory);
    const auto write = [&](bool enabled, unsigned frame, const std::vector<action> &rows) {
        const auto path = directory / (std::string("Twinmeleon.Discovery.") +
            (enabled ? "ON.Sweep.2" : "OFF.Sweep.1") + ".List.0.Repeat." +
            std::to_string(frame) + ".jsonl");
        std::ofstream file(path, std::ios::binary); // ASCII is UTF-8, no BOM.
        file << "{\"anchor\":\"generic_frame_list_batch\",\"capture\":\""
            << (enabled ? "on" : "off") << "\",\"submission_verified\":true,\"sweep_id\":"
            << (enabled ? 2 : 1) << ",\"sweep_repetition\":" << frame
            << ",\"action_count\":" << rows.size() << "}\n";
        for (std::size_t seq = 0; seq < rows.size(); ++seq)
            file << "{\"seq\":" << seq << ",\"op\":\"" << rows[seq].first
                << "\",\"v\":[" << rows[seq].second << "]}\n";
        file << "{\"complete\":true,\"close_hresult\":0,\"descriptor_candidates_truncated\":0}\n";
    };
    for (unsigned frame = 0; frame != 3; ++frame)
    {
        write(false, frame, off);
        write(true, frame, on);
    }
    const auto result = twinmeleon::generate_d3d12_resource_chain_presets(directory.wstring(), 1, 2);
    bool found = false;
    for (const auto &candidate : result.candidates)
    {
        if (!candidate.label.starts_with("Full-frame handoff "))
            continue;
        twinmeleon::d3d12_runtime_preset parsed;
        found |= parsed.load_content(candidate.program).loaded &&
            candidate.program.find("1280,720") != std::string::npos &&
            candidate.program.find("1920,1080") != std::string::npos;
    }
    on.resize(19); // Keep the producer's safe output transition, omit its reader.
    off.resize(19);
    for (unsigned frame = 0; frame != 3; ++frame)
    {
        write(false, frame, off);
        write(true, frame, on);
    }
    const auto terminal = twinmeleon::generate_d3d12_resource_chain_presets(directory.wstring(), 1, 2);
    bool found_terminal = false;
    for (const auto &candidate : terminal.candidates)
        found_terminal |= candidate.label.starts_with("Full-frame handoff ");
    std::filesystem::remove_all(directory);
    if (!found || !found_terminal)
    {
        std::cerr << "Differently sized or terminal resource handoff was rejected: "
            << result.error << " / " << terminal.error << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void opaque_graphics_output_with_distinct_input()
{
    // The effect's producer is opaque, but a pre-effect smaller input is
    // readable before an ON-only full-frame UAV clear and a post-effect output
    // is readable before graphics consumes it. OFF must not generate the rule.
    using action = std::pair<std::string, std::string>;
    const std::vector<action> on = {
        {"resource_definition", "1,3,1280,720,1,1,10,5,0,0,0,0,0,101"},
        {"resource_definition", "2,3,1920,1080,1,1,10,4,0,0,0,0,0,102"},
        {"transition_barrier", "1,4294967295,8,192,0"},
        {"clear_uav_float", "2,0"},
        {"uav_barrier", "2,0"},
        {"transition_barrier", "2,4294967295,8,192,0"},
        {"draw_indexed_instanced", "6,1,0,0,0"},
    };
    auto off = on;
    off.erase(off.begin() + 3);
    const auto directory = std::filesystem::temp_directory_path() /
        ("twinmeleon-opaque-graphics-output-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directory(directory);
    const auto write = [&](bool enabled, unsigned frame, const std::vector<action> &rows) {
        const auto path = directory / (std::string("Twinmeleon.Discovery.") +
            (enabled ? "ON.Sweep.2" : "OFF.Sweep.1") + ".List.0.Repeat." +
            std::to_string(frame) + ".jsonl");
        std::ofstream file(path, std::ios::binary); // ASCII is UTF-8, no BOM.
        file << "{\"anchor\":\"generic_frame_list_batch\",\"capture\":\""
            << (enabled ? "on" : "off") << "\",\"submission_verified\":true,\"sweep_id\":"
            << (enabled ? 2 : 1) << ",\"sweep_repetition\":" << frame
            << ",\"action_count\":" << rows.size() << "}\n";
        for (std::size_t seq = 0; seq < rows.size(); ++seq)
            file << "{\"seq\":" << seq << ",\"op\":\"" << rows[seq].first
                << "\",\"v\":[" << rows[seq].second << "]}\n";
        file << "{\"complete\":true,\"close_hresult\":0,\"descriptor_candidates_truncated\":0}\n";
    };
    for (unsigned frame = 0; frame != 3; ++frame)
    {
        write(false, frame, off);
        write(true, frame, on);
    }
    const auto result = twinmeleon::generate_d3d12_resource_chain_presets(directory.wstring(), 1, 2);
    bool passed = result.error.empty() && result.candidates.size() == 1 &&
        result.candidates[0].label.starts_with("Graphics output ") &&
        result.candidates[0].program.find(
            "capture_a_resource_selector=largest_compatible_transition_before_first_action,32\n") !=
                std::string::npos &&
        result.candidates[0].program.find("capture_b_resource_action=1\n") != std::string::npos &&
        result.candidates[0].program.find("clear_uav_float|3,1920,1080") != std::string::npos;
    if (passed)
    {
        twinmeleon::d3d12_runtime_preset parsed;
        passed = parsed.load_content(result.candidates[0].program).loaded;
    }
    for (unsigned frame = 0; frame != 3; ++frame) write(false, frame, on);
    const auto unchanged = twinmeleon::generate_d3d12_resource_chain_presets(directory.wstring(), 1, 2);
    passed = passed && unchanged.candidates.empty();
    std::filesystem::remove_all(directory);
    if (!passed)
    {
        std::cerr << "Opaque graphics output did not preserve a distinct input boundary: "
            << result.error << " / " << unchanged.error << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void peripheral_output_without_extension_metadata()
{
    using action = std::pair<std::string, std::string>;
    const std::vector<action> on = {
        {"resource_definition", "1,3,1129,635,1,1,10,5,0,0,0,0,0,101"},
        {"resource_definition", "2,3,1920,1080,1,1,10,5,0,0,0,0,0,102"},
        {"transition_barrier", "1,4294967295,192,4,0"},
        {"draw_instanced", "4,1,0,0"}, // A must include this last input write.
        {"transition_barrier", "2,4294967295,4,8,0"},
        {"set_descriptor_heaps", "2,123"},
        {"uav_barrier", "2,0"}, // No public producer or extension metadata.
        {"transition_barrier", "2,4294967295,8,4,0"},
        {"transition_barrier", "2,4294967295,4,192,0"},
        {"draw_instanced", "4,1,0,0"},
    };
    auto off = on;
    off.erase(off.begin() + 4, off.begin() + 8);
    const auto directory = std::filesystem::temp_directory_path() /
        ("twinmeleon-peripheral-output-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directory(directory);
    const auto write = [&](bool enabled, unsigned frame, const std::vector<action> &rows) {
        const auto path = directory / (std::string("Twinmeleon.Discovery.") +
            (enabled ? "ON.Sweep.2" : "OFF.Sweep.1") + ".List.0.Repeat." +
            std::to_string(frame) + ".jsonl");
        std::ofstream file(path, std::ios::binary); // ASCII UTF-8, no BOM.
        file << "{\"anchor\":\"generic_frame_list_batch\",\"capture\":\""
            << (enabled ? "on" : "off") << "\",\"submission_verified\":true,\"sweep_id\":"
            << (enabled ? 2 : 1) << ",\"sweep_repetition\":" << frame
            << ",\"action_count\":" << rows.size() << "}\n";
        for (std::size_t seq = 0; seq < rows.size(); ++seq)
            file << "{\"seq\":" << seq << ",\"op\":\"" << rows[seq].first
                << "\",\"v\":[" << rows[seq].second << "]}\n";
        file << "{\"complete\":true,\"close_hresult\":0,\"descriptor_candidates_truncated\":0}\n";
    };
    for (unsigned frame = 0; frame != 3; ++frame)
    {
        auto variant = on;
        for (unsigned repeat = 0; repeat < frame; ++repeat)
            variant.insert(variant.begin() + 7, {"uav_barrier", "2,0"});
        write(true, frame, variant);
        write(false, frame, off);
    }
    const auto result = twinmeleon::generate_d3d12_resource_chain_presets(directory.wstring(), 1, 2);
    bool passed = result.error.empty() && result.candidates.size() == 1 &&
        result.candidates.front().label.starts_with("Peripheral boundary ");
    if (passed)
    {
        twinmeleon::d3d12_runtime_preset preset;
        const auto &program = result.candidates.front().program;
        passed = preset.load_content(program).loaded &&
            preset.capture_a_uses_lookback_selector() &&
            preset.capture_b_resource_index() == 2 &&
            program.find("nvapi") == std::string::npos &&
            program.find("dispatch|") == std::string::npos &&
            program.find("capture_b=after_cluster,1\n") != std::string::npos;
    }
    for (unsigned frame = 0; frame != 3; ++frame) write(false, frame, on);
    passed &= twinmeleon::generate_d3d12_resource_chain_presets(directory.wstring(), 1, 2)
        .candidates.empty();
    std::filesystem::remove_all(directory);
    if (!passed)
    {
        std::cerr << "Opaque peripheral boundary still requires a visible producer: "
            << result.error << '\n';
        std::exit(EXIT_FAILURE);
    }
}
}

void run_d3d12_embedded_generator_tests()
{
    provisional_input_anchor_scoring();
    resource_chain_without_nr_choreography();
    differently_shaped_handoff();
    opaque_graphics_output_with_distinct_input();
    peripheral_output_without_extension_metadata();
    const auto invalid = twinmeleon::generate_d3d12_resource_chain_presets(L"", 0, 0);
    if (invalid.error.empty() || !invalid.candidates.empty())
    {
        std::cerr << "Generator accepted a missing OFF/ON capture.\n";
        std::exit(EXIT_FAILURE);
    }

    // Opt-in replay of real, completed captures; CI does not require a game installation.
    std::array<wchar_t, 32768> directory = {};
    std::array<wchar_t, 64> off_text = {};
    std::array<wchar_t, 64> on_text = {};
    if (GetEnvironmentVariableW(L"TWMN_GENERATOR_TEST_DIR", directory.data(),
            static_cast<DWORD>(directory.size())) == 0 ||
        GetEnvironmentVariableW(L"TWMN_GENERATOR_TEST_OFF", off_text.data(),
            static_cast<DWORD>(off_text.size())) == 0 ||
        GetEnvironmentVariableW(L"TWMN_GENERATOR_TEST_ON", on_text.data(),
            static_cast<DWORD>(on_text.size())) == 0)
        return;
    const std::uint64_t off = _wcstoui64(off_text.data(), nullptr, 10);
    const std::uint64_t on = _wcstoui64(on_text.data(), nullptr, 10);
    const auto replay = twinmeleon::generate_d3d12_resource_chain_presets(directory.data(), off, on);
    std::cout << "Embedded generator replay: " << replay.candidates.size()
        << "/" << replay.qualified_count << " candidates; " << replay.error << '\n';
    std::array<wchar_t, 2> expect_empty = {};
    if (GetEnvironmentVariableW(L"TWMN_GENERATOR_TEST_EXPECT_EMPTY", expect_empty.data(),
            static_cast<DWORD>(expect_empty.size())) != 0 && expect_empty[0] == L'1')
    {
        if (!replay.candidates.empty() ||
            replay.error.find("ON cross-list views ") == std::string::npos ||
            replay.error.find("ON cross-list views 0,") != std::string::npos)
        {
            std::cerr << "Expected non-previewable chain with recovered cross-list views.\n";
            std::exit(EXIT_FAILURE);
        }
        return;
    }
    if (!replay.error.empty() || replay.candidates.empty())
        std::exit(EXIT_FAILURE);
    std::array<wchar_t, 2> expect_handoff = {};
    if (GetEnvironmentVariableW(L"TWMN_GENERATOR_TEST_EXPECT_HANDOFF", expect_handoff.data(),
            static_cast<DWORD>(expect_handoff.size())) != 0 && expect_handoff[0] == L'1')
    {
        if (replay.candidates.size() != 1 ||
            !replay.candidates[0].label.starts_with("Full-frame handoff ") ||
            replay.candidates[0].program.find("occurrence_selection=live_score\n") == std::string::npos ||
            replay.candidates[0].program.find("capture_a_resource_action=2\n") == std::string::npos ||
            replay.candidates[0].program.find("capture_b_resource_action=5\n") == std::string::npos ||
            replay.candidates[0].program.find("|resource=R1|uav=") == std::string::npos ||
            replay.candidates[0].program.find("|resource=R0") == std::string::npos ||
            replay.candidates[0].program.find("|resource=R1") == std::string::npos)
        {
            std::cerr << "Expected one distinct-resource handoff candidate.\n";
            std::exit(EXIT_FAILURE);
        }
    }
    for (const auto &candidate : replay.candidates)
    {
        std::cout << candidate.label << '\n';
        twinmeleon::d3d12_runtime_preset preset;
        if (!preset.load_content(candidate.program).loaded)
        {
            std::cerr << "Generated candidate failed the product preset parser.\n";
            std::exit(EXIT_FAILURE);
        }
        if (candidate.label.starts_with("Full-frame handoff ") &&
            !preset.scores_live_occurrences())
        {
            std::cerr << "Full-frame handoff did not enable live occurrence scoring.\n";
            std::exit(EXIT_FAILURE);
        }
    }
    std::array<wchar_t, 2> expect_delayed = {};
    if (GetEnvironmentVariableW(L"TWMN_GENERATOR_TEST_EXPECT_DELAYED_OUTPUT",
            expect_delayed.data(), static_cast<DWORD>(expect_delayed.size())) != 0 &&
        expect_delayed[0] == L'1')
    {
        const auto &program = replay.candidates.front().program;
        if (program.find("capture_b=after_cluster,5\n") == std::string::npos ||
            program.find("cluster=4\naction=dispatch|") == std::string::npos ||
            program.find("cluster=5\naction=transition_barrier|") == std::string::npos ||
            program.find("minimum_score=") != std::string::npos)
        {
            std::cerr << "Delayed output must be a separate cluster without a diagnostic score gate.\n";
            std::exit(EXIT_FAILURE);
        }
    }
    std::array<wchar_t, 32768> output = {};
    if (GetEnvironmentVariableW(L"TWMN_GENERATOR_TEST_OUTPUT", output.data(),
            static_cast<DWORD>(output.size())) != 0)
    {
        std::ofstream file(std::filesystem::path(output.data()), std::ios::binary);
        file << replay.candidates[0].program;
        if (!file)
            std::exit(EXIT_FAILURE);
    }
}
