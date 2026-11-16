#include "../src/input/wipe_motion_controller.hpp"
#include "../src/input/keyboard_snapshot.hpp"
#include "../src/input/windows_keyboard.hpp"
#undef near

#include <cmath>
#include <cstdlib>
#include <iostream>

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

bool near(float left, float right)
{
    return std::fabs(left - right) < 0.0001F;
}
} // namespace

void run_present_interval_backend_tests();
void run_continuation_resource_states_tests();
void run_jitter_descriptor_copy_tests();
void run_temporal_alignment_gpu_tests();
void run_pair_dispatch_gpu_tests();
void run_jitter_constant_locator_tests();
void run_jitter_constant_gpu_tests();
void run_d3d12_jitter_constant_gpu_tests();
void run_d3d11_runtime_preset_tests();
void run_d3d12_runtime_preset_tests();
void run_d3d12_runtime_preset_bundle_tests();
void run_d3d12_root_signature_layout_tests();
void run_runtime_candidate_selector_tests();
void run_runtime_cluster_matcher_tests();
void run_session_breadcrumb_tests();
void run_descriptor_index_table_tests();
void run_d3d12_embedded_generator_tests();
void run_resource_chain_candidates_tests();
bool run_recorded_match_replay();
bool run_d3d11_native_slot_diagnostic();

void run_layout_preferences_tests();
void run_panel_control_motion_tests();
void run_plugin_environment_tests();
void run_product_installation_tests();
void run_workspace_runtime_files_tests();
void run_dual_nr_startup_tests();
void run_initializing_capsule_motion_tests();
void run_twab_file_dialog_tests();
void run_mouse_release_reconciler_tests();
void run_panel_cursor_gate_tests();
void run_software_cursor_visibility_tests();
void run_comparison_labels_tests();
void run_comparison_labels_gpu_tests();
void run_layout_animation_tests();
void run_layout_animation_gpu_tests();
void run_user_screenshot_gpu_tests();

