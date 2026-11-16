#pragma once

#include "../compositor/compositor_types.hpp"
#include "../discovery/d3d12_runtime_preset_bundle.hpp"

#include <Windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>

namespace twinmeleon
{
struct native_panel_input
{
    bool focused = false;
    int mouse_x = 0;
    int mouse_y = 0;
    std::array<bool, 5> mouse_buttons_down = {};
    float mouse_wheel = 0.0F;
    std::array<bool, 256> keys_down = {};
    unsigned int last_pressed_key = 0;
    std::array<std::uint16_t, 32> text = {};
    std::uint32_t text_count = 0;
};

struct native_panel_runtime_candidate
{
    const char *candidate_id = nullptr;
    const char *validation_coverage = nullptr;
    std::uint32_t score = 0;
    std::uint32_t observed_score = 0;
};

struct native_panel_values
{
    bool player_writeback_enabled = true;
    bool audience_output_enabled = false;
    bool audience_include_host_ui = false;
    bool hotkeys_enabled = true;
    bool divider_enabled = true;
    display_mode player_mode = display_mode::full_b;
    temporal_jitter_compensation_mode jitter_compensation =
        temporal_jitter_compensation_mode::automatic;
    float wipe_position = 0.5F;
    float wipe_acceleration_seconds = 1.0F;
    float wipe_maximum_speed_percent_per_second = 50.0F;
    unsigned int panel_key = VK_F6;
    unsigned int panel_modifiers = 0;
    unsigned int player_layout_key = '7';
    unsigned int player_layout_modifiers = 0;
    unsigned int wipe_left_key = '9';
    unsigned int wipe_left_modifiers = 0;
    unsigned int wipe_right_key = '0';
    unsigned int wipe_right_modifiers = 0;
    const char *discovery_status = "Idle";
    std::uint32_t discovery_action_count = 0;
    bool discovery_capture_available = true;
    bool discovery_sweep_active = false;
    std::uint32_t discovery_sweep_ordinal = 0;
    std::uint32_t discovery_sweep_repetition = 0;
    std::uint32_t discovery_sweep_repetition_count = 0;
    std::uint32_t discovery_lists_recorded = 0;
    std::uint32_t discovery_lists_submitted = 0;
    std::uint32_t discovery_lists_written = 0;
    const char *troubleshoot_status = "Idle";
    bool troubleshoot_available = false;
    std::array<native_panel_runtime_candidate,
        d3d12_runtime_preset_bundle::maximum_candidates> runtime_candidates = {};
    std::uint32_t runtime_candidate_count = 0;
    std::uint32_t runtime_selected_candidate = UINT32_MAX;
    const char *runtime_candidate_save_status = nullptr;
    bool anchor_preview = false;
    std::uint32_t anchor_action_count = 0;
    std::uint32_t anchor_resource_count = 0;
    std::uint32_t anchor_stable_candidate = UINT32_MAX;
    std::array<std::uint32_t,
        d3d12_runtime_preset_bundle::maximum_candidates> anchor_actions = {};
    int anchor_a_index = 0;
    int anchor_b_index = 0;
    int anchor_resource_index = 0;
    const char *anchor_preview_status = nullptr;
};

struct native_panel_result
{
    bool settings_changed = false;
    bool audience_output_changed = false;
    bool player_composition_changed = false;
    bool capture_effect_off_requested = false;
    bool capture_effect_on_requested = false;
    bool troubleshoot_requested = false;
    bool runtime_candidate_requested = false;
    std::uint32_t runtime_candidate_index = UINT32_MAX;
    bool runtime_candidate_save_requested = false;
    bool anchor_pair_changed = false;
    std::uint32_t anchor_a_index = 0;
    std::uint32_t anchor_b_index = 0;
    std::uint32_t anchor_resource_index = 0;
};

class d3d11_native_panel
{
public:
    ~d3d11_native_panel();

    d3d11_native_panel(const d3d11_native_panel &) = delete;
    d3d11_native_panel &operator=(const d3d11_native_panel &) = delete;
    d3d11_native_panel() = default;

    bool initialize(ID3D11Device *device, ID3D11DeviceContext *context, HWND window);
    native_panel_result render(
        ID3D11Texture2D *back_buffer,
        native_panel_values &values,
        const native_panel_input &input);
    void release_target() noexcept;
    void reset() noexcept;

    bool visible() const noexcept;
    void set_visible(bool visible) noexcept;

private:
    bool ensure_target(ID3D11Texture2D *back_buffer);

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> back_buffer_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target_;
    HWND window_ = nullptr;
    void *imgui_context_ = nullptr;
    bool platform_initialized_ = false;
    bool renderer_initialized_ = false;
    bool visible_ = false;
};
}