int main()
{
    wchar_t screenshot_only[2]{};
    if(GetEnvironmentVariableW(L"TWINMELEON_SCREENSHOT_GPU_ONLY",screenshot_only,2)==1 && screenshot_only[0]==L'1') {
        try {run_user_screenshot_gpu_tests();std::cout<<"Screenshot WARP tests passed\n";return 0;}
        catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
    }
    wchar_t label_gpu_only[2]{};
    if(GetEnvironmentVariableW(L"TWINMELEON_LABEL_GPU_ONLY",label_gpu_only,2)==1 && label_gpu_only[0]==L'1') {
        try {run_comparison_labels_gpu_tests();run_layout_animation_gpu_tests();std::cout<<"Comparison labels and layout animation WARP tests passed\n";return 0;}
        catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
    }
    wchar_t ui_cpu_only[2]{};
    if(GetEnvironmentVariableW(L"TWINMELEON_UI_CPU_ONLY",ui_cpu_only,2)==1 && ui_cpu_only[0]==L'1') {
        try {run_panel_control_motion_tests();run_panel_cursor_gate_tests();run_software_cursor_visibility_tests();run_plugin_environment_tests();run_product_installation_tests();run_dual_nr_startup_tests();run_initializing_capsule_motion_tests();run_workspace_runtime_files_tests();run_twab_file_dialog_tests();run_comparison_labels_tests();run_layout_animation_tests();std::cout<<"Panel CPU-only tests passed\n";return 0;}
        catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
    }
    run_layout_preferences_tests();
    run_panel_control_motion_tests();
    run_plugin_environment_tests();
    run_product_installation_tests();
    run_workspace_runtime_files_tests();
    run_dual_nr_startup_tests();
    run_initializing_capsule_motion_tests();
    run_twab_file_dialog_tests();
    run_comparison_labels_tests();
    run_layout_animation_tests();
    run_mouse_release_reconciler_tests();
    run_panel_cursor_gate_tests();
    run_software_cursor_visibility_tests();
    if (run_d3d11_native_slot_diagnostic()) return 0;
    if (run_recorded_match_replay()) return 0;
    require(twinmeleon::unblocked_key_query() != nullptr, "OS unblocked keyboard query unavailable.");
    require(!twinmeleon::sample_keyboard(false)['9'], "Unfocused keyboard sampling was not empty.");
    twinmeleon::keyboard_selection selection;
    selection.include('9');selection.include('9');selection.include(VK_MENU);
    selection.include(0);selection.include(256);
    unsigned queried=0;
    const auto selected=twinmeleon::sample_selected_keyboard(true,selection,[&](unsigned key) {
        require(key=='9' || key==VK_MENU,"An unrequested key reached the OS query.");
        ++queried;return true;
    });
    require(queried==2 && selected['9'] && selected[VK_MENU] && !selected['0'],"Selected keyboard query lost or duplicated a binding.");
    twinmeleon::keyboard_snapshot selected_snapshot;
    selected_snapshot.update(selected,true);
    require(selected_snapshot.pressed('9',4) && !selected_snapshot.pressed('9'),"Selected keys lost exact modifier matching.");
    queried=0;
    const auto unfocused=twinmeleon::sample_selected_keyboard(false,selection,[&](unsigned){++queried;return true;});
    require(queried==0 && !unfocused['9'],"Unfocused selection queried or retained input.");
    selection.include_all();
    twinmeleon::sample_selected_keyboard(true,selection,[&](unsigned){++queried;return false;});
    require(queried==256,"Binding capture no longer queried every key.");
    twinmeleon::keyboard_snapshot keyboard;
    std::array<bool, 256> keys = {};
    keys['9'] = true;
    keyboard.update(keys, true);
    require(keyboard.pressed('9'), "Initial key edge missing.");
    keyboard.update(keys, true);
    require(!keyboard.pressed('9'), "Held key repeated its edge.");
    keys[0x11] = true;
    keyboard.update(keys, true);
    require(keyboard.pressed('9', 1), "Modifier chord edge missing.");
    keyboard.update(keys, false);
    require(!keyboard.down('9') && !keyboard.down('9', 1), "Focus loss retained input.");
    keys = {};
    keys['0'] = true;
    keyboard.update(keys, true);
    require(keyboard.pressed('0') && !keyboard.down('9'), "Direction reversal retained stale input.");
    keys = {};
    keyboard.update(keys, true);
    require(!keyboard.down('0') && !keyboard.pressed('0'), "Release retained input.");
    require(!keyboard.down(256) && !keyboard.pressed(256), "Invalid key accepted.");
    // Real bug: bare 9 used subset matching and hijacked Alt+9 crop movement.
    keys = {};keys[0x12]=true;keyboard.update(keys,true);
    keys['9']=true;keyboard.update(keys,true);
    require(keyboard.down('9',4) && keyboard.pressed('9',4),"Alt+9 crop binding was not recognized.");
    require(!keyboard.down('9') && !keyboard.pressed('9'),"Alt+9 activated bare 9 and changed the layout.");
    keyboard.update(keys,true);
    require(keyboard.down('9',4) && !keyboard.pressed('9',4) && !keyboard.down('9'),"Held Alt+9 repeated or leaked into bare movement.");
    keys[0x11]=true;keyboard.update(keys,true);
    require(!keyboard.down('9',4) && !keyboard.pressed('9',4),"Ctrl+Alt+9 activated an Alt-only binding.");
    keys={};keyboard.update(keys,true);
    keys['9']=true;keyboard.update(keys,true);
    require(keyboard.down('9') && keyboard.pressed('9') && !keyboard.down('9',4),"Bare 9 stopped working after the modified chord was released.");
    for(unsigned held=0;held<8;++held) {
        keys={};keyboard.update(keys,true);
        keys['0']=true;keys[0x11]=(held&1)!=0;keys[0x10]=(held&2)!=0;keys[0x12]=(held&4)!=0;keyboard.update(keys,true);
        for(unsigned required=0;required<8;++required)
            require(keyboard.down('0',required)==(held==required) && keyboard.pressed('0',required)==(held==required),"Hotkey modifiers matched a subset rather than the exact chord.");
    }
    run_d3d12_root_signature_layout_tests();
    run_session_breadcrumb_tests();
    run_descriptor_index_table_tests();
    twinmeleon::wipe_motion_controller controller;
    controller.set_position(-1.0F);
    require(near(controller.position(), 0.0F), "Wipe position did not include the 0% endpoint.");
    controller.set_position(2.0F);
    require(near(controller.position(), 1.0F), "Wipe position did not include the 100% endpoint.");
    controller.set_position(0.5F);
    controller.set_maximum_speed_percent_per_second(100.0F);
    controller.set_acceleration_seconds(1.0F);

    twinmeleon::wipe_input_frame input;
    input.left_down = true;
    input.left_pressed = true;
    input.left_key_down = true;
    input.delta_seconds = 0.1F;
    controller.update(input);
    require(near(controller.position(), 0.495F), "Initial left movement did not use the acceleration ramp.");

    input.left_pressed = false;
    controller.update(input);
    require(near(controller.position(), 0.48F), "Held movement did not accelerate continuously.");

    input = {};
    input.delta_seconds = 0.1F;
    controller.update(input);
    require(near(controller.position(), 0.48F), "Releasing the direction key did not stop immediately.");

    twinmeleon::wipe_motion_controller low_fps_controller;
    low_fps_controller.set_position(0.0F);
    low_fps_controller.set_maximum_speed_percent_per_second(50.0F);
    low_fps_controller.set_acceleration_seconds(1.0F);
    input = {};
    input.right_down = true;
    input.right_pressed = true;
    input.right_key_down = true;
    input.delta_seconds = 1.0F;
    low_fps_controller.update(input);
    require(near(low_fps_controller.position(), 0.25F),
        "A one-second low-FPS update lost elapsed wipe motion.");

    twinmeleon::wipe_motion_controller high_fps_controller;
    high_fps_controller.set_position(0.0F);
    high_fps_controller.set_maximum_speed_percent_per_second(50.0F);
    high_fps_controller.set_acceleration_seconds(1.0F);
    input.delta_seconds = 0.1F;
    for (int step = 0; step < 10; ++step)
    {
        input.right_pressed = step == 0;
        high_fps_controller.update(input);
    }
    require(near(high_fps_controller.position(), low_fps_controller.position()),
        "Wipe distance changed with frame rate under the same elapsed time.");

    controller.set_position(0.2F);
    controller.set_maximum_speed_percent_per_second(50.0F);
    input = {};
    input.left_down = true;
    input.left_pressed = true;
    input.left_key_down = true;
    controller.update(input);

    input = {};
    input.left_down = true;
    input.right_down = true;
    input.right_pressed = true;
    input.left_key_down = true;
    input.right_key_down = true;
    input.delta_seconds = 0.1F;
    const twinmeleon::wipe_motion_result chord_result = controller.update(input);
    require(chord_result.center_triggered, "The two-direction chord did not trigger center return.");
    require(near(controller.position(), 0.25F), "Center return did not use uniform maximum speed.");

    input.right_down = false;
    input.right_pressed = false;
    input.right_key_down = false;
    controller.update(input);
    require(near(controller.position(), 0.3F), "Center return stopped while the chord was latched.");

    input = {};
    input.delta_seconds = 0.1F;
    controller.update(input);
    require(near(controller.position(), 0.35F), "Center return did not continue after both keys were released.");

    input.right_down = true;
    input.right_pressed = true;
    input.right_key_down = true;
    controller.update(input);
    require(controller.position() > 0.35F, "A new key press after release did not interrupt center return.");

    controller.set_position(0.2F);
    input = {};
    input.left_down = true;
    input.right_down = true;
    input.left_key_down = true;
    input.right_key_down = true;
    input.delta_seconds = 0.1F;
    const twinmeleon::wipe_motion_result held_chord_result = controller.update(input);
    require(!held_chord_result.center_triggered && near(controller.position(), 0.2F),
        "Two held keys without a new key-down incorrectly triggered center return.");

    twinmeleon::wipe_motion_controller reversal_controller;
    reversal_controller.set_maximum_speed_percent_per_second(100.0F);
    reversal_controller.set_acceleration_seconds(0.0F);
    input = {};
    input.left_down = true;
    input.left_pressed = true;
    input.left_key_down = true;
    reversal_controller.update(input);
    input.left_pressed = false;
    input.delta_seconds = 0.25F;
    reversal_controller.update(input);
    const float position_before_reversal = reversal_controller.position();
    input.right_down = true;
    input.right_pressed = true;
    input.right_key_down = true;
    input.delta_seconds = 0.01F;
    const twinmeleon::wipe_motion_result reversal_result = reversal_controller.update(input);
    require(!reversal_result.center_triggered, "Direction presses more than 200 ms apart incorrectly triggered center return.");
    require(reversal_controller.position() > position_before_reversal,
        "A late opposite-direction press did not take over continuous movement.");

    run_present_interval_backend_tests();
    run_continuation_resource_states_tests();
    run_jitter_descriptor_copy_tests();
    run_temporal_alignment_gpu_tests();
    run_pair_dispatch_gpu_tests();
    run_jitter_constant_locator_tests();
    run_jitter_constant_gpu_tests();
    run_d3d12_jitter_constant_gpu_tests();
    run_d3d11_runtime_preset_tests();
    run_d3d12_runtime_preset_tests();
    run_d3d12_runtime_preset_bundle_tests();
    run_runtime_candidate_selector_tests();
    run_runtime_cluster_matcher_tests();
    run_d3d12_embedded_generator_tests();
    run_resource_chain_candidates_tests();

    std::cout << "Twinmeleon unit tests passed\n";
    return EXIT_SUCCESS;
}
