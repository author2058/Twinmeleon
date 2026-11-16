#include <Windows.h>
#include <commdlg.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <reshade.hpp>
#include <wrl/client.h>
#include "addon_modules.hpp"
#include "audience_controls.hpp"
#include "../../control/plugin_commands.hpp"
#include "../../control/windows_mailbox.hpp"
#include "../../control/layout_patch.hpp"
#include "../../compositor/audience_fallback.hpp"

#include "reshade_capture_selector.hpp"
#include "shader_probe.hpp"
#include "generic_d3d11_capture.hpp"
#include "generic_d3d12_capture.hpp"
#include "../../discovery/d3d12_downstream_replay.hpp"
#include "d3d12_jitter_observer.hpp"
#include "game_post_effects_session.hpp"
#include "runtime_occurrence_controls.hpp"
#include "d3d12_reshade_bridge.hpp"
#include "present_interval_backend.hpp"
#include "../../compositor/d3d11_capture_compositor.hpp"
#include "../../compositor/d3d11_display_compositor.hpp"
#include "../../compositor/d3d11_overlay_renderer.hpp"
#include "../../compositor/d3d11_pair_renderer.hpp"
#include "../../compositor/graphics_surface_helpers.hpp"
#include "../../core/frame_pair.hpp"
#include "../../diagnostics/d3d11_performance_monitor.hpp"
#include "../../discovery/d3d11_shader_identity.hpp"
#include "../../diagnostics/session_breadcrumb.hpp"
#include "../../diagnostics/runtime_cost_probe.hpp"
#include "../../input/wipe_motion_controller.hpp"
#include "wipe_input_probe.hpp"
#include "../../input/keyboard_snapshot.hpp"
#include "../../input/windows_keyboard.hpp"
#include "../../input/windows_mouse_release.hpp"
#include "../../input/windows_panel_cursor.hpp"
#include "../../input/software_cursor_visibility.hpp"
#include "../../ui/temporal_alignment_controls.hpp"
#include "../../ui/dual_nr_ui_bridge.hpp"
#include "../../ui/initializing_capsule.hpp"
#include "../../ui/reshade_panel_key.hpp"
#include "../../ui/default_settings_dialog.hpp"
#include "../../ui/async_file_dialog.hpp"
#include "../../capture/user_screenshot.hpp"
#include "../../capture/audience_screenshot.hpp"
#include "../../ui/comparison_label_settings.hpp"
#include "../../ui/comparison_label_renderer.hpp"
#include "../../ui/panel_draw_snapshot.hpp"
#include "../../outputs/spout/d3d11_spout_sender.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <future>
#include <fstream>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace
{
using Microsoft::WRL::ComPtr;
using reshade::api::effect_runtime;

static_assert(IMGUI_VERSION_NUM == 19250, "ReShade overlay capture is pinned to the ImGui 1.92.5 data layout shipped with ReShade 6.8.0.");

enum class hotkey_binding_target : unsigned int
{
    none = 0,
    panel,
    input_passthrough,
    display_mode,
    capture_layout,
    wipe_left,
    wipe_right,
};

enum class capture_timing_mode : unsigned int
{
    reshade_interval = 0,
    generic_d3d12 = 1,
    generic_d3d11 = 2,
};

enum class configured_timing_mode : unsigned int
{
    reshade_interval = 0,
    generic_effect_boundary = 1,
};

struct hotkey_modifiers
{
    bool control = false;
    bool shift = false;
    bool alt = false;
};

struct performance_accumulator
{
    std::uint32_t sample_count = 0;
    double copy_a_ms = 0.0;
    double copy_b_ms = 0.0;
    double capture_compositor_ms = 0.0;
    double display_compositor_ms = 0.0;
    double overlay_compositor_ms = 0.0;
    double spout_ms = 0.0;
    double added_gpu_work_ms = 0.0;
    std::uint64_t latest_local_vram_usage_bytes = 0;
    std::int64_t latest_local_vram_change_since_runtime_init_bytes = 0;
};

struct runtime_state
{
    ~runtime_state()
    {
        if (external_reload_d3d11_event != nullptr)
            CloseHandle(external_reload_d3d11_event);
        if (external_reload_d3d12_event != nullptr)
            CloseHandle(external_reload_d3d12_event);
        if (external_show_panel_event != nullptr)
            CloseHandle(external_show_panel_event);
        if (external_hide_panel_event != nullptr)
            CloseHandle(external_hide_panel_event);
        for (HANDLE event : external_capture_events)
            if (event != nullptr) CloseHandle(event);
    }

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D12Device> native_device12;
    twinmeleon::d3d12_reshade_bridge d3d12_bridge;
    bool d3d12_runtime = false;
    std::uint64_t interval_back_buffer12 = 0;
    twinmeleon::session_diagnostics diagnostics;
    bool diagnostics_warning_reported = false;
    ComPtr<ID3D11Texture2D> texture_a;
    ComPtr<ID3D12Resource> texture_a12;
    ComPtr<ID3D11Texture2D> texture_b;
    ComPtr<ID3D11ShaderResourceView> view_a;
    ComPtr<ID3D11ShaderResourceView> view_b;
    ComPtr<ID3D11Texture2D> frame_source;
    ComPtr<ID3D11RenderTargetView> frame_target;
    ComPtr<ID3D11Texture2D> generic_audience_texture;
    ComPtr<ID3D11RenderTargetView> generic_audience_target;
    ComPtr<ID3D11ShaderResourceView> generic_audience_view;
    D3D11_TEXTURE2D_DESC generic_audience_desc = {};
    twinmeleon::d3d11_pair_renderer pair_renderer;
    twinmeleon::d3d11_display_compositor display_compositor;
    twinmeleon::d3d11_capture_compositor capture_compositor;
    twinmeleon::d3d11_overlay_renderer overlay_renderer;
    twinmeleon::d3d11_performance_monitor performance_monitor;
    twinmeleon::d3d11_spout_sender spout_sender;
    twinmeleon::reshade_capture_selector capture_selector;
    twinmeleon::present_interval_backend present_interval;
    twinmeleon::generic_d3d11_capture generic_d3d11;
    twinmeleon::generic_d3d12_capture generic_capture;
    twinmeleon::temporal_jitter_compensation_mode jitter_compensation =
        twinmeleon::temporal_jitter_compensation_mode::automatic;
    bool jitter_compensation_enabled=false;
    twinmeleon::wipe_motion_controller wipe_motion;
    twinmeleon::wipe_input_probe wipe_probe;
    twinmeleon::keyboard_snapshot keyboard;
    performance_accumulator performance;
    twinmeleon::frame_pair pair;
    D3D11_TEXTURE2D_DESC source_desc = {};
    std::uint64_t next_frame_id = 1;
    unsigned int execute_events_since_present = 0;
    bool pre_present_ready = false;
    reshade::api::command_list *pending_early_a_list = nullptr;
    std::uint64_t pending_early_a_buffer = 0;
    std::uint64_t ready_early_a_buffer = 0;
    unsigned int early_a_miss_count = 0;
    bool capture_in_progress = false;
    bool captured_a = false;
    bool captured_b = false;
    bool frame_invalid = false;
    bool capture_ready_for_publish = false;
    bool twinmeleon_enabled = true;
    bool audience_output_enabled = false;
    bool audience_game_post_effects = false;
    std::uint64_t dual_audience_generation = 0, dual_audience_frame = 0;
    std::uint32_t dual_audience_available_mask = 0xffffffff;
    std::uint32_t dual_audience_a_stage = 0xffffffff, dual_audience_b_stage = 0xffffffff;
    bool audience_include_reshade_ui = false;
    bool capture_output_enabled = true;
    bool overlay_renderer_available = true;
    bool display_output_enabled = true;
    bool hotkeys_enabled = true;
    bool spout_enabled = false;
    bool spout_announced = false;
    bool generic_d3d11_context_failure_reported = false;
    bool performance_enabled = false;
    bool initialized = false;
    configured_timing_mode configured_timing = configured_timing_mode::reshade_interval;
    capture_timing_mode active_timing = capture_timing_mode::reshade_interval;
    bool generic_started = false;
    bool generic_start_failed = false;
    std::string generic_last_failure;
    std::string last_constant_jitter_status;
    std::wstring generic_preset_path;
    std::wstring generic_d3d11_preset_path;
    std::wstring generic_active_preset_path;
    bool generic_generation_pending = false;
    bool generic_generation_d3d11 = false;
    bool generic_generation_d3d12 = false;
    std::string generic_generation_status;
    HANDLE external_reload_d3d11_event = nullptr;
    HANDLE external_reload_d3d12_event = nullptr;
    HANDLE external_show_panel_event = nullptr;
    HANDLE external_hide_panel_event = nullptr;
    std::array<HANDLE, 2> external_capture_events = {};
    twinmeleon::audience_controls audience_controls;
    std::uint64_t external_capture_sweep = 0;
    twinmeleon::ui::async_file_dialog twab_dialog;
    twinmeleon::user_screenshot user_screenshot;
    reshade::api::color_space screenshot_color_space{};
    bool twab_dialog_saving=false,twab_dialog_warning=false;
    capture_timing_mode twab_save_api=capture_timing_mode::generic_d3d12;
    std::size_t twab_save_preview=SIZE_MAX;
    std::string twab_dialog_status;
    float source_panel_scroll=-1;
    std::uint64_t generic_present_events = 0;
    unsigned pair_renderer_vtable_report = 0;
    bool overlay_callback_warning_announced = false;
    bool overlay_texture_warning_announced = false;
    bool independent_panel_visible = false;
    twinmeleon::mouse_release_reconciler panel_mouse_releases;
    twinmeleon::ui::panel_state unified_ui;
    twinmeleon::ui::default_settings_dialog default_settings;
    twinmeleon::ui::panel_assets unified_assets;
    twinmeleon::ui::panel_draw_snapshot unified_panel_draw;
    twinmeleon::ui::initializing_capsule startup_capsule;
    twinmeleon::ui::comparison_label_renderer label_renderer;
    bool label_draw_failure_reported = false;
    twinmeleon::display_mode completed_label_mode=twinmeleon::display_mode::full_b;
    float completed_label_wipe=0.5F;
    twinmeleon::layout_animation_frame completed_label_animation;
    enum class comparison_source : unsigned { reshade_effects, game_pipeline, plugins };
    comparison_source source = comparison_source::reshade_effects;
    bool source_switch_pending=false,source_pair_ready=false;
    unsigned source_host_count=0;
    std::string source_failure;
    bool plugin_mode=false,unified_enabled=true,unified_text_input=false,unified_cursor_owned=false,reshade_overlay_visible=false,unified_panel_observed=false;
    twinmeleon::panel_cursor_ownership panel_cursor;
    twinmeleon::software_cursor_control software_cursor;
    ImGuiContext *overlay_context = nullptr;
    std::string frame_error;
    std::string last_selector_status;
    std::string last_frame_error;
    std::string active_a_label;
    std::string active_b_label;
    unsigned int display_mode_key = '7';
    unsigned int panel_key = VK_F7;
    unsigned int input_passthrough_key = unified_ui.passthrough_key.key;
    unsigned int capture_layout_key = '8';
    unsigned int wipe_left_key = '9';
    unsigned int wipe_right_key = '0';
    hotkey_modifiers display_mode_modifiers;
    hotkey_modifiers panel_modifiers;
    hotkey_modifiers input_passthrough_modifiers{
        (unified_ui.passthrough_key.modifiers&1)!=0,
        (unified_ui.passthrough_key.modifiers&4)!=0,
        (unified_ui.passthrough_key.modifiers&2)!=0};
    hotkey_modifiers capture_layout_modifiers;
    hotkey_modifiers wipe_left_modifiers;
    hotkey_modifiers wipe_right_modifiers;
    hotkey_binding_target hotkey_binding_capture = hotkey_binding_target::none;
    bool suppress_hotkeys_until_release = false;
    std::chrono::steady_clock::time_point last_hotkey_update = {};
    float hotkey_frame_seconds = 0;
    bool hotkey_clock_initialized = false;
    bool wipe_position_dirty = false;
    bool ui_slider_dirty = false;
};

// ReShade execution events may synchronously fire for our own GPU commands
// while a Present/runtime callback owns this lock. Detect that re-entry
// without silently confusing Twinmeleon's copies with game work.
class tracked_states_mutex
{
public:
    void lock()
    {
        mutex_.lock();
        owner_.store(GetCurrentThreadId(), std::memory_order_release);
    }

    bool try_lock()
    {
        if (!mutex_.try_lock())
            return false;
        owner_.store(GetCurrentThreadId(), std::memory_order_release);
        return true;
    }

    void unlock()
    {
        owner_.store(0, std::memory_order_release);
        mutex_.unlock();
    }

    [[nodiscard]] bool owned_by_current_thread() const noexcept
    {
        return owner_.load(std::memory_order_acquire) == GetCurrentThreadId();
    }

private:
    std::mutex mutex_;
    std::atomic<DWORD> owner_ = 0;
};

tracked_states_mutex states_mutex;
std::unordered_map<effect_runtime *, std::unique_ptr<runtime_state>> states;
std::vector<std::unique_ptr<runtime_state>> retained_gpu_states;
HMODULE addon_module = nullptr;
std::atomic<std::uint64_t> d3d11_sdk_descriptor_events = 0;
std::atomic<std::uint64_t> d3d11_sdk_dispatch_events = 0;
std::atomic<std::uint64_t> d3d11_sdk_om_events = 0;
std::atomic<std::uint64_t> d3d11_sdk_om_eight_events = 0;
std::atomic<std::uint64_t> d3d11_sdk_om_eight_null_events = 0;
std::atomic<std::uintptr_t> d3d11_sdk_command_context = 0;
std::atomic<std::uint64_t> d3d11_sdk_execution_events_dropped = 0;
std::atomic<bool> d3d11_execution_capture_active = false;
std::atomic<bool> interval_capture_active = false;

// Command callbacks are global, but only the native ReShade comparison uses
// these backbuffer boundaries. Plugin hosts and pipeline capture own theirs.
void refresh_interval_capture_active_locked()
{
    bool active = false;
    for (const auto &entry : states)
        active |= entry.second->twinmeleon_enabled && !entry.second->plugin_mode &&
            entry.second->active_timing == capture_timing_mode::reshade_interval;
    interval_capture_active.store(active, std::memory_order_release);
}

void refresh_d3d11_execution_capture_active_locked()
{
    bool active = false;
    for (const auto &entry : states)
        if (entry.second->configured_timing == configured_timing_mode::generic_effect_boundary &&
            entry.second->generic_d3d11.started() &&
            entry.second->generic_d3d11.event_probe().status().state ==
                twinmeleon::d3d11_probe_state::recording)
        {
            active = true;
            break;
        }
    d3d11_execution_capture_active.store(active, std::memory_order_release);
}

std::wstring addon_directory()
{
    wchar_t path[MAX_PATH] = {};
    const DWORD size = GetModuleFileNameW(addon_module, path, MAX_PATH);
    if (size == 0 || size >= MAX_PATH)
        return {};
    std::wstring result(path, size);
    const std::size_t separator = result.find_last_of(L"\\/");
    return separator == std::wstring::npos ? std::wstring() : result.substr(0, separator + 1);
}


void complete_capture_at_overlay(effect_runtime *runtime,
    ID3D11DeviceContext *borrowed_context = nullptr, ID3D11Texture2D *borrowed_source = nullptr);
void publish_capture(effect_runtime *runtime);

void log(reshade::log::level level, const std::string &message)
{
    const auto severity=level==reshade::log::level::error?twinmeleon::logging::Level::error:
        level==reshade::log::level::warning?twinmeleon::logging::Level::warn:
        level==reshade::log::level::debug?twinmeleon::logging::Level::debug:twinmeleon::logging::Level::info;
    if(twinmeleon::logging::Configured())twinmeleon::logging::Write(severity,message);
    // ReShade exposes startup errors to the user even if Twmn cannot open a log.
    if(!twinmeleon::logging::Configured() || severity>=twinmeleon::logging::Level::warn)
        reshade::log::message(level, ("[Twinmeleon] " + message).c_str());
}

void report_pair_renderer_dispatch(runtime_state& state)
{
    if(state.pair_renderer.context_vtable_check_count()==0)return;
    const unsigned report=state.pair_renderer.context_vtable_preserved()?1u:2u;
    if(report<=state.pair_renderer_vtable_report)return;
    state.pair_renderer_vtable_report=report;
    log(report==1?reshade::log::level::info:reshade::log::level::warning,
        report==1?"D3D11 PairRenderer observed unchanged immediate-context dispatch."
            :"D3D11 immediate-context dispatch changed during command submission; rendering remains enabled and no dispatch entries were restored.");
}

void report_native_slots(runtime_state &state, const char *phase)
{
    const auto report = state.generic_d3d11.native_diagnostic_report(phase);
    if (!report.empty()) log(reshade::log::level::info, report);
}

void report_diagnostic(runtime_state &state, bool recorded)
{
    if (!recorded && !state.diagnostics_warning_reported)
    {
        state.diagnostics_warning_reported = true;
        log(reshade::log::level::warning, "Twinmeleon.Sessions.log could not persist a diagnostic event.");
    }
}

bool hotkey_down(const twinmeleon::keyboard_snapshot *runtime, unsigned int key, const hotkey_modifiers &modifiers)
{
    return runtime->down(key, (modifiers.control ? 1U : 0U) |
        (modifiers.shift ? 2U : 0U) | (modifiers.alt ? 4U : 0U));
}

bool hotkey_pressed(const twinmeleon::keyboard_snapshot *runtime, unsigned int key, const hotkey_modifiers &modifiers)
{
    return runtime->pressed(key, (modifiers.control ? 1U : 0U) |
        (modifiers.shift ? 2U : 0U) | (modifiers.alt ? 4U : 0U));
}

bool is_modifier_key(unsigned int key) noexcept
{
    return key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT ||
        key == VK_CONTROL || key == VK_LCONTROL || key == VK_RCONTROL ||
        key == VK_MENU || key == VK_LMENU || key == VK_RMENU;
}

bool is_bindable_key(unsigned int key) noexcept
{
    return key >= VK_BACK && key <= VK_OEM_CLEAR && key != VK_ESCAPE &&
        !is_modifier_key(key) && !(key >= VK_LBUTTON && key <= VK_XBUTTON2);
}

std::string virtual_key_name(unsigned int key)
{
    if ((key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z'))
        return std::string(1, static_cast<char>(key));
    if (key >= VK_F1 && key <= VK_F24)
        return "F" + std::to_string(key - VK_F1 + 1);

    const UINT scan_code = MapVirtualKeyW(key, MAPVK_VK_TO_VSC);
    LONG key_data = static_cast<LONG>(scan_code << 16U);
    switch (key)
    {
    case VK_INSERT:
    case VK_DELETE:
    case VK_HOME:
    case VK_END:
    case VK_PRIOR:
    case VK_NEXT:
    case VK_LEFT:
    case VK_RIGHT:
    case VK_UP:
    case VK_DOWN:
    case VK_DIVIDE:
    case VK_NUMLOCK:
        key_data |= 1L << 24;
        break;
    default:
        break;
    }

    char name[64] = {};
    if (scan_code != 0 && GetKeyNameTextA(key_data, name, static_cast<int>(sizeof(name))) > 0)
        return name;
    return "VK " + std::to_string(key);
}

bool action_keys_released(const twinmeleon::keyboard_snapshot *runtime, const runtime_state &state)
{
    return !runtime->is_key_down(state.panel_key) &&
        !runtime->is_key_down(state.input_passthrough_key) &&
        !runtime->is_key_down(state.display_mode_key) &&
        !runtime->is_key_down(state.capture_layout_key) &&
        !runtime->is_key_down(state.wipe_left_key) &&
        !runtime->is_key_down(state.wipe_right_key);
}

bool poll_hotkey_binding(const twinmeleon::keyboard_snapshot *runtime, runtime_state &state)
{
    if (state.hotkey_binding_capture == hotkey_binding_target::none)
        return false;

    if (runtime->is_key_pressed(VK_ESCAPE))
    {
        state.hotkey_binding_capture = hotkey_binding_target::none;
        state.suppress_hotkeys_until_release = true;
        return false;
    }

    for (unsigned int candidate = 1; candidate <= 0xFE; ++candidate)
    {
        if (!is_bindable_key(candidate) || !runtime->is_key_pressed(candidate))
            continue;

        switch (state.hotkey_binding_capture)
        {
        case hotkey_binding_target::panel:
            state.panel_key = candidate;
            break;
        case hotkey_binding_target::input_passthrough:
            state.input_passthrough_key = candidate;
            break;
        case hotkey_binding_target::display_mode:
            state.display_mode_key = candidate;
            break;
        case hotkey_binding_target::capture_layout:
            state.capture_layout_key = candidate;
            break;
        case hotkey_binding_target::wipe_left:
            state.wipe_left_key = candidate;
            break;
        case hotkey_binding_target::wipe_right:
            state.wipe_right_key = candidate;
            break;
        case hotkey_binding_target::none:
            return false;
        }

        state.hotkey_binding_capture = hotkey_binding_target::none;
        state.suppress_hotkeys_until_release = true;
        return true;
    }
    return false;
}

float hotkey_delta_seconds(runtime_state &state)
{
    const auto now = std::chrono::steady_clock::now();
    if (!state.hotkey_clock_initialized)
    {
        state.last_hotkey_update = now;
        state.hotkey_clock_initialized = true;
        return 0.0F;
    }

    const float delta = std::chrono::duration<float>(now - state.last_hotkey_update).count();
    state.last_hotkey_update = now;
    return delta;
}

constexpr const char *settings_section = "Twinmeleon";

unsigned int modifier_mask(const hotkey_modifiers &modifiers)
{
    return (modifiers.control ? 1U : 0U) |
        (modifiers.shift ? 2U : 0U) |
        (modifiers.alt ? 4U : 0U);
}

hotkey_modifiers modifiers_from_mask(unsigned int mask)
{
    return { (mask & 1U) != 0, (mask & 2U) != 0, (mask & 4U) != 0 };
}

bool get_config_string(const char *key, std::string &value)
{
    std::size_t size = 0;
    if (!reshade::get_config_value(nullptr, settings_section, key, nullptr, &size) || size == 0)
        return false;

    std::vector<char> buffer(size, '\0');
    if (!reshade::get_config_value(nullptr, settings_section, key, buffer.data(), &size))
        return false;
    value.assign(buffer.data());
    return true;
}

std::wstring utf8_path_to_wide(const std::string &value)
{
    if (value.empty())
        return {};
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
        value.c_str(), -1, nullptr, 0);
    if (size <= 1)
        return {};
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
            value.c_str(), -1, result.data(), size) != size)
        return {};
    result.pop_back();
    return result;
}

std::string wide_path_to_utf8(const std::wstring &value)
{
    if (value.empty())
        return {};
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        value.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1)
        return {};
    std::string result(static_cast<std::size_t>(size), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            value.c_str(), -1, result.data(), size, nullptr, nullptr) != size)
        return {};
    result.pop_back();
    return result;
}

capture_timing_mode preset_api(const std::wstring &path)
{
    // TWAB is UTF-8 without a BOM. Its header and api field are ASCII tokens;
    // inspect those bytes only, before asking either API-specific loader to parse it.
    std::ifstream input{std::filesystem::path(path), std::ios::binary};
    std::string header;
    std::string schema;
    std::string api;
    if (!input || !std::getline(input, header) || !std::getline(input, schema) ||
        !std::getline(input, api))
        return capture_timing_mode::reshade_interval;
    if (!header.empty() && header.back() == '\r') header.pop_back();
    if (!api.empty() && api.back() == '\r') api.pop_back();
    if (header.rfind("TWINMELEON_D3D11_AB_PRESET", 0) == 0 && api == "api=d3d11")
        return capture_timing_mode::generic_d3d11;
    if (header.rfind("TWINMELEON_D3D12_AB_PRESET", 0) == 0 && api == "api=d3d12")
        return capture_timing_mode::generic_d3d12;
    return capture_timing_mode::reshade_interval;
}

void save_settings(const runtime_state &state)
{
    reshade::set_config_value(nullptr, settings_section, "ComparisonSource", static_cast<unsigned>(state.source));
    reshade::set_config_value(nullptr, settings_section, "ComparisonEnabled", state.unified_enabled);
    reshade::set_config_value(nullptr, settings_section, "Version", 7U);
    reshade::set_config_value(nullptr, settings_section, "TimingMode", static_cast<unsigned int>(state.configured_timing));
    reshade::set_config_value(nullptr, settings_section, "GenericActivePresetPath",
        wide_path_to_utf8(state.generic_active_preset_path).c_str());
    reshade::set_config_value(nullptr, settings_section, "GenericPresetPath",
        wide_path_to_utf8(state.generic_preset_path).c_str());
    reshade::set_config_value(nullptr, settings_section, "GenericD3D11PresetPath",
        wide_path_to_utf8(state.generic_d3d11_preset_path).c_str());
    reshade::set_config_value(nullptr, settings_section, "TwinmeleonEnabled", state.twinmeleon_enabled);
    reshade::set_config_value(nullptr, settings_section, "AudienceOutputEnabled", state.audience_output_enabled);
    reshade::set_config_value(nullptr, settings_section, "AudienceGamePostEffects", state.audience_game_post_effects);
    reshade::set_config_value(nullptr, settings_section, "AudienceIncludeReShadeUi", state.audience_include_reshade_ui);
    reshade::set_config_value(nullptr, settings_section, "CaptureAKind", static_cast<unsigned int>(state.capture_selector.point_a().kind));
    reshade::set_config_value(nullptr, settings_section, "CaptureAEffect", state.capture_selector.point_a().effect_name.c_str());
    reshade::set_config_value(nullptr, settings_section, "CaptureATechnique", state.capture_selector.point_a().technique_name.c_str());
    reshade::set_config_value(nullptr, settings_section, "CaptureBKind", static_cast<unsigned int>(state.capture_selector.point_b().kind));
    reshade::set_config_value(nullptr, settings_section, "CaptureBEffect", state.capture_selector.point_b().effect_name.c_str());
    reshade::set_config_value(nullptr, settings_section, "CaptureBTechnique", state.capture_selector.point_b().technique_name.c_str());
    reshade::set_config_value(nullptr, settings_section, "DisplayMode", static_cast<unsigned int>(state.display_compositor.mode()));
    reshade::set_config_value(nullptr, settings_section, "TemporalJitterAlignmentMode",
        static_cast<unsigned int>(state.jitter_compensation));
    reshade::set_config_value(nullptr, settings_section, "TemporalJitterCompensationEnabled", state.jitter_compensation_enabled);
    // Capture layout is session state. Starting every game in Follow Display Layout
    // prevents splash screens, menus and delayed upscaler startup from implicitly
    // arming an independent audience capture before the creator chooses a scene.
    reshade::set_config_value(nullptr, settings_section, "CaptureLayout",
        static_cast<unsigned int>(twinmeleon::capture_layout::follow_player));
    reshade::set_config_value(nullptr, settings_section, "WipePosition", state.wipe_motion.position());
}

void save_input_passthrough(runtime_state &state)
{
    state.unified_ui.config(true);
    save_settings(state);
}

void sync_unified_input_settings(runtime_state& state) {
    const auto modifiers=[](const twinmeleon::ui::key_binding& key){return modifiers_from_mask((key.modifiers&1)|((key.modifiers&2)<<1)|((key.modifiers&4)>>1));};
    const auto& ui=state.unified_ui;
    state.panel_key=ui.panel_key.key;state.panel_modifiers=modifiers(ui.panel_key);
    state.wipe_left_key=ui.wipe_left.key;state.wipe_right_key=ui.wipe_right.key;
    state.wipe_left_modifiers=modifiers(ui.wipe_left);state.wipe_right_modifiers=modifiers(ui.wipe_right);
    state.input_passthrough_key=ui.passthrough_key.key;state.input_passthrough_modifiers=modifiers(ui.passthrough_key);
    state.hotkeys_enabled=ui.hotkeys;
    state.display_mode_key=ui.compare.cycle_key.key;state.display_mode_modifiers=modifiers(ui.compare.cycle_key);
    state.capture_layout_key=ui.output.cycle_key.key;state.capture_layout_modifiers=modifiers(ui.output.cycle_key);
    state.wipe_motion.set_acceleration_seconds(ui.acceleration);
    state.wipe_motion.set_maximum_speed_percent_per_second(ui.speed);
}

void load_settings(runtime_state &state)
{
    unsigned int value = 0;
    if (reshade::get_config_value(nullptr, settings_section, "TimingMode", value) &&
        value <= 3U)
    {
        state.configured_timing = value == 0 ? configured_timing_mode::reshade_interval
            : configured_timing_mode::generic_effect_boundary;
    }
    std::string generic_preset_path;
    if (get_config_string("GenericActivePresetPath", generic_preset_path))
        state.generic_active_preset_path = utf8_path_to_wide(generic_preset_path);
    if (get_config_string("GenericPresetPath", generic_preset_path))
        state.generic_preset_path = utf8_path_to_wide(generic_preset_path);
    if (get_config_string("GenericD3D11PresetPath", generic_preset_path))
        state.generic_d3d11_preset_path = utf8_path_to_wide(generic_preset_path);
    if (state.configured_timing == configured_timing_mode::generic_effect_boundary)
    {
        auto api = preset_api(state.generic_active_preset_path);
        if (api == capture_timing_mode::reshade_interval)
        {
            const std::wstring directory = addon_directory();
            if (!directory.empty())
            {
                const std::wstring d3d12 = directory + L"Twinmeleon.Active.d3d12.twab";
                const std::wstring d3d11 = directory + L"Twinmeleon.Active.d3d11.twab";
                api = preset_api(d3d12);
                if (api == capture_timing_mode::generic_d3d12)
                    state.generic_active_preset_path = d3d12;
                else
                {
                    api = preset_api(d3d11);
                    if (api == capture_timing_mode::generic_d3d11)
                        state.generic_active_preset_path = d3d11;
                }
            }
        }
        state.active_timing = api == capture_timing_mode::reshade_interval
            ? (state.d3d12_runtime ? capture_timing_mode::generic_d3d12
                : capture_timing_mode::generic_d3d11) : api;
    }
    if (reshade::get_config_value(nullptr, settings_section, "DisplayMode", value) &&
        value <= static_cast<unsigned int>(twinmeleon::display_mode::crop_top_bottom_fill) &&
        value != static_cast<unsigned int>(twinmeleon::display_mode::legacy_split_50_50))
    {
        state.display_compositor.set_mode(static_cast<twinmeleon::display_mode>(value));
    }
    if(reshade::get_config_value(nullptr,settings_section,"CaptureLayout",value) &&
        value<=static_cast<unsigned int>(twinmeleon::capture_layout::crop_top_bottom_fill))
        state.capture_compositor.set_layout(static_cast<twinmeleon::capture_layout>(value));
    if (reshade::get_config_value(nullptr, settings_section, "TemporalJitterAlignmentMode", value) &&
        value <= static_cast<unsigned int>(twinmeleon::temporal_jitter_compensation_mode::flip_xy))
        state.jitter_compensation = static_cast<twinmeleon::temporal_jitter_compensation_mode>(value);
    state.generic_d3d11.set_stabilization_mode(state.jitter_compensation);
    state.generic_capture.set_stabilization_mode(state.jitter_compensation);
    reshade::get_config_value(nullptr, settings_section, "TemporalJitterCompensationEnabled", state.jitter_compensation_enabled);
    if (!state.jitter_compensation_enabled) twinmeleon::disable_jitter_session();
    state.generic_d3d11.set_jitter_enabled(twinmeleon::jitter_session_enabled());
    state.generic_capture.set_jitter_enabled(twinmeleon::jitter_session_enabled());

    bool enabled = false;
    if (reshade::get_config_value(nullptr, settings_section, "TwinmeleonEnabled", enabled))
        state.twinmeleon_enabled = enabled;
    if (reshade::get_config_value(nullptr, settings_section, "AudienceOutputEnabled", enabled))
        state.audience_output_enabled = enabled;
    reshade::get_config_value(nullptr, settings_section, "AudienceGamePostEffects", state.audience_game_post_effects);
    twinmeleon::game_post_effects_session::apply(state.audience_game_post_effects, state.audience_output_enabled);
    if (reshade::get_config_value(nullptr, settings_section, "AudienceIncludeReShadeUi", enabled))
        state.audience_include_reshade_ui = enabled;

    float float_value = 0.0F;
    if (reshade::get_config_value(nullptr, settings_section, "WipePosition", float_value))
        state.wipe_motion.set_position(float_value);
    state.display_compositor.set_wipe_position(state.wipe_motion.position());
    state.capture_compositor.set_wipe_position(state.wipe_motion.position());



    unsigned int point_a_kind_value = static_cast<unsigned int>(twinmeleon::capture_point_kind::before_all);
    unsigned int point_b_kind_value = static_cast<unsigned int>(twinmeleon::capture_point_kind::after_all);
    reshade::get_config_value(nullptr, settings_section, "CaptureAKind", point_a_kind_value);
    reshade::get_config_value(nullptr, settings_section, "CaptureBKind", point_b_kind_value);
    std::string point_a_effect;
    std::string point_a_technique;
    std::string point_b_effect;
    std::string point_b_technique;
    get_config_string("CaptureAEffect", point_a_effect);
    get_config_string("CaptureATechnique", point_a_technique);
    get_config_string("CaptureBEffect", point_b_effect);
    get_config_string("CaptureBTechnique", point_b_technique);
    state.capture_selector.restore(
        static_cast<twinmeleon::capture_point_kind>(point_a_kind_value),
        point_a_effect,
        point_a_technique,
        static_cast<twinmeleon::capture_point_kind>(point_b_kind_value),
        point_b_effect,
        point_b_technique);

}

std::uint32_t bytes_per_pixel(DXGI_FORMAT format)
{
    switch (format)
    {
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        return 8;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8X8_TYPELESS:
    case DXGI_FORMAT_B8G8R8X8_UNORM:
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
        return 4;
    default:
        return 0;
    }
}

void record_performance_sample(runtime_state &state, const twinmeleon::d3d11_performance_sample &sample)
{
    constexpr std::uint32_t samples_per_report = 10;
    constexpr double bytes_per_mib = 1024.0 * 1024.0;

    ++state.performance.sample_count;
    state.performance.copy_a_ms += sample.copy_a_ms;
    state.performance.copy_b_ms += sample.copy_b_ms;
    state.performance.capture_compositor_ms += sample.capture_compositor_ms;
    state.performance.display_compositor_ms += sample.display_compositor_ms;
    state.performance.overlay_compositor_ms += sample.overlay_compositor_ms;
    state.performance.spout_ms += sample.spout_ms;
    state.performance.added_gpu_work_ms += sample.added_gpu_work_ms;
    state.performance.latest_local_vram_usage_bytes = sample.local_vram_usage_bytes;
    state.performance.latest_local_vram_change_since_runtime_init_bytes = sample.local_vram_change_since_runtime_init_bytes;

    if (state.performance.sample_count < samples_per_report)
        return;

    const double divisor = static_cast<double>(state.performance.sample_count);
    const std::uint64_t pixel_bytes = bytes_per_pixel(state.source_desc.Format);
    const twinmeleon::d3d11_capture_frame &capture = state.capture_compositor.frame();
    const std::uint64_t known_texture_bytes = pixel_bytes *
        (2ULL * state.source_desc.Width * state.source_desc.Height +
         static_cast<std::uint64_t>(capture.width) * capture.height);
    const std::uint64_t spout_shared_texture_bytes = state.spout_enabled
        ? pixel_bytes * static_cast<std::uint64_t>(capture.width) * capture.height
        : 0;
    std::ostringstream message;
    message << std::fixed << std::setprecision(3)
            << "Performance (" << state.performance.sample_count << " async GPU samples): added_gpu_work="
            << state.performance.added_gpu_work_ms / divisor << " ms, copy_a="
            << state.performance.copy_a_ms / divisor << " ms, copy_b="
            << state.performance.copy_b_ms / divisor << " ms, capture_compositor="
            << state.performance.capture_compositor_ms / divisor << " ms, display_compositor="
            << state.performance.display_compositor_ms / divisor << " ms, overlay_compositor="
            << state.performance.overlay_compositor_ms / divisor << " ms, spout="
            << state.performance.spout_ms / divisor << " ms, local_vram="
            << static_cast<double>(state.performance.latest_local_vram_usage_bytes) / bytes_per_mib
            << " MiB, process_local_vram_change_since_runtime_init="
            << static_cast<double>(state.performance.latest_local_vram_change_since_runtime_init_bytes) / bytes_per_mib
            << " MiB, known_twinmeleon_textures=" << static_cast<double>(known_texture_bytes) / bytes_per_mib
            << " MiB, spout_shared_texture=" << static_cast<double>(spout_shared_texture_bytes) / bytes_per_mib
            << " MiB, attributable_texture_total="
            << static_cast<double>(known_texture_bytes + spout_shared_texture_bytes) / bytes_per_mib
            << " MiB, gpu_texture_copies=3/frame (2 FramePair + 1 Spout).";
    log(reshade::log::level::info, message.str());
    state.performance = {};
}

const char *display_mode_name(twinmeleon::display_mode mode)
{
    switch (mode)
    {
    case twinmeleon::display_mode::full_b:
        return "Full B";
    case twinmeleon::display_mode::full_a:
        return "Full A";
    case twinmeleon::display_mode::side_by_side: return "Full SBS";
    case twinmeleon::display_mode::crop_side_by_side: return "Crop SBS";
    case twinmeleon::display_mode::top_bottom: return "Full Top/Bottom";
    case twinmeleon::display_mode::crop_top_bottom: return "Crop Top/Bottom (9:16)";
    case twinmeleon::display_mode::crop_top_bottom_fill: return "Crop Top/Bottom";
    case twinmeleon::display_mode::legacy_split_50_50:
        return "Wipe";
    case twinmeleon::display_mode::wipe:
        return "Wipe";
    }
    return "Unknown";
}

const char *capture_layout_name(twinmeleon::capture_layout layout)
{
    switch (layout)
    {
    case twinmeleon::capture_layout::full_a: return "Full A";
    case twinmeleon::capture_layout::full_b: return "Full B";
    case twinmeleon::capture_layout::follow_player:
        return "Follow Display Layout";
    case twinmeleon::capture_layout::side_by_side:
        return "Full SBS";
    case twinmeleon::capture_layout::crop_side_by_side:
        return "Crop SBS (center 50%)";
    case twinmeleon::capture_layout::top_bottom:
        return "Full Top/Bottom";
    case twinmeleon::capture_layout::crop_top_bottom_fill: return "Crop Top/Bottom";
    case twinmeleon::capture_layout::crop_top_bottom:
        return "Crop Top/Bottom (9:16)";
    case twinmeleon::capture_layout::legacy_split_50_50:
        return "Wipe";
    case twinmeleon::capture_layout::wipe:
        return "Wipe";
    }
    return "Unknown";
}

bool ensure_capture_resources(runtime_state &state, ID3D11Texture2D *source)
{
    D3D11_TEXTURE2D_DESC source_desc = {};
    source->GetDesc(&source_desc);

    if (source_desc.SampleDesc.Count != 1 || source_desc.ArraySize != 1 || source_desc.MipLevels != 1)
    {
        log(reshade::log::level::error, "Prototype requires a non-MSAA, single-slice, single-mip D3D11 back buffer.");
        return false;
    }

    if (state.initialized && twinmeleon::same_copy_surface_shape(state.source_desc, source_desc))
        return true;

    state.view_b.Reset();
    state.view_a.Reset();
    state.texture_b.Reset();
    state.texture_a.Reset();
    state.texture_a12.Reset();
    state.pending_early_a_list = nullptr;
    state.pending_early_a_buffer = 0;
    state.ready_early_a_buffer = 0;
    state.initialized = false;
    state.capture_in_progress = false;

    D3D11_TEXTURE2D_DESC capture_desc = source_desc;
    capture_desc.Usage = D3D11_USAGE_DEFAULT;
    capture_desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    capture_desc.CPUAccessFlags = 0;
    capture_desc.MiscFlags = state.d3d12_runtime
        ? D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE : 0;

    if (FAILED(state.device->CreateTexture2D(&capture_desc, nullptr, &state.texture_a)) ||
        FAILED(state.device->CreateTexture2D(&capture_desc, nullptr, &state.texture_b)))
    {
        log(reshade::log::level::error, "Failed to allocate GPU-resident FramePair textures.");
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC view_desc = {};
    view_desc.Format = twinmeleon::compatible_view_format(source_desc.Format);
    view_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    view_desc.Texture2D.MostDetailedMip = 0;
    view_desc.Texture2D.MipLevels = 1;
    if (FAILED(state.device->CreateShaderResourceView(state.texture_a.Get(), &view_desc, &state.view_a)) ||
        FAILED(state.device->CreateShaderResourceView(state.texture_b.Get(), &view_desc, &state.view_b)))
    {
        log(reshade::log::level::error, "Failed to create FramePair shader-resource views.");
        return false;
    }

    if (state.d3d12_runtime)
    {
        ComPtr<IDXGIResource1> shared_a;
        HANDLE handle = nullptr;
        HRESULT result = state.texture_a.As(&shared_a);
        if (SUCCEEDED(result))
            result = shared_a->CreateSharedHandle(nullptr,
                DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &handle);
        if (SUCCEEDED(result))
            result = state.native_device12->OpenSharedHandle(handle, IID_PPV_ARGS(&state.texture_a12));
        if (handle != nullptr)
            CloseHandle(handle);
        if (FAILED(result) || state.texture_a12 == nullptr)
        {
            log(reshade::log::level::error, "Could not share the D3D12 pre-Present A surface; native game frame preserved.");
            return false;
        }
    }

    state.source_desc = source_desc;
    state.initialized = true;

    std::ostringstream message;
    message << "Allocated FramePair textures " << source_desc.Width << 'x' << source_desc.Height
            << " format=" << static_cast<unsigned int>(source_desc.Format) << ".";
    log(reshade::log::level::info, message.str());
    return true;
}

runtime_state *find_state(effect_runtime *runtime)
{
    const auto iterator = states.find(runtime);
    return iterator == states.end() ? nullptr : iterator->second.get();
}

bool active_configuration_valid(const runtime_state &state) noexcept
{
    return state.present_interval.configuration_valid();
}

const std::string &active_capture_status(const runtime_state &state) noexcept
{
    return state.present_interval.status();
}

std::string active_a_label(const runtime_state &state)
{
    (void)state;
    return twinmeleon::present_interval_backend::a_label();
}

std::string active_b_label(const runtime_state &state)
{
    return state.present_interval.b_label();
}

const char *active_backend_name(const runtime_state &state) noexcept
{
    (void)state;
    return twinmeleon::present_interval_backend::backend_name();
}

bool active_capture_a_at_execute(const runtime_state &state) noexcept
{
    return state.present_interval.capture_a_at_execute();
}

void announce_capture_status(runtime_state &state)
{
    const std::string &status = active_capture_status(state);
    if (status == state.last_selector_status)
        return;

    log(
        active_configuration_valid(state) ? reshade::log::level::info : reshade::log::level::warning,
        "Capture backend " + std::string(active_backend_name(state)) + ": " + status);
    state.last_selector_status = status;
}

void refresh_capture_backends(effect_runtime *runtime, runtime_state &state)
{
    state.capture_selector.refresh(runtime);
    state.present_interval.refresh(!state.capture_selector.techniques().empty());
    state.execute_events_since_present = 0;
    state.pre_present_ready = false;
    state.pending_early_a_list = nullptr;
    state.pending_early_a_buffer = 0;
    state.ready_early_a_buffer = 0;

    state.capture_in_progress = false;
    state.capture_ready_for_publish = false;
    state.captured_a = false;
    state.captured_b = false;
    state.frame_source.Reset();
    state.frame_target.Reset();
    state.interval_back_buffer12 = 0;
    state.overlay_context = nullptr;
    announce_capture_status(state);
}

void invalidate_frame(runtime_state &state, const std::string &reason)
{
    state.frame_invalid = true;
    state.source_pair_ready = false;
    state.frame_error = reason;
}

bool copy_capture_point(
    runtime_state &state,
    ID3D11DeviceContext *context,
    ID3D11Texture2D *source,
    bool capture_a)
{
    if (context == nullptr || source == nullptr)
    {
        invalidate_frame(state, "The selected capture point did not expose a D3D11 render target. Full B safe mode is active.");
        return false;
    }

    D3D11_TEXTURE2D_DESC desc = {};
    source->GetDesc(&desc);
    if (!twinmeleon::same_copy_surface_shape(state.source_desc, desc))
    {
        invalidate_frame(state, "The selected capture points used incompatible render targets. Full B safe mode is active.");
        return false;
    }

    if (capture_a)
    {
        if (state.performance_enabled)
            state.performance_monitor.before_copy_a(context);
        context->CopyResource(state.texture_a.Get(), source);
        if (state.performance_enabled)
            state.performance_monitor.after_copy_a(context);
        state.pair.a = {
            reinterpret_cast<std::uint64_t>(state.texture_a.Get()),
            state.source_desc.Width,
            state.source_desc.Height,
            static_cast<std::uint32_t>(state.source_desc.Format),
            twinmeleon::graphics_api::d3d11,
        };
        state.captured_a = true;
    }
    else
    {
        if (!state.captured_a)
        {
            invalidate_frame(state, "Capture B executed before Capture A. Full B safe mode is active.");
            return false;
        }
        if (state.performance_enabled)
            state.performance_monitor.before_copy_b(context);
        context->CopyResource(state.texture_b.Get(), source);
        if (state.performance_enabled)
            state.performance_monitor.after_copy_b(context);
        state.pair.b = {
            reinterpret_cast<std::uint64_t>(state.texture_b.Get()),
            state.source_desc.Width,
            state.source_desc.Height,
            static_cast<std::uint32_t>(state.source_desc.Format),
            twinmeleon::graphics_api::d3d11,
        };
        state.captured_b = true;
    }

    return true;
}


bool initialize_audience_sender(runtime_state &state)
{
    if ((!state.twinmeleon_enabled && !(state.plugin_mode && state.unified_enabled)) || !state.audience_output_enabled || !state.capture_output_enabled)
        return false;
    if (state.spout_enabled)
        return true;

    // Spout's D3D11On12 device work can synchronously re-enter ReShade's
    // execute_command_list event while the caller holds states_mutex.
    twinmeleon::d3d12_reshade_bridge::internal_command_scope internal_commands;
    state.spout_enabled = state.spout_sender.initialize(state.device.Get());
    report_diagnostic(state, state.diagnostics.sender_initialized(state.spout_enabled));
    state.spout_announced = false;
    if (!state.spout_enabled)
        log(reshade::log::level::error, "Could not initialize Twinmeleon.Composite; audience output remains unavailable until it is toggled again or the effect runtime is recreated.");
    return state.spout_enabled;
}

void reset_audience_sender(runtime_state &state)
{
    twinmeleon::d3d12_reshade_bridge::internal_command_scope internal_commands;
    state.spout_sender.reset();
}

void apply_audience_post_effects(runtime_state &state, bool user_request);
void set_audience_output_enabled(runtime_state &state, bool enabled)
{
    state.audience_output_enabled = enabled;
    apply_audience_post_effects(state, enabled);
    report_diagnostic(state, state.diagnostics.audience_config(enabled));
    if (!enabled)
    {
        reset_audience_sender(state);
        state.spout_enabled = false;
        state.spout_announced = false;
        report_diagnostic(state, state.diagnostics.sender_initialized(false));
        return;
    }

    if (!state.capture_output_enabled)
    {
        report_diagnostic(state, state.diagnostics.sender_initialized(false));
        log(reshade::log::level::warning, "Audience output cannot be enabled because CaptureCompositor failed earlier in this effect runtime.");
        return;
    }
    if (state.twinmeleon_enabled || (state.plugin_mode && state.unified_enabled))
        initialize_audience_sender(state);
}

void set_twinmeleon_enabled(effect_runtime *runtime, runtime_state &state, bool enabled)
{
    // A disable request also retires discovery armed while normal capture was off.
    if (enabled && state.twinmeleon_enabled)
        return;
    if (!enabled)
    {
        state.generic_capture.set_observation_enabled(false);
        reset_audience_sender(state);
        state.spout_enabled = false;
        state.spout_announced = false;
        report_diagnostic(state, state.diagnostics.sender_initialized(false));
        state.performance_monitor.reset();
        state.performance_enabled = false;
        state.capture_in_progress = false;
        state.capture_ready_for_publish = false;
        state.captured_a = false;
        state.captured_b = false;
        state.pre_present_ready = false;
        state.pending_early_a_list = nullptr;
        state.pending_early_a_buffer = 0;
        state.ready_early_a_buffer = 0;
        state.interval_back_buffer12 = 0;
        state.frame_source.Reset();
        state.frame_target.Reset();
        state.wipe_motion.set_position(state.wipe_motion.position());
        state.hotkey_clock_initialized = false;
        state.twinmeleon_enabled = false;
        state.source_pair_ready = false;
        state.pair = {};
        state.generic_d3d11.set_composition(state.display_compositor.mode(), state.wipe_motion.position(), false, state.unified_ui.crop_position);
        state.generic_capture.set_composition(state.display_compositor.mode(), state.wipe_motion.position(), false, false, state.unified_ui.crop_position);
    }
    else
    {
        if (state.active_timing == capture_timing_mode::generic_d3d12 &&
            !state.generic_capture.set_observation_enabled(true))
        {
            log(reshade::log::level::error, "Twinmeleon could not resume the D3D12 observer; master toggle remains off.");
            return;
        }
        state.twinmeleon_enabled = true;
        state.suppress_hotkeys_until_release = true;
        if (state.active_timing == capture_timing_mode::reshade_interval)
            refresh_capture_backends(runtime, state);
        if (state.audience_output_enabled)
            initialize_audience_sender(state);
    }
    refresh_interval_capture_active_locked();
    log(reshade::log::level::info,
        enabled ? "Twinmeleon master output enabled." : "Twinmeleon master output disabled; original game output preserved.");
}


bool activate_generic_preview(runtime_state &state, capture_timing_mode api, std::size_t index)
{
    const bool activated = api == capture_timing_mode::generic_d3d12
        ? state.generic_started && state.generic_capture.preview_generated(index)
        : state.generic_d3d11.started() && state.generic_d3d11.preview_generated(index);
    if (!activated)
        return false;
    state.generic_generation_status.clear();
    state.source_failure.clear();
    state.source_pair_ready = false;
    state.active_timing = api;
    state.generic_d3d11.set_composition(state.display_compositor.mode(),
        state.wipe_motion.position(), api == capture_timing_mode::generic_d3d11 &&
            state.twinmeleon_enabled, state.unified_ui.crop_position);
    if (api == capture_timing_mode::generic_d3d11)
        state.generic_capture.set_composition(
            twinmeleon::display_mode::full_b, state.wipe_motion.position(), false, false, state.unified_ui.crop_position);
    return true;
}

bool import_generic_preset(runtime_state &state, const std::wstring &path, std::string &status)
{
    const auto api = preset_api(path);
    if (api == capture_timing_mode::reshade_interval)
    {
        status = "TWAB header/API is missing or unsupported; current preview remains active.";
        return false;
    }
    bool loaded = false;
    if (api == capture_timing_mode::generic_d3d12)
    {
        loaded = state.generic_started && state.generic_capture.import_preset(path);
        status = loaded ? "D3D12 command-stream TWAB loaded."
            : "D3D12 TWAB rejected: " + state.generic_capture.workflow_status();
    }
    else
    {
        loaded = state.generic_d3d11.import_preset(path, status);
    }
    if (!loaded)
        return false;
    state.active_timing = api;
    state.generic_d3d11.set_composition(state.display_compositor.mode(),
        state.wipe_motion.position(), api == capture_timing_mode::generic_d3d11 &&
            state.twinmeleon_enabled, state.unified_ui.crop_position);
    if (api == capture_timing_mode::generic_d3d11)
        state.generic_capture.set_composition(
            twinmeleon::display_mode::full_b, state.wipe_motion.position(), false, false, state.unified_ui.crop_position);
    state.source_failure.clear();
    state.source_pair_ready = false;
    state.generic_active_preset_path = path;
    (api == capture_timing_mode::generic_d3d11
        ? state.generic_d3d11_preset_path : state.generic_preset_path) = path;
    return true;
}

void start_game_pipeline(runtime_state &state, bool post_effects_only = false)
{
    if (state.generic_started || state.generic_d3d11.started()) return;
    // Startup keeps the original early observer timing; a later source switch starts it here. Waiting
    // for the first Present loses root signatures and descriptor writes
    // performed during the game's initial loading and menu setup.
    const std::wstring directory = addon_directory();
    const std::wstring selected = !state.generic_active_preset_path.empty()
        ? state.generic_active_preset_path
        : (state.active_timing == capture_timing_mode::generic_d3d11
            ? state.generic_d3d11_preset_path : state.generic_preset_path);
    std::string startup_status;
    state.generic_started = !directory.empty() && state.generic_capture.start(
        directory + L"Twinmeleon.Active.d3d12.twab", startup_status,
        selected.empty(), state.source == runtime_state::comparison_source::game_pipeline ||
            (!post_effects_only && !twinmeleon::downstream_replay::enabled()));
    state.generic_start_failed = !state.generic_started;
    if (state.d3d12_runtime && !state.generic_started)
        state.source_failure = directory.empty() ? "Addon directory could not be resolved." : startup_status;
    log(state.generic_started ? reshade::log::level::info : reshade::log::level::error,
        "Generic D3D12 early observer: " +
            (directory.empty() ? "Addon directory could not be resolved." : startup_status));
    if (!state.d3d12_runtime)
    {
        ComPtr<ID3D11DeviceContext> context;
        state.device->GetImmediateContext(&context);
        std::string d3d11_status;
        const bool started = state.generic_d3d11.start(
            state.device.Get(), context.Get(), addon_directory(),
            state.generic_d3d11_preset_path, state.pair_renderer, d3d11_status,
            selected.empty() && state.active_timing == capture_timing_mode::generic_d3d11);
        log(started ? reshade::log::level::info : reshade::log::level::error,
            "Generic D3D11 early observer: " + d3d11_status);
        if (started)
        {
            report_native_slots(state, "observer-start");
            state.generic_d3d11.event_probe().set_external_event_drop_counter(
                &d3d11_sdk_execution_events_dropped);
            state.generic_d3d11.set_composition(
                state.display_compositor.mode(), state.wipe_motion.position(),
                state.active_timing == capture_timing_mode::generic_d3d11 &&
                    state.twinmeleon_enabled, state.unified_ui.crop_position);
        }
    }
    if (!selected.empty())
    {
        std::string import_status;
        if (!import_generic_preset(state, selected, import_status))
        {
            state.source_failure = import_status;
            log(reshade::log::level::warning, "Saved local TWAB: " + import_status);
        }
    }
    // Early metadata observation must not make a saved pipeline write while
    // the selected source belongs to the plugin hosts or ReShade effects.
    state.generic_capture.set_composition(state.display_compositor.mode(),
        state.wipe_motion.position(), false, false, state.unified_ui.crop_position);
    state.generic_capture.set_observation_enabled(false);
}

void apply_audience_post_effects(runtime_state &state, bool user_request)
{
    const bool requested = state.audience_output_enabled && state.audience_game_post_effects;
    if (requested && user_request && twinmeleon::game_post_effects_session::policy.active() &&
        !twinmeleon::downstream_replay::publishing())
    {
        start_game_pipeline(state, true);
        const auto error = twinmeleon::downstream_replay::restart_recording();
        if (!error.empty())
        {
            twinmeleon::game_post_effects_session::apply(false);
            log(reshade::log::level::error, "Post-effects runtime retry rejected: " + error);
            return;
        }
    }
    twinmeleon::game_post_effects_session::apply(state.audience_game_post_effects, state.audience_output_enabled);
}

void select_comparison_source(effect_runtime *runtime, runtime_state &state,
    runtime_state::comparison_source selected)
{
    if (state.source == selected && !state.source_switch_pending) return;
    state.startup_capsule.show(ImGui::GetTime());
    set_twinmeleon_enabled(runtime, state, false);
    state.source = selected;
    state.plugin_mode = selected == runtime_state::comparison_source::plugins;
    state.source_switch_pending = true;
    state.source_pair_ready = false;
    state.source_failure.clear();
    state.pair = {};
    state.active_timing = selected == runtime_state::comparison_source::game_pipeline
        ? (state.d3d12_runtime ? capture_timing_mode::generic_d3d12 : capture_timing_mode::generic_d3d11)
        : capture_timing_mode::reshade_interval;
    state.configured_timing = selected == runtime_state::comparison_source::game_pipeline
        ? configured_timing_mode::generic_effect_boundary : configured_timing_mode::reshade_interval;
    if (selected == runtime_state::comparison_source::game_pipeline) {
        start_game_pipeline(state);
        if (!state.generic_active_preset_path.empty() && state.source_failure.empty()) {
            std::string status;
            if (!import_generic_preset(state, state.generic_active_preset_path, status))
                state.source_failure = status;
        }
    }
    refresh_capture_backends(runtime, state);
    save_settings(state);
    log(reshade::log::level::info, "Comparison source requested: " + std::to_string(static_cast<unsigned>(selected)) + "; old pair cleared.");
}

// The observer returns the actual number of lanes, after its GPU retirement.
// Capture cannot overlap the previous source's unretired hosts.
void sync_comparison_source(effect_runtime *runtime, runtime_state &state, bool update_input=false)
{
    const bool want_plugins = state.unified_enabled && state.plugin_mode;
    if (const auto dual = twinmeleon::ui::dual_nr_ui()) {
        bool enabled = want_plugins;
        const twinmeleon::ui::dual_nr_ui_input input{state.keyboard,state.hotkey_frame_seconds};
        const unsigned count = dual(runtime, &state.unified_ui, nullptr, false, &enabled, update_input?&input:nullptr);
        state.source_host_count = count == UINT_MAX ? 0 : count;
    } else state.source_host_count = 0;
    const bool waiting = !state.plugin_mode && state.source_host_count != 0;
    state.source_switch_pending = waiting;
    const bool capture = state.unified_enabled && !state.plugin_mode && !waiting && state.source_failure.empty();
    if (capture != state.twinmeleon_enabled) set_twinmeleon_enabled(runtime, state, capture);
    refresh_interval_capture_active_locked();
    if(!state.unified_enabled && state.spout_enabled) {reset_audience_sender(state);state.spout_enabled=false;state.capture_ready_for_publish=false;}
}

bool request_generic_capture(runtime_state &state, bool on)
{
    const bool d3d11 = state.generic_d3d11.started() &&
        state.generic_d3d11.request_capture(on
            ? twinmeleon::d3d11_probe_label::effect_on
            : twinmeleon::d3d11_probe_label::effect_off);
    // A pure D3D11 process has no D3D12 Present to close a three-frame
    // sweep. Do not leave its unused D3D12 observer recording indefinitely.
    const bool d3d12_present_seen = state.d3d12_runtime ||
        state.generic_capture.discovery_status().dxgi_present_calls != 0;
    const bool observation_ready = state.twinmeleon_enabled ||
        state.generic_capture.set_observation_enabled(true);
    const bool d3d12 = state.generic_started && observation_ready && d3d12_present_seen &&
        state.generic_capture.request_discovery_capture(on
            ? twinmeleon::discovery_capture_label::effect_on
            : twinmeleon::discovery_capture_label::effect_off);
    log(reshade::log::level::info,
        std::string("Generic effect capture armed: D3D11=") + (d3d11 ? "yes" : "no") +
        ", D3D12=" + (d3d12 ? "yes" : "no") + ".");
    return d3d11 || d3d12;
}

void poll_generic_generation(runtime_state &state)
{
    if (state.generic_d3d11.started())
        state.generic_d3d11.poll_generation(false);
    if (state.generic_started)
        state.generic_capture.poll_discovery(false);
    if (!state.generic_generation_pending || state.generic_d3d11.generation_running() ||
        state.generic_capture.generation_running())
        return;
    state.generic_generation_pending = false;
    const bool has_d3d12 = state.generic_generation_d3d12 &&
        !state.generic_capture.generated().candidates.empty();
    const bool has_d3d11 = state.generic_generation_d3d11 &&
        !state.generic_d3d11.generated().candidates.empty();
    if (has_d3d11 && has_d3d12)
    {
        state.generic_generation_status =
            "Both D3D11 and D3D12 streams produced candidates; choose one to preview. No API is assumed to own the effect.";
        state.generic_generation_d3d11 = false;
        state.generic_generation_d3d12 = false;
        return;
    }
    for (const auto api : {capture_timing_mode::generic_d3d12,
             capture_timing_mode::generic_d3d11})
    {
        if (api == capture_timing_mode::generic_d3d12 &&
            !state.generic_generation_d3d12)
            continue;
        if (api == capture_timing_mode::generic_d3d11 &&
            !state.generic_generation_d3d11)
            continue;
        const auto &candidates = api == capture_timing_mode::generic_d3d12
            ? state.generic_capture.generated().candidates
            : state.generic_d3d11.generated().candidates;
        for (std::size_t index = 0; index < candidates.size(); ++index)
            if (activate_generic_preview(state, api, index))
                return;
    }
    state.generic_generation_d3d11 = false;
    state.generic_generation_d3d12 = false;
    state.generic_generation_status = "No generated candidate could be activated; see stream statuses below.";
}

#include "source_calibration_panel.hpp"

void draw_settings(effect_runtime *runtime)
{
    std::scoped_lock lock(states_mutex);
    if(auto* state=find_state(runtime)) {
        const auto caption="Open Twinmeleon ("+twinmeleon::ui::key_name(state->unified_ui,state->unified_ui.panel_key)+")";
        state->unified_assets.initialize(runtime->get_device(),addon_module);
        twinmeleon::ui::panel_widgets ui(state->unified_ui,state->unified_assets,static_cast<HWND>(runtime->get_hwnd()));
        if(ImGui::Button(caption.c_str())) state->independent_panel_visible=true;
        ui.item_tooltip(ui.tr(twinmeleon::ui::tips::openPanel));ui.finish_tooltips();
    }
}

void on_init_effect_runtime(effect_runtime *runtime)
{
    if (twinmeleon::d3d12_generic_observer_probe_active_on_this_thread())
    {
        log(reshade::log::level::info,
            "Ignoring Twinmeleon's internal D3D12 observer probe runtime.");
        return;
    }

    const std::wstring session_path = twinmeleon::session_breadcrumb_path(addon_module);
    if (!twinmeleon::append_session_breadcrumb(session_path, "ReShadeAddon", "runtime-init"))
        log(reshade::log::level::warning, "Could not persist the game session identity to the Twmn managed session log.");

    auto *api_device = runtime->get_device();
    if (api_device->get_api() != reshade::api::device_api::d3d11 &&
        api_device->get_api() != reshade::api::device_api::d3d12)
    {
        log(reshade::log::level::warning, "Ignoring a non-D3D11/D3D12 effect runtime.");
        return;
    }

    std::string cursor_error;
    if (!twinmeleon::initialize_panel_cursor_control(cursor_error))
        log(reshade::log::level::error, cursor_error);
    auto state = std::make_unique<runtime_state>();
    state->diagnostics.configure(session_path, "ReShadeAddon");
    state->d3d12_runtime = api_device->get_api() == reshade::api::device_api::d3d12;
    if (state->d3d12_runtime)
    {
        auto *queue = runtime->get_command_queue();
        auto *native_device = reinterpret_cast<ID3D12Device *>(api_device->get_native());
        auto *native_queue = queue == nullptr ? nullptr :
            reinterpret_cast<ID3D12CommandQueue *>(queue->get_native());
        ComPtr<ID3D12Device> queue_device;
        ComPtr<IUnknown> device_identity;
        ComPtr<IUnknown> queue_device_identity;
        const HRESULT queue_device_result = native_queue == nullptr ? E_POINTER :
            native_queue->GetDevice(IID_PPV_ARGS(&queue_device));
        const HRESULT device_identity_result = native_device == nullptr ? E_POINTER :
            native_device->QueryInterface(IID_PPV_ARGS(&device_identity));
        const HRESULT queue_identity_result = queue_device == nullptr ? E_POINTER :
            queue_device->QueryInterface(IID_PPV_ARGS(&queue_device_identity));
        std::ostringstream bridge_identity;
        bridge_identity << "D3D12 bridge preflight: device=" << native_device
                        << ", queue=" << native_queue
                        << ", queue_device=" << queue_device.Get()
                        << ", queue_device_hr=0x" << std::hex << static_cast<unsigned int>(queue_device_result)
                        << ", device_identity_hr=0x" << static_cast<unsigned int>(device_identity_result)
                        << ", queue_identity_hr=0x" << static_cast<unsigned int>(queue_identity_result)
                        << ", same_device=" << (device_identity != nullptr &&
                            device_identity.Get() == queue_device_identity.Get());
        log(reshade::log::level::info, bridge_identity.str());
        if (FAILED(queue_device_result) || FAILED(device_identity_result) ||
            FAILED(queue_identity_result) || device_identity.Get() != queue_device_identity.Get())
        {
            log(reshade::log::level::error, "D3D12 bridge device/queue identity mismatch; native game frame preserved.");
            return;
        }
        state->native_device12 = native_device;
        if (!state->d3d12_bridge.initialize(api_device, queue))
        {
            log(reshade::log::level::error, "Could not initialize D3D11On12 output on the ReShade D3D12 command queue.");
            return;
        }
        state->device = state->d3d12_bridge.device11();
    }
    else
    {
        auto *native_device = reinterpret_cast<ID3D11Device *>(api_device->get_native());
        if (native_device == nullptr || FAILED(native_device->QueryInterface(IID_PPV_ARGS(&state->device))))
        {
            log(reshade::log::level::error, "Could not acquire the native D3D11 device.");
            return;
        }
    }
    if (state->device == nullptr)
    {
        log(reshade::log::level::error, "D3D11 output device unavailable.");
        return;
    }
    report_diagnostic(*state, state->diagnostics.adapter(state->device.Get()));

    // D3D11 timer queries on the D3D11On12 bridge do not measure the ReShade
    // D3D12 command stream. Keep capture enabled without misleading timings.
    state->performance_enabled = !state->d3d12_runtime &&
        state->performance_monitor.initialize(state->device.Get());
    if (!state->performance_enabled && !state->d3d12_runtime)
        log(reshade::log::level::warning, "D3D11 performance queries are unavailable; capture output remains enabled without metrics.");

    if (!state->pair_renderer.initialize(state->device.Get()) ||
        !state->capture_compositor.initialize(state->device.Get()) ||
        !state->overlay_renderer.initialize(state->device.Get()))
    {
        log(reshade::log::level::error, "Could not initialize the D3D11 display/capture compositor pipeline.");
        return;
    }

    load_settings(*state);
    state->unified_ui.panel_shortcut_changed=&twinmeleon::ui::reserve_dual_panel_shortcut;
    state->unified_ui.config(false);
    if(!twinmeleon::ui::load_reshade_panel_key(runtime,state->unified_ui.reshade_panel_key))
        twinmeleon::ui::save_reshade_panel_key(runtime,state->unified_ui.reshade_panel_key);
    // Product dividers are final overlays, above labels and outside captured
    // scene content. Legacy/native compositor callers retain their defaults.
    state->display_compositor.set_divider_enabled(false);
    state->capture_compositor.set_divider_enabled(false);
    state->display_compositor.set_crop_position(state->unified_ui.crop_position);
    sync_unified_input_settings(*state);
    unsigned saved_source = 0;
    const bool source_saved = reshade::get_config_value(nullptr, settings_section, "ComparisonSource", saved_source) && saved_source <= 2;
    state->source = source_saved ? static_cast<runtime_state::comparison_source>(saved_source)
        : (twinmeleon::ui::dual_nr_available(runtime)
            ? runtime_state::comparison_source::plugins
            : state->configured_timing == configured_timing_mode::generic_effect_boundary
                ? runtime_state::comparison_source::game_pipeline : runtime_state::comparison_source::reshade_effects);
    state->plugin_mode = state->source == runtime_state::comparison_source::plugins;
    state->unified_enabled = state->plugin_mode || state->twinmeleon_enabled;
    reshade::get_config_value(nullptr, settings_section, "ComparisonEnabled", state->unified_enabled);
    if (state->source == runtime_state::comparison_source::reshade_effects) {
        state->configured_timing = configured_timing_mode::reshade_interval;
        state->active_timing = capture_timing_mode::reshade_interval;
    }
    // Do not publish before the first explicit observer/session synchronization.
    state->twinmeleon_enabled = false;
    if (state->d3d12_runtime && state->active_timing == capture_timing_mode::generic_d3d11)
    {
        log(reshade::log::level::warning,
            "Saved D3D11 TWAB cannot run on a D3D12 ReShade runtime; D3D12 stream remains available for capture.");
        state->active_timing = capture_timing_mode::generic_d3d12;
    }
    const std::wstring panel_event_prefix = L"Local\\Twinmeleon.ReShade." +
        std::to_wstring(GetCurrentProcessId());
    state->external_show_panel_event = CreateEventW(nullptr, FALSE, FALSE,
        (panel_event_prefix + L".ShowPanel").c_str());
    state->external_hide_panel_event = CreateEventW(nullptr, FALSE, FALSE,
        (panel_event_prefix + L".HidePanel").c_str());
    if (!state->external_show_panel_event || !state->external_hide_panel_event)
        log(reshade::log::level::error, "External panel control event creation failed.");
    if (!state->audience_controls.initialize(panel_event_prefix))
        log(reshade::log::level::error, "External audience control event creation failed.");
    if (state->configured_timing == configured_timing_mode::generic_effect_boundary)
    {
        for (unsigned i = 0; i < 2; ++i)
        {
            state->external_capture_events[i] = CreateEventW(nullptr, FALSE, FALSE,
                (panel_event_prefix + (i ? L".CaptureOn" : L".CaptureOff")).c_str());
            if (!state->external_capture_events[i])
                log(reshade::log::level::error, "External ReShade capture event creation failed.");
        }
        state->external_reload_d3d11_event = CreateEventW(nullptr, FALSE, FALSE,
            (panel_event_prefix + L".ReloadD3D11Preset").c_str());
        state->external_reload_d3d12_event = CreateEventW(nullptr, FALSE, FALSE,
            (panel_event_prefix + L".ReloadD3D12Preset").c_str());
        if (state->external_reload_d3d11_event == nullptr ||
            state->external_reload_d3d12_event == nullptr)
            log(reshade::log::level::warning,
                "External ReShade preset reload events could not be created.");
    }
    report_diagnostic(*state, state->diagnostics.audience_config(state->audience_output_enabled));
    if (state->active_timing == capture_timing_mode::generic_d3d12)
    {
        state->performance_monitor.reset();
        state->performance_enabled = false;
    }
    if (state->twinmeleon_enabled && state->audience_output_enabled)
        initialize_audience_sender(*state);
    else
        report_diagnostic(*state, state->diagnostics.sender_initialized(false));
    if (state->source == runtime_state::comparison_source::game_pipeline) {
        state->configured_timing = configured_timing_mode::generic_effect_boundary;
        if (state->active_timing == capture_timing_mode::reshade_interval)
            state->active_timing = state->d3d12_runtime ? capture_timing_mode::generic_d3d12 : capture_timing_mode::generic_d3d11;
    }
    if (state->d3d12_runtime && (twinmeleon::downstream_replay::enabled() ||
        twinmeleon::game_post_effects_session::policy.active()))
        start_game_pipeline(*state, true);
    if (state->active_timing == capture_timing_mode::reshade_interval)
    {
        refresh_capture_backends(runtime, *state);
        state->last_selector_status = active_capture_status(*state);
    }
    else if (state->configured_timing == configured_timing_mode::generic_effect_boundary)
    {
        start_game_pipeline(*state);
    }

    std::ostringstream ready_message;
    ready_message << (state->d3d12_runtime ? "D3D12 ReShade runtime ready: backend=" : "D3D11 runtime ready: backend=")
                  << (state->active_timing == capture_timing_mode::generic_d3d12
                        ? "GenericD3D12EffectBoundary" :
                        (state->active_timing == capture_timing_mode::generic_d3d11
                            ? "GenericD3D11EffectBoundary" : active_backend_name(*state)))
                  << ", display=" << display_mode_name(state->display_compositor.mode())
                  << ", capture=" << capture_layout_name(state->capture_compositor.layout())
                  << ", wipe=" << std::fixed << std::setprecision(1)
                  << state->wipe_motion.position() * 100.0F << "%, audience="
                  << (state->audience_output_enabled ? "enabled" : "disabled")
                  << ", sender=" << (state->spout_enabled ? "Twinmeleon.Composite" : "inactive") << ".";

    const char *mode = state->active_timing == capture_timing_mode::generic_d3d12
        ? "ready-generic-d3d12" :
        (state->active_timing == capture_timing_mode::generic_d3d11
            ? "ready-generic-d3d11" : "ready-reshade-interval");
    std::scoped_lock lock(states_mutex);
    states[runtime] = std::move(state);
    refresh_interval_capture_active_locked();
    log(reshade::log::level::info, ready_message.str());
    if (!twinmeleon::append_session_breadcrumb(session_path, "ReShadeAddon", mode))
        log(reshade::log::level::warning, "Could not persist the active capture mode to the Twmn managed session log.");
}

void abort_control_capture(runtime_state&,std::string_view);
void on_destroy_effect_runtime(effect_runtime *runtime)
{
    std::unique_ptr<runtime_state> retiring;
    {
        std::scoped_lock lock(states_mutex);
        auto it = states.find(runtime);
        if (it == states.end())
            return;
        abort_control_capture(*it->second,"The graphics runtime was closed before capture completed");
        if (it->second->wipe_position_dirty || it->second->ui_slider_dirty)
            save_settings(*it->second);
        it->second->unified_assets.reset();
        it->second->panel_cursor.reset();
        retiring = std::move(it->second);
        states.erase(it);
        refresh_interval_capture_active_locked();
        refresh_d3d11_execution_capture_active_locked();
    }
    // Releasing the D3D11On12 device and sender can synchronously invoke ReShade
    // callbacks. The old runtime must already be invisible, with our lock released.
    // A D3D11 swap-chain resize also recreates the ReShade runtime without replacing
    // the injected D3D12 effect queue. Do not release shared D3D12 surfaces until a
    // fence behind Twinmeleon's last submitted work completes.
    if (retiring->generic_started &&
        !retiring->generic_capture.quiesce_runtime_gpu(2000))
    {
        log(reshade::log::level::warning,
            "Generic D3D12 resources did not become idle during effect-runtime teardown; retaining them for process lifetime.");
        std::scoped_lock lock(states_mutex);
        retained_gpu_states.push_back(std::move(retiring));
        return;
    }
    retiring.reset();
    twinmeleon::logging::Flush();
}

#include "pixel_capture_control.hpp"
#include "runtime_actions.hpp"
void complete_control_screenshot(runtime_state&,const twinmeleon::user_screenshot::result&);
#include "user_screenshot_integration.hpp"
#include "runtime_control.hpp"
void update_hotkeys(effect_runtime *runtime, runtime_state &state)
{
    poll_runtime_control(runtime,state);
    using audience_request = twinmeleon::audience_controls::request;
    const auto command = state.audience_controls.poll();
    if (command != audience_request::none) {
        if(command==audience_request::pixel_capture)request_debug_pixel_capture(state);
        else if (!state.plugin_mode)
            log(reshade::log::level::error, "External player layout control rejected: plugin comparison is not active.");
        else {
            const auto mode = command == audience_request::player_full_a ? twinmeleon::display_mode::full_a :
                command == audience_request::player_full_b ? twinmeleon::display_mode::full_b : twinmeleon::display_mode::side_by_side;
            const bool selected=twinmeleon::ui::select_dual_nr_display_mode(runtime,mode);
            if(selected)state.display_compositor.set_mode(mode);
            log(selected?reshade::log::level::info:reshade::log::level::error,selected?
                (mode==twinmeleon::display_mode::full_a?"External audience player Full A selected.":
                    mode==twinmeleon::display_mode::full_b?"External audience player Full B selected.":"External audience player Full SBS selected."):
                "External player layout control rejected: source runtime unavailable.");
        }
    }
    for (unsigned i = 0; i < 2; ++i)
        if (state.external_capture_events[i] &&
            WaitForSingleObject(state.external_capture_events[i], 0) == WAIT_OBJECT_0)
        {
            const bool accepted = !state.plugin_mode && request_generic_capture(state, i != 0);
            const auto capture = state.generic_capture.discovery_status();
            if (accepted && capture.sweep_active) state.external_capture_sweep = capture.sweep_id;
            log(accepted ? reshade::log::level::info : reshade::log::level::error,
                std::string("External ReShade capture ") + (i ? "ON" : "OFF") +
                    (accepted ? " accepted." : " rejected; inspect active stream and capture status."));
        }
    if (state.external_capture_sweep)
    {
        const auto capture = state.generic_capture.discovery_status();
        if (capture.sweep_id == state.external_capture_sweep &&
            capture.state == twinmeleon::discovery_capture_state::captured)
        {
            log(reshade::log::level::info, std::string("D3D12 discovery ") +
                (capture.label == twinmeleon::discovery_capture_label::effect_on ? "ON" : "OFF") +
                " trace saved: sweep=" + std::to_string(capture.sweep_id) +
                ", submitted=" + std::to_string(capture.sweep_submitted_lists) +
                ", written=" + std::to_string(capture.sweep_written_lists) + ".");
            state.external_capture_sweep = 0;
        }
        else if (capture.state == twinmeleon::discovery_capture_state::failed)
        {
            log(reshade::log::level::error, "D3D12 discovery capture failed: reason=" +
                std::to_string(static_cast<unsigned>(capture.failure)) + ".");
            state.external_capture_sweep = 0;
        }
    }
    if (state.external_show_panel_event &&
        WaitForSingleObject(state.external_show_panel_event, 0) == WAIT_OBJECT_0)
    {
        state.independent_panel_visible = true;
        log(reshade::log::level::info, "External panel control: show accepted.");
    }
    if (state.external_hide_panel_event &&
        WaitForSingleObject(state.external_hide_panel_event, 0) == WAIT_OBJECT_0)
    {
        state.independent_panel_visible = false;
        log(reshade::log::level::info, "External panel control: hide accepted.");
    }
    static const bool query_available = [] {
        const bool available = twinmeleon::unblocked_key_query() != nullptr;
        if (!available)
            log(reshade::log::level::error,
                "Unblocked keyboard API unavailable: Twinmeleon hotkeys disabled; no cached-input fallback.");
        return available;
    }();
    (void)query_available;
    const bool focused = twinmeleon::keyboard_window_focused(static_cast<HWND>(runtime->get_hwnd()));
    auto selected_keys=state.unified_ui.hotkey_selection();
    for(unsigned key:{state.panel_key,state.input_passthrough_key,state.display_mode_key,
        state.capture_layout_key,state.wipe_left_key,state.wipe_right_key})selected_keys.include(key);
    if(state.hotkey_binding_capture!=hotkey_binding_target::none || state.unified_ui.binding)
        selected_keys.include_all();
    state.keyboard.update(twinmeleon::sample_keyboard(focused,selected_keys), focused);
    const float input_delta_seconds = hotkey_delta_seconds(state);
    state.hotkey_frame_seconds = input_delta_seconds;
    if (!focused)
        state.wipe_motion.set_position(state.wipe_motion.position());
    if (state.hotkey_binding_capture == hotkey_binding_target::none && !state.unified_ui.binding &&
        state.unified_ui.panel_key.pressed(state.keyboard))
    {
        state.independent_panel_visible = !state.independent_panel_visible;
        state.suppress_hotkeys_until_release = true;
    }
    if (poll_hotkey_binding(&state.keyboard, state))
        save_settings(state);
    const bool crop_layout_active=twinmeleon::ui::cropped(twinmeleon::ui::layout_for(state.display_compositor.mode())) ||
        (state.audience_output_enabled && twinmeleon::ui::cropped(twinmeleon::ui::layout_for(state.capture_compositor.layout())));
    if(!state.plugin_mode)state.unified_ui.update_crop(state.keyboard,input_delta_seconds,
        state.twinmeleon_enabled && focused && state.hotkeys_enabled && crop_layout_active &&
        state.hotkey_binding_capture==hotkey_binding_target::none && !state.suppress_hotkeys_until_release &&
        !state.unified_ui.binding && !state.unified_text_input);
    state.display_compositor.set_crop_position(state.unified_ui.crop_position);
    if(state.suppress_hotkeys_until_release && action_keys_released(&state.keyboard,state))state.suppress_hotkeys_until_release=false;
    // Output layout shortcuts belong to the product for every comparison
    // source. Plugin comparison shortcuts are still consumed by the observer.
    if(state.unified_enabled && focused && state.hotkeys_enabled && !state.suppress_hotkeys_until_release &&
        !state.unified_ui.binding && !state.unified_text_input) {
        bool labels_changed=false;
        if(state.unified_ui.label_key.pressed(state.keyboard)){state.unified_ui.labels.display=!state.unified_ui.labels.display;labels_changed=true;}
        if(state.unified_ui.output_label_key.pressed(state.keyboard)){state.unified_ui.labels.audience=!state.unified_ui.labels.audience;labels_changed=true;}
        if(labels_changed)state.unified_ui.config(true);
        using twinmeleon::ui::layout;
        const auto previous=state.capture_compositor.layout();
        auto output=twinmeleon::ui::layout_for(previous);
        auto available=[](layout){return true;};
        if(state.unified_ui.output.cycle_key.pressed(state.keyboard))output=state.unified_ui.output.next(output,available);
        for(unsigned i=0;i<state.unified_ui.output.direct.size();++i)
            if(state.unified_ui.output.direct[i].pressed(state.keyboard))output=static_cast<layout>(i);
        if(twinmeleon::ui::capture_for(output)!=previous){state.capture_compositor.set_layout(twinmeleon::ui::capture_for(output));save_settings(state);}
    }
    const bool hotkeys_active = focused && state.hotkeys_enabled &&
        state.hotkey_binding_capture == hotkey_binding_target::none &&
        !state.suppress_hotkeys_until_release && !state.unified_ui.binding && !state.unified_text_input;

    if(hotkeys_active) {
        if(state.unified_ui.screenshot_key.pressed(state.keyboard))request_user_screenshot(state,twinmeleon::screenshot_source::display);
        if(state.unified_ui.output_screenshot_key.pressed(state.keyboard))request_user_screenshot(state,twinmeleon::screenshot_source::audience);
    }

    // Panel input is global: neither the selected capture backend nor the
    // processing master switch may disable this escape from input blocking.
    if (state.unified_ui.update_passthrough(state.keyboard, hotkeys_active))
    {
        save_input_passthrough(state);
        log(reshade::log::level::info,
            state.unified_ui.passthrough ? "Input passthrough enabled." : "Input passthrough disabled.");
    }

    // Only capture/display controls below depend on this backend's processing.
    if (!state.twinmeleon_enabled)
        return;

    if(hotkeys_active && !state.unified_ui.binding && !state.unified_text_input) {
        using twinmeleon::ui::layout;
        const auto oldMode=state.display_compositor.mode();
        auto active=twinmeleon::ui::layout_for(oldMode);
        auto displayAvailable=[](layout value){return value!=layout::follow;};
        if(state.unified_ui.compare.cycle_key.pressed(state.keyboard))active=state.unified_ui.compare.next(active,displayAvailable);
        for(unsigned i=0;i<state.unified_ui.compare.direct.size();++i)if(state.unified_ui.compare.direct[i].pressed(state.keyboard)&&displayAvailable(static_cast<layout>(i)))active=static_cast<layout>(i);
        const auto mode=twinmeleon::ui::display_for(active);
        if(mode!=oldMode){state.display_compositor.set_mode(mode);save_settings(state);}
    }

    twinmeleon::wipe_input_frame wipe_input;
    wipe_input.delta_seconds = input_delta_seconds;
    wipe_input.left_key_down = hotkeys_active && state.keyboard.is_key_down(state.wipe_left_key);
    wipe_input.right_key_down = hotkeys_active && state.keyboard.is_key_down(state.wipe_right_key);
    if (hotkeys_active)
    {
        wipe_input.left_down = hotkey_down(&state.keyboard, state.wipe_left_key, state.wipe_left_modifiers);
        wipe_input.left_pressed = hotkey_pressed(&state.keyboard, state.wipe_left_key, state.wipe_left_modifiers);
        wipe_input.right_down = hotkey_down(&state.keyboard, state.wipe_right_key, state.wipe_right_modifiers);
        wipe_input.right_pressed = hotkey_pressed(&state.keyboard, state.wipe_right_key, state.wipe_right_modifiers);
    }
    if ((wipe_input.left_down || wipe_input.right_down) && state.display_compositor.mode() != twinmeleon::display_mode::wipe)
    {
        state.display_compositor.set_mode(twinmeleon::display_mode::wipe);
        save_settings(state);
        log(reshade::log::level::info, "Display mode: Wipe (activated by wipe control).");
    }
    const twinmeleon::wipe_motion_result wipe_result = state.wipe_motion.update(wipe_input);
    const auto input_probe = state.wipe_probe.sample(
        state.wipe_left_key, state.wipe_right_key,
        runtime->is_key_down(state.wipe_left_key), runtime->is_key_down(state.wipe_right_key),
        wipe_input.left_pressed, wipe_input.right_pressed,
        input_delta_seconds, wipe_result.position, state.wipe_motion.active());
    if (!input_probe.empty())
        log(reshade::log::level::info, input_probe);
    if (wipe_result.changed)
    {
        state.display_compositor.set_wipe_position(wipe_result.position);
        state.capture_compositor.set_wipe_position(wipe_result.position);
        state.wipe_position_dirty = true;
    }
    if (state.wipe_position_dirty && !state.wipe_motion.active())
    {
        reshade::set_config_value(nullptr, settings_section, "WipePosition", state.wipe_motion.position());
        state.wipe_position_dirty = false;
    }
    if (wipe_result.center_triggered)
        log(reshade::log::level::info, "Both wipe directions pressed; returning divider to 50% at maximum speed.");
}

void on_begin_effects(
    effect_runtime *runtime,
    reshade::api::command_list *,
    reshade::api::resource_view,
    reshade::api::resource_view)
{
    std::scoped_lock lock(states_mutex);
    runtime_state *state = find_state(runtime);
    if (state != nullptr) report_native_slots(*state, "reshade-begin-effects");
    if (state != nullptr && state->twinmeleon_enabled &&
        state->active_timing == capture_timing_mode::reshade_interval &&
        state->capture_selector.refresh_requested())
        refresh_capture_backends(runtime, *state);
}

thread_local bool recording_early_a_copy = false;

void on_d3d12_barrier(
    reshade::api::command_list *command_list, std::uint32_t count,
    const reshade::api::resource *resources,
    const reshade::api::resource_usage *old_states,
    const reshade::api::resource_usage *new_states)
{
    if (!interval_capture_active.load(std::memory_order_acquire)) return;
    if (twinmeleon::d3d12_generic_observer_probe_active_on_this_thread() ||
        recording_early_a_copy || twinmeleon::d3d12_reshade_bridge::inside_borrow_on_this_thread() ||
        command_list == nullptr || resources == nullptr ||
        old_states == nullptr || new_states == nullptr ||
        command_list->get_device()->get_api() != reshade::api::device_api::d3d12)
        return;
    for (std::uint32_t index = 0; index < count; ++index)
    {
        // D3D12 PRESENT and COMMON are both zero. ReShade reports the latter
        // as 'general' when translating a native ResourceBarrier event.
        if (new_states[index] != reshade::api::resource_usage::general)
            continue;
        std::scoped_lock lock(states_mutex);
        for (const auto &entry : states)
        {
            runtime_state &state = *entry.second;
            if (!state.twinmeleon_enabled || !state.d3d12_runtime ||
                state.active_timing != capture_timing_mode::reshade_interval ||
                state.texture_a12 == nullptr || state.ready_early_a_buffer != 0 ||
                entry.first->get_current_back_buffer() != resources[index])
                continue;
            if (state.early_a_miss_count < 8)
                log(reshade::log::level::info,
                    "D3D12 backbuffer -> COMMON barrier observed; previous usage=" +
                    std::to_string(static_cast<std::uint32_t>(old_states[index])));
            if (old_states[index] == reshade::api::resource_usage::general)
                continue;
            state.pending_early_a_list = command_list;
            state.pending_early_a_buffer = resources[index].handle;
        }
    }
}

void on_d3d12_close_command_list(reshade::api::command_list *command_list)
{
    if (!interval_capture_active.load(std::memory_order_acquire)) return;
    if (twinmeleon::d3d12_generic_observer_probe_active_on_this_thread() ||
        command_list == nullptr || twinmeleon::d3d12_reshade_bridge::inside_borrow_on_this_thread() ||
        command_list->get_device()->get_api() != reshade::api::device_api::d3d12)
        return;
    std::scoped_lock lock(states_mutex);
    for (const auto &entry : states)
    {
        runtime_state &state = *entry.second;
        if (!state.twinmeleon_enabled || state.pending_early_a_list != command_list || state.texture_a12 == nullptr ||
            state.ready_early_a_buffer != 0)
            continue;
        const reshade::api::resource source { state.pending_early_a_buffer };
        const reshade::api::resource destination {
            reinterpret_cast<std::uint64_t>(state.texture_a12.Get()) };
        recording_early_a_copy = true;
        command_list->barrier(source, reshade::api::resource_usage::present,
            reshade::api::resource_usage::copy_source);
        command_list->barrier(destination, reshade::api::resource_usage::general,
            reshade::api::resource_usage::copy_dest);
        command_list->copy_resource(source, destination);
        command_list->barrier(destination, reshade::api::resource_usage::copy_dest,
            reshade::api::resource_usage::general);
        command_list->barrier(source, reshade::api::resource_usage::copy_source,
            reshade::api::resource_usage::present);
        recording_early_a_copy = false;
        if (state.early_a_miss_count < 8)
            log(reshade::log::level::info,
                "D3D12 early A recorded after a backbuffer transition to COMMON.");
    }
}

template <typename Callback>
void with_generic_d3d11_probe(reshade::api::command_list *command_list, Callback &&callback)
{
    if (command_list == nullptr ||
        command_list->get_device()->get_api() != reshade::api::device_api::d3d11 ||
        states_mutex.owned_by_current_thread())
        return;
    auto *native_context = reinterpret_cast<ID3D11DeviceContext *>(command_list->get_native());
    std::scoped_lock lock(states_mutex);
    for (const auto &entry : states)
    {
        runtime_state &state = *entry.second;
        if (state.configured_timing != configured_timing_mode::generic_effect_boundary ||
            !state.generic_d3d11.started() ||
            state.generic_d3d11.observed_context() != native_context)
            continue;
        if (state.generic_d3d11.native_observation_diagnostic())
        {
            report_native_slots(state, "sdk-binding");
            return; // Do not record both native and proxy events.
        }
        callback(state.generic_d3d11.event_probe());
        return;
    }
}

template <typename Callback>
void with_generic_d3d11_execution_probe(
    reshade::api::command_list *command_list, Callback &&callback)
{
    if (!d3d11_execution_capture_active.load(std::memory_order_acquire))
        return;
    if (command_list == nullptr ||
        command_list->get_device()->get_api() != reshade::api::device_api::d3d11)
        return;
    if (states_mutex.owned_by_current_thread())
        return; // A GPU command issued by our own locked callback.
    std::unique_lock lock(states_mutex, std::try_to_lock);
    if (!lock.owns_lock())
    {
        d3d11_sdk_execution_events_dropped.fetch_add(1, std::memory_order_relaxed);
        return; // The active capture is explicitly failed at Present.
    }
    auto *context = reinterpret_cast<ID3D11DeviceContext *>(command_list->get_native());
    for (const auto &entry : states)
    {
        runtime_state &state = *entry.second;
        if (state.configured_timing != configured_timing_mode::generic_effect_boundary ||
            !state.generic_d3d11.started() ||
            state.generic_d3d11.observed_context() != context)
            continue;
        if (state.generic_d3d11.native_observation_diagnostic())
        {
            report_native_slots(state, "sdk-execution");
            return;
        }
        callback(state.generic_d3d11.event_probe());
        return;
    }
}

template <typename Callback>
void with_generic_d3d11_device_probe(
    reshade::api::device *device, Callback &&callback)
{
    if (device == nullptr || device->get_api() != reshade::api::device_api::d3d11 ||
        states_mutex.owned_by_current_thread())
        return;
    std::scoped_lock lock(states_mutex);
    for (const auto &entry : states)
    {
        runtime_state &state = *entry.second;
        if (entry.first->get_device() != device ||
            state.configured_timing != configured_timing_mode::generic_effect_boundary ||
            !state.generic_d3d11.started())
            continue;
        callback(state.generic_d3d11.event_probe());
        return;
    }
}

void on_d3d11_destroy_resource(reshade::api::device *device,
    reshade::api::resource resource)
{
    with_generic_d3d11_device_probe(device,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_resource_destroyed(
                reinterpret_cast<ID3D11Resource *>(resource.handle));
        });
}

void on_d3d11_map_buffer(reshade::api::device *device,
    reshade::api::resource resource, std::uint64_t, std::uint64_t,
    reshade::api::map_access access, void **)
{
    with_generic_d3d11_device_probe(device,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_resource_mapped(
                reinterpret_cast<ID3D11Resource *>(resource.handle), 0,
                access != reshade::api::map_access::read_only);
        });
}

void on_d3d11_unmap_buffer(reshade::api::device *device,
    reshade::api::resource resource)
{
    with_generic_d3d11_device_probe(device,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_resource_unmapped(
                reinterpret_cast<ID3D11Resource *>(resource.handle), 0);
        });
}

void on_d3d11_map_texture(reshade::api::device *device,
    reshade::api::resource resource, std::uint32_t subresource,
    const reshade::api::subresource_box *, reshade::api::map_access access,
    reshade::api::subresource_data *)
{
    with_generic_d3d11_device_probe(device,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_resource_mapped(
                reinterpret_cast<ID3D11Resource *>(resource.handle), subresource,
                access != reshade::api::map_access::read_only);
        });
}

void on_d3d11_unmap_texture(reshade::api::device *device,
    reshade::api::resource resource, std::uint32_t subresource)
{
    with_generic_d3d11_device_probe(device,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_resource_unmapped(
                reinterpret_cast<ID3D11Resource *>(resource.handle), subresource);
        });
}

bool on_d3d11_event_draw(reshade::api::command_list *command_list,
    std::uint32_t vertices, std::uint32_t instances,
    std::uint32_t first_vertex, std::uint32_t first_instance)
{
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            if (vertices == 0 && instances == 0 && first_vertex == 0 && first_instance == 0)
                probe.record_draw_auto_or_zero();
            else
                probe.record_draw_instanced(vertices, instances, first_vertex, first_instance);
        });
    return false;
}

bool on_d3d11_event_draw_indexed(reshade::api::command_list *command_list,
    std::uint32_t indices, std::uint32_t instances,
    std::uint32_t first_index, std::int32_t vertex_offset,
    std::uint32_t first_instance)
{
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_draw_indexed_instanced(indices, instances, first_index,
                vertex_offset, first_instance);
        });
    return false;
}

bool on_d3d11_event_indirect(reshade::api::command_list *command_list,
    reshade::api::indirect_command type, reshade::api::resource arguments,
    std::uint64_t offset, std::uint32_t, std::uint32_t)
{
    if (!d3d11_execution_capture_active.load(std::memory_order_acquire) ||
        command_list == nullptr ||
        command_list->get_device()->get_api() != reshade::api::device_api::d3d11)
        return false;
    if (offset > UINT_MAX)
    {
        d3d11_sdk_execution_events_dropped.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (type != reshade::api::indirect_command::draw_indexed &&
        type != reshade::api::indirect_command::draw &&
        type != reshade::api::indirect_command::dispatch)
    {
        d3d11_sdk_execution_events_dropped.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            auto *buffer = reinterpret_cast<ID3D11Buffer *>(arguments.handle);
            if (type == reshade::api::indirect_command::draw_indexed)
                probe.record_draw_indexed_instanced_indirect(buffer, static_cast<UINT>(offset));
            else if (type == reshade::api::indirect_command::draw)
                probe.record_draw_instanced_indirect(buffer, static_cast<UINT>(offset));
            else if (type == reshade::api::indirect_command::dispatch)
                probe.record_dispatch_indirect(buffer, static_cast<UINT>(offset));
        });
    return false;
}

bool on_d3d11_event_copy_resource(reshade::api::command_list *command_list,
    reshade::api::resource source, reshade::api::resource destination)
{
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_copy_resource(
                reinterpret_cast<ID3D11Resource *>(destination.handle),
                reinterpret_cast<ID3D11Resource *>(source.handle));
        });
    return false;
}

bool on_d3d11_event_copy_buffer_region(reshade::api::command_list *command_list,
    reshade::api::resource source, std::uint64_t source_offset,
    reshade::api::resource destination, std::uint64_t destination_offset,
    std::uint64_t size)
{
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_copy_buffer_region(
                reinterpret_cast<ID3D11Resource *>(destination.handle), destination_offset,
                reinterpret_cast<ID3D11Resource *>(source.handle), source_offset, size);
        });
    return false;
}

bool on_d3d11_event_update_buffer_region(
    reshade::api::command_list *command_list, const void *,
    reshade::api::resource destination, std::uint64_t offset,
    std::uint64_t size)
{
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_update_buffer_region(
                reinterpret_cast<ID3D11Resource *>(destination.handle), offset, size);
        });
    return false;
}

bool on_d3d11_event_update_texture_region(
    reshade::api::command_list *command_list, const reshade::api::subresource_data &data,
    reshade::api::resource destination, std::uint32_t subresource,
    const reshade::api::subresource_box *box)
{
    D3D11_BOX native_box = {};
    const D3D11_BOX *native = nullptr;
    if (box != nullptr)
    {
        native_box = {box->left, box->top, box->front,
            box->right, box->bottom, box->back};
        native = &native_box;
    }
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_update_subresource(
                reinterpret_cast<ID3D11Resource *>(destination.handle), subresource,
                native, data.row_pitch, data.slice_pitch);
        });
    return false;
}

bool on_d3d11_event_copy_texture_region(reshade::api::command_list *command_list,
    reshade::api::resource source, std::uint32_t source_subresource,
    const reshade::api::subresource_box *source_box,
    reshade::api::resource destination, std::uint32_t destination_subresource,
    const reshade::api::subresource_box *destination_box, reshade::api::filter_mode)
{
    D3D11_BOX box = {};
    const D3D11_BOX *native_box = nullptr;
    if (source_box != nullptr)
    {
        box = {source_box->left, source_box->top, source_box->front,
            source_box->right, source_box->bottom, source_box->back};
        native_box = &box;
    }
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_copy_subresource_region(
                reinterpret_cast<ID3D11Resource *>(destination.handle),
                destination_subresource,
                destination_box != nullptr ? destination_box->left : 0,
                destination_box != nullptr ? destination_box->top : 0,
                destination_box != nullptr ? destination_box->front : 0,
                reinterpret_cast<ID3D11Resource *>(source.handle),
                source_subresource, native_box);
        });
    return false;
}

bool on_d3d11_event_resolve_texture_region(reshade::api::command_list *command_list,
    reshade::api::resource source, std::uint32_t source_subresource,
    const reshade::api::subresource_box *, reshade::api::resource destination,
    std::uint32_t destination_subresource, std::uint32_t, std::uint32_t,
    std::uint32_t, reshade::api::format format)
{
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_resolve_subresource(
                reinterpret_cast<ID3D11Resource *>(destination.handle),
                destination_subresource,
                reinterpret_cast<ID3D11Resource *>(source.handle),
                source_subresource,
                // Preserve ReShade's format enum without mislabeling it as DXGI.
                (1ULL << 32) | static_cast<std::uint64_t>(format));
        });
    return false;
}

bool on_d3d11_event_clear_rtv(reshade::api::command_list *command_list,
    reshade::api::resource_view view, const float color[4],
    std::uint32_t, const reshade::api::rect *)
{
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_clear_rtv(
                reinterpret_cast<ID3D11RenderTargetView *>(view.handle), color);
        });
    return false;
}

bool on_d3d11_event_clear_dsv(reshade::api::command_list *command_list,
    reshade::api::resource_view view, const float *depth,
    const std::uint8_t *stencil, std::uint32_t, const reshade::api::rect *)
{
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_clear_dsv(
                reinterpret_cast<ID3D11DepthStencilView *>(view.handle), depth, stencil);
        });
    return false;
}

bool on_d3d11_event_clear_uav_uint(reshade::api::command_list *command_list,
    reshade::api::resource_view view, const std::uint32_t values[4],
    std::uint32_t, const reshade::api::rect *)
{
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_clear_uav_uint(
                reinterpret_cast<ID3D11UnorderedAccessView *>(view.handle), values);
        });
    return false;
}

bool on_d3d11_event_clear_uav_float(reshade::api::command_list *command_list,
    reshade::api::resource_view view, const float values[4],
    std::uint32_t, const reshade::api::rect *)
{
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_clear_uav_float(
                reinterpret_cast<ID3D11UnorderedAccessView *>(view.handle), values);
        });
    return false;
}

bool on_d3d11_event_generate_mips(reshade::api::command_list *command_list,
    reshade::api::resource_view view)
{
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_generate_mips(
                reinterpret_cast<ID3D11ShaderResourceView *>(view.handle));
        });
    return false;
}

void on_d3d11_execute_secondary_command_list(
    reshade::api::command_list *command_list,
    reshade::api::command_list *secondary)
{
    with_generic_d3d11_execution_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_execute_command_list(
                secondary != nullptr
                    ? reinterpret_cast<ID3D11CommandList *>(secondary->get_native()) : nullptr,
                FALSE);
        });
}

void on_d3d11_event_push_descriptors(
    reshade::api::command_list *command_list, reshade::api::shader_stage stages,
    reshade::api::pipeline_layout, std::uint32_t,
    const reshade::api::descriptor_table_update &update)
{
    if (command_list == nullptr ||
        command_list->get_device()->get_api() != reshade::api::device_api::d3d11)
        return;
    d3d11_sdk_descriptor_events.fetch_add(1, std::memory_order_relaxed);
    d3d11_sdk_command_context.store(
        static_cast<std::uintptr_t>(command_list->get_native()), std::memory_order_relaxed);
    with_generic_d3d11_probe(command_list, [&](twinmeleon::d3d11_action_probe &probe) {
        twinmeleon::d3d11_action_probe::runtime_callback_dispatch pending;
        if (update.type == reshade::api::descriptor_type::shader_resource_view)
        {
            const auto *views = reinterpret_cast<ID3D11ShaderResourceView *const *>(update.descriptors);
            const auto has_stage = [&](reshade::api::shader_stage stage) {
                return (static_cast<std::uint32_t>(stages) &
                    static_cast<std::uint32_t>(stage)) != 0;
            };
            if (stages == reshade::api::shader_stage::compute)
                pending = probe.record_cs_set_shader_resources(update.binding, update.count, views);
            else if (stages == reshade::api::shader_stage::pixel)
                pending = probe.record_ps_set_shader_resources(update.binding, update.count, views);
            if (has_stage(reshade::api::shader_stage::vertex))
                probe.record_graphics_stage_shader_resources(1, update.binding, update.count, views);
            if (has_stage(reshade::api::shader_stage::hull))
                probe.record_graphics_stage_shader_resources(2, update.binding, update.count, views);
            if (has_stage(reshade::api::shader_stage::domain))
                probe.record_graphics_stage_shader_resources(4, update.binding, update.count, views);
            if (has_stage(reshade::api::shader_stage::geometry))
                probe.record_graphics_stage_shader_resources(8, update.binding, update.count, views);
        }
        else if (update.type == reshade::api::descriptor_type::unordered_access_view &&
            stages == reshade::api::shader_stage::compute)
        {
            const auto *views = reinterpret_cast<ID3D11UnorderedAccessView *const *>(update.descriptors);
            pending = probe.record_cs_set_unordered_access_views(
                update.binding, update.count, views, nullptr);
        }
        else if (update.type == reshade::api::descriptor_type::unordered_access_view &&
            stages == reshade::api::shader_stage::pixel)
        {
            const auto *views = reinterpret_cast<ID3D11UnorderedAccessView *const *>(update.descriptors);
            probe.record_om_set_unordered_access_views(update.binding, update.count, views);
        }
        else if (update.type == reshade::api::descriptor_type::constant_buffer &&
            update.count <= D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT)
        {
            std::array<ID3D11Buffer *, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT> buffers = {};
            const auto *ranges = static_cast<const reshade::api::buffer_range *>(update.descriptors);
            for (std::uint32_t index = 0; index < update.count; ++index)
                buffers[index] = reinterpret_cast<ID3D11Buffer *>(ranges[index].buffer.handle);
            for (const auto &entry : states)
            {
                auto &capture=entry.second->generic_d3d11;
                if(capture.observed_context()!=reinterpret_cast<ID3D11DeviceContext *>(command_list->get_native())) continue;
                for(const auto [stage_bit,stage_index] : {
                    std::pair{1U,0U},std::pair{16U,1U},std::pair{32U,2U},
                    std::pair{2U,3U},std::pair{4U,4U},std::pair{8U,5U}})
                    if((static_cast<std::uint32_t>(stages)&stage_bit)!=0)
                        for(UINT index=0;index<update.count;++index)
                            capture.observe_constant_binding(stage_index,update.binding+index,
                                buffers[index],ranges[index].offset,ranges[index].size);
                break;
            }
            const auto has_stage = [&](reshade::api::shader_stage stage) {
                return (static_cast<std::uint32_t>(stages) &
                    static_cast<std::uint32_t>(stage)) != 0;
            };
            if (has_stage(reshade::api::shader_stage::compute))
                pending = probe.record_cs_set_constant_buffers(
                    update.binding, update.count, buffers.data());
            for (const auto [stage, bit] : {
                std::pair{reshade::api::shader_stage::vertex, 1U},
                std::pair{reshade::api::shader_stage::hull, 2U},
                std::pair{reshade::api::shader_stage::domain, 4U},
                std::pair{reshade::api::shader_stage::geometry, 8U},
                std::pair{reshade::api::shader_stage::pixel, 16U},
                std::pair{reshade::api::shader_stage::compute, 32U},
            })
                if (has_stage(stage))
                    probe.record_shader_stage_constant_buffers(
                        bit, update.binding, update.count, buffers.data());
        }
        probe.finish_runtime_action_after(pending);
    });
}

void on_d3d11_init_pipeline(reshade::api::device *device,
    reshade::api::pipeline_layout, std::uint32_t subobject_count,
    const reshade::api::pipeline_subobject *subobjects, reshade::api::pipeline pipeline)
{
    if (device == nullptr || device->get_api() != reshade::api::device_api::d3d11 ||
        pipeline.handle == 0 || subobjects == nullptr)
        return;
    ComPtr<ID3D11InputLayout> layout;
    if (SUCCEEDED(reinterpret_cast<IUnknown *>(pipeline.handle)->QueryInterface(
            IID_PPV_ARGS(layout.GetAddressOf()))))
    {
        std::uint64_t hash = 14695981039346656037ULL;
        const auto mix = [&](std::uint64_t value) {
            hash = (hash ^ value) * 1099511628211ULL;
        };
        for (std::uint32_t index = 0; index < subobject_count; ++index)
        {
            const auto &part = subobjects[index];
            if (part.type == reshade::api::pipeline_subobject_type::input_layout &&
                part.data != nullptr)
            {
                const auto *elements = static_cast<const reshade::api::input_element *>(part.data);
                mix(part.count);
                for (std::uint32_t element = 0; element < part.count; ++element)
                {
                    const auto &entry = elements[element];
                    for (const unsigned char *character =
                            reinterpret_cast<const unsigned char *>(entry.semantic);
                        character != nullptr && *character != 0; ++character)
                        mix(*character);
                    mix(0); // Keep adjacent semantic strings distinguishable.
                    const std::uint64_t fields[] = {
                        entry.location, entry.semantic_index,
                        static_cast<std::uint64_t>(entry.format), entry.buffer_binding,
                        entry.offset, entry.stride, entry.instance_step_rate,
                    };
                    for (const auto field : fields) mix(field);
                }
            }
            else if (part.type == reshade::api::pipeline_subobject_type::vertex_shader &&
                part.count == 1 && part.data != nullptr)
            {
                const auto &signature = *static_cast<const reshade::api::shader_desc *>(part.data);
                if (signature.code != nullptr && signature.code_size != 0)
                    mix(twinmeleon::d3d11_shader_fingerprint(
                        signature.code, signature.code_size));
            }
        }
        layout->SetPrivateData(twinmeleon::d3d11_shader_identity_guid,
            sizeof(hash), &hash);
        return;
    }
    for (std::uint32_t index = 0; index < subobject_count; ++index)
    {
        const auto &subobject = subobjects[index];
        if (subobject.type != reshade::api::pipeline_subobject_type::compute_shader &&
            subobject.type != reshade::api::pipeline_subobject_type::pixel_shader &&
            subobject.type != reshade::api::pipeline_subobject_type::vertex_shader &&
            subobject.type != reshade::api::pipeline_subobject_type::hull_shader &&
            subobject.type != reshade::api::pipeline_subobject_type::domain_shader &&
            subobject.type != reshade::api::pipeline_subobject_type::geometry_shader)
            continue;
        if (subobject.count != 1 || subobject.data == nullptr)
            continue;
        const auto &shader = *static_cast<const reshade::api::shader_desc *>(subobject.data);
        if (shader.code == nullptr || shader.code_size == 0)
            continue;
        const auto fingerprint = twinmeleon::d3d11_shader_fingerprint(
            shader.code, shader.code_size);
        ComPtr<ID3D11DeviceChild> native_shader;
        if (SUCCEEDED(reinterpret_cast<IUnknown *>(pipeline.handle)->QueryInterface(
                IID_PPV_ARGS(native_shader.GetAddressOf()))))
            native_shader->SetPrivateData(twinmeleon::d3d11_shader_identity_guid,
                sizeof(fingerprint), &fingerprint);
    }
}

void on_d3d11_event_bind_pipeline(
    reshade::api::command_list *command_list,
    reshade::api::pipeline_stage stages, reshade::api::pipeline pipeline)
{
    if (stages == reshade::api::pipeline_stage::compute_shader)
        with_generic_d3d11_probe(command_list, [&](twinmeleon::d3d11_action_probe &probe) {
            auto pending = probe.record_cs_set_shader(
                reinterpret_cast<ID3D11ComputeShader *>(pipeline.handle), 0);
            probe.finish_runtime_action_after(pending);
        });
    else if (stages == reshade::api::pipeline_stage::pixel_shader)
        with_generic_d3d11_execution_probe(command_list,
            [&](twinmeleon::d3d11_action_probe &probe) {
                auto pending = probe.record_ps_set_shader(
                    reinterpret_cast<ID3D11PixelShader *>(pipeline.handle));
                probe.finish_runtime_action_after(pending);
            });
    else
    {
        std::uint32_t stage = 0;
        if (stages == reshade::api::pipeline_stage::vertex_shader) stage = 1;
        else if (stages == reshade::api::pipeline_stage::hull_shader) stage = 2;
        else if (stages == reshade::api::pipeline_stage::domain_shader) stage = 4;
        else if (stages == reshade::api::pipeline_stage::geometry_shader) stage = 8;
        if (stage != 0)
            with_generic_d3d11_execution_probe(command_list,
                [&](twinmeleon::d3d11_action_probe &probe) {
                    probe.record_graphics_shader_stage(stage,
                        reinterpret_cast<ID3D11DeviceChild *>(pipeline.handle));
                });
    }
}

void on_d3d11_event_bind_render_targets(
    reshade::api::command_list *command_list, std::uint32_t count,
    const reshade::api::resource_view *render_targets, reshade::api::resource_view depth_stencil)
{
    if (command_list != nullptr &&
        command_list->get_device()->get_api() == reshade::api::device_api::d3d11)
    {
        d3d11_sdk_om_events.fetch_add(1, std::memory_order_relaxed);
        if (count == 8)
        {
            d3d11_sdk_om_eight_events.fetch_add(1, std::memory_order_relaxed);
            bool all_null = depth_stencil.handle == 0;
            for (std::uint32_t index = 0; index < count && render_targets != nullptr; ++index)
                all_null = all_null && render_targets[index].handle == 0;
            if (all_null)
                d3d11_sdk_om_eight_null_events.fetch_add(1, std::memory_order_relaxed);
        }
    }
    with_generic_d3d11_probe(command_list, [&](twinmeleon::d3d11_action_probe &probe) {
        auto pending = probe.record_om_set_render_targets(count,
            reinterpret_cast<ID3D11RenderTargetView *const *>(render_targets),
            reinterpret_cast<ID3D11DepthStencilView *>(depth_stencil.handle));
        probe.finish_runtime_action_after(pending);
    });
}

void on_d3d11_event_bind_stream_outputs(
    reshade::api::command_list *command_list, std::uint32_t first,
    std::uint32_t count, const reshade::api::resource *buffers,
    const std::uint64_t *, const std::uint64_t *,
    const reshade::api::resource *, const std::uint64_t *)
{
    if (first != 0 || count > D3D11_SO_BUFFER_SLOT_COUNT)
    {
        if (d3d11_execution_capture_active.load(std::memory_order_acquire))
            d3d11_sdk_execution_events_dropped.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    with_generic_d3d11_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) {
            probe.record_stream_output_buffers(count,
                reinterpret_cast<ID3D11Buffer *const *>(buffers));
        });
}

bool on_d3d11_event_dispatch(
    reshade::api::command_list *command_list, std::uint32_t x,
    std::uint32_t y, std::uint32_t z)
{
    if (command_list != nullptr &&
        command_list->get_device()->get_api() == reshade::api::device_api::d3d11)
    {
        d3d11_sdk_dispatch_events.fetch_add(1, std::memory_order_relaxed);
        d3d11_sdk_command_context.store(
            static_cast<std::uintptr_t>(command_list->get_native()), std::memory_order_relaxed);
    }
    with_generic_d3d11_probe(command_list,
        [&](twinmeleon::d3d11_action_probe &probe) { probe.record_dispatch(x, y, z); });
    return false;
}

void on_execute_command_list(
    reshade::api::command_queue *queue,
    reshade::api::command_list *command_list)
{
    if (!interval_capture_active.load(std::memory_order_acquire)) return;
    if (twinmeleon::d3d12_generic_observer_probe_active_on_this_thread() ||
        queue == nullptr || command_list == nullptr)
        return;
    if (twinmeleon::d3d12_reshade_bridge::inside_borrow_on_this_thread())
        return;
    if (queue->get_device()->get_api() == reshade::api::device_api::d3d12)
    {
        std::scoped_lock lock(states_mutex);
        for (const auto &entry : states)
        {
            runtime_state &state = *entry.second;
            if (!state.twinmeleon_enabled)
                continue;
            if (state.pending_early_a_list == command_list && state.pending_early_a_buffer != 0)
            {
                state.ready_early_a_buffer = state.pending_early_a_buffer;
                state.pending_early_a_list = nullptr;
                state.pending_early_a_buffer = 0;
                if (state.early_a_miss_count < 8)
                    log(reshade::log::level::info, "D3D12 early A command list submitted.");
            }
        }
        return;
    }
    // Flushing the D3D12 immediate list from a Present/overlay callback may
    // synchronously re-enter execute_command_list while states_mutex is held.
    // This callback only samples D3D11 immediate-context resources.
    if (queue->get_device()->get_api() != reshade::api::device_api::d3d11)
        return;

    std::scoped_lock lock(states_mutex);
    effect_runtime *runtime = nullptr;
    runtime_state *state = nullptr;
    for (const auto &entry : states)
    {
        if (entry.first->get_command_queue() != queue)
            continue;
        runtime = entry.first;
        state = entry.second.get();
        break;
    }
    if (runtime == nullptr || state == nullptr)
        return;

    if (!state->twinmeleon_enabled || state->d3d12_runtime ||
        state->active_timing != capture_timing_mode::reshade_interval)
        return;

    if (state->capture_selector.refresh_requested())
        refresh_capture_backends(runtime, *state);

    if (!active_configuration_valid(*state) || !active_capture_a_at_execute(*state))
        return;

    auto *source = reinterpret_cast<ID3D11Texture2D *>(runtime->get_current_back_buffer().handle);
    auto *context = reinterpret_cast<ID3D11DeviceContext *>(command_list->get_native());
    if (source == nullptr || context == nullptr || !ensure_capture_resources(*state, source))
        return;

    context->CopyResource(state->texture_a.Get(), source);
    state->pre_present_ready = true;
    ++state->execute_events_since_present;
}

bool begin_d3d12_interval_frame(effect_runtime *runtime, runtime_state &state,
    reshade::api::command_queue *queue, reshade::api::resource back_buffer)
{
    if (state.capture_selector.refresh_requested())
        refresh_capture_backends(runtime, state);
    if (!active_configuration_valid(state))
        return false;
    const bool early_a_ready = state.ready_early_a_buffer == back_buffer.handle;
    state.ready_early_a_buffer = 0;
    return state.d3d12_bridge.with_back_buffer(queue, back_buffer,
        [&](ID3D11DeviceContext *, ID3D11Texture2D *source) {
            D3D11_TEXTURE2D_DESC desc = {};
            source->GetDesc(&desc);
            report_diagnostic(state, state.diagnostics.player_surface(desc.Width, desc.Height));
            if (!ensure_capture_resources(state, source))
                return false;
            if (!early_a_ready)
            {
                state.source_pair_ready = false;
                if (state.early_a_miss_count++ < 8)
                    log(reshade::log::level::warning,
                        "D3D12 A was not submitted before RenoDX/Present; preserving the original game frame.");
                return false;
            }
            state.early_a_miss_count = 8;
            LARGE_INTEGER timestamp = {};
            QueryPerformanceCounter(&timestamp);
            state.capture_in_progress = true;
            state.capture_ready_for_publish = false;
            state.captured_a = false;
            state.captured_b = false;
            state.frame_invalid = false;
            state.frame_error.clear();
            state.pair = {};
            state.pair.frame_id = state.next_frame_id++;
            state.pair.capture_timestamp_qpc = timestamp.QuadPart;
            state.active_a_label = active_a_label(state);
            state.active_b_label = active_b_label(state);
            state.pair.metadata = {
                twinmeleon::comparison_type::effect_before_after,
                active_backend_name(state), state.active_a_label.c_str(), state.active_b_label.c_str(),
            };
            state.interval_back_buffer12 = back_buffer.handle;
            state.pair.a = {
                reinterpret_cast<std::uint64_t>(state.texture_a.Get()),
                state.source_desc.Width, state.source_desc.Height,
                static_cast<std::uint32_t>(state.source_desc.Format),
                twinmeleon::graphics_api::d3d11,
            };
            state.captured_a = true;
            return true;
        });
}

std::string format_runtime_occurrence_probes(
    const twinmeleon::runtime_occurrence_snapshot &snapshot)
{
    std::string text;
    const std::size_t count = std::min<std::size_t>(
        snapshot.count, snapshot.probes.size());
    for (std::size_t index = 0; index < count; ++index)
    {
        const auto &probe = snapshot.probes[index];
        if (!text.empty())
            text += ";";
        text += std::to_string(probe.ordinal) + ":score=" +
            std::to_string(probe.boundary_score) + ":result=" +
            (probe.completed ? "complete" : (probe.rejected ? "rejected" : "pending")) +
            ":reject=" + (probe.rejected_token == UINT32_MAX
                ? std::string("none") : std::to_string(probe.rejected_token)) +
            ":a=" + std::to_string(static_cast<std::uint64_t>(probe.a_resource)) +
            ":desc=" + std::to_string(probe.a_width) + "x" +
            std::to_string(probe.a_height) + ":f" + std::to_string(probe.a_format) +
            ":flags" + std::to_string(probe.a_flags) +
            ":state" + std::to_string(probe.a_state) +
            ":b=" + std::to_string(static_cast<std::uint64_t>(probe.b_resource)) +
            ":bdesc=" + std::to_string(probe.b_width) + "x" +
            std::to_string(probe.b_height) + ":f" + std::to_string(probe.b_format) +
            ":flags" + std::to_string(probe.b_flags) +
            ":state" + std::to_string(probe.b_state);
    }
    return text.empty() ? "none" : text;
}

void poll_external_preset_reload(runtime_state &state)
{
    for (const auto api : {capture_timing_mode::generic_d3d11,
             capture_timing_mode::generic_d3d12})
    {
        HANDLE event = api == capture_timing_mode::generic_d3d11
            ? state.external_reload_d3d11_event : state.external_reload_d3d12_event;
        if (event == nullptr || WaitForSingleObject(event, 0) != WAIT_OBJECT_0)
            continue;
        const std::wstring &legacy = api == capture_timing_mode::generic_d3d11
            ? state.generic_d3d11_preset_path : state.generic_preset_path;
        const std::wstring selected = preset_api(state.generic_active_preset_path) == api
            ? state.generic_active_preset_path : legacy;
        const std::wstring path = selected.empty() ? addon_directory() +
            (api == capture_timing_mode::generic_d3d11
                ? L"Twinmeleon.Active.d3d11.twab" : L"Twinmeleon.Active.d3d12.twab")
            : selected;
        std::string status;
        const bool loaded = import_generic_preset(state, path, status);
        if (loaded)
        {
            state.generic_active_preset_path = path;
            save_settings(state);
        }
        log(loaded ? reshade::log::level::info : reshade::log::level::error,
            "External TWAB reload: " + status);
    }
}

bool update_generic_capture_controls(runtime_state &state)
{
    if (!state.generic_started && !state.generic_start_failed)
    {
        const std::wstring directory = addon_directory();
        std::string startup_status;
        state.generic_started = !directory.empty() && state.generic_capture.start(
            directory + L"Twinmeleon.Active.d3d12.twab", startup_status);
        if (state.generic_started && !state.generic_preset_path.empty() &&
            !state.generic_capture.import_preset(state.generic_preset_path))
            log(reshade::log::level::warning,
                "Saved local TWAB could not be loaded: " + state.generic_capture.workflow_status());
        state.generic_start_failed = !state.generic_started;
        log(state.generic_started ? reshade::log::level::info : reshade::log::level::error,
            "Generic D3D12: " + (directory.empty() ? "Addon directory could not be resolved." : startup_status));
    }
    if (!state.generic_started)
        return false;
    poll_external_preset_reload(state);
    // The effect-boundary compositor owns the A/B split, but the divider is a
    // presentation-layer overlay. Draw it once, after the game's post-effects.
    state.generic_capture.set_composition(
        state.display_compositor.mode(), state.wipe_motion.position(), false, true, state.unified_ui.crop_position);
    return true;
}

void log_generic_d3d12_status(runtime_state &state)
{
    log(reshade::log::level::info,state.generic_capture.jitter_diagnostics());
    const auto match = state.generic_capture.match_status();
    const auto discovery = state.generic_capture.discovery_status();
        log(reshade::log::level::info,
            "Generic D3D12 status: frames=" + std::to_string(state.generic_present_events) +
            ", state=" + std::to_string(static_cast<unsigned int>(match.state)) +
            ", observed=" + std::to_string(match.observed_actions) +
            ", matched_actions=" + std::to_string(match.matched_actions) +
            ", starts=" + std::to_string(match.candidate_starts) +
            ", candidate_rejections=" + std::to_string(match.candidate_rejections) +
            ", lookback_bind_failures=" + std::to_string(match.lookback_bind_failures) +
            ", superior_candidate_starts=" +
                std::to_string(match.superior_candidate_starts) +
            ", cluster_binding_replacements=" + std::to_string(match.cluster_binding_replacements) +
            ", first_kind=" + std::to_string(match.first_kind_observations) +
            ", first_token_rejections=" + std::to_string(match.first_token_rejections) +
            ", clear_uav_float=" + std::to_string(match.observed_clear_uav_float) +
            ", last_rejected_action=" + std::to_string(match.last_rejected_action) +
            ", last_rejected_kind=" +
                std::to_string(static_cast<unsigned int>(match.last_rejected_kind)) +
            ", pairs=" + std::to_string(match.completed_pairs) +
            ", foreign_actions=" + std::to_string(match.foreign_command_list_actions) +
            ", foreign_starts=" + std::to_string(match.foreign_command_list_candidate_starts) +
            ", transient_recoveries=" + std::to_string(match.transient_recoveries) +
            ", occurrence_selections=" + std::to_string(match.occurrence_selections) +
            ", occurrence_close_resets=" + std::to_string(match.occurrence_close_resets) +
            ", occurrence_reset_short_lists=" + std::to_string(match.occurrence_reset_short_lists) +
            ", occurrence_reset_full_lists=" + std::to_string(match.occurrence_reset_full_lists) +
            ", occurrence_selected_starts=" + std::to_string(match.occurrence_selected_starts) +
            ", occurrence_selected_lookback_failures=" + std::to_string(match.occurrence_selected_lookback_failures) +
            ", occurrence_selected_rejections=" + std::to_string(match.occurrence_selected_rejections) +
            ", occurrence_live_score_rejections=" + std::to_string(match.occurrence_live_score_rejections) +
            ", occurrence_last_live_score=" + std::to_string(match.occurrence_last_live_score) +
            ", occurrence_selected_completions=" + std::to_string(match.occurrence_selected_completions) +
            ", occurrence_last_selected_rejected_token=" +
                std::to_string(match.occurrence_last_selected_rejected_token) +
            ", occurrence_last_selected_rejected_kind=" +
                std::to_string(static_cast<unsigned int>(match.occurrence_last_selected_rejected_kind)) +
            ", occurrence_last_selected_rejected_same_a=" +
                std::to_string(match.occurrence_last_selected_rejected_same_a ? 1 : 0) +
            ", occurrence_last_selected_rejected_dispatch=" +
                std::to_string(match.occurrence_last_selected_rejected_dispatch[0]) + "/" +
                std::to_string(match.occurrence_last_selected_rejected_dispatch[1]) + "/" +
                std::to_string(match.occurrence_last_selected_rejected_dispatch[2]) +
            ", occurrence_last_selected_rejected_pipeline=" +
                std::to_string(match.occurrence_last_selected_rejected_pipeline) +
            ", occurrence_last_matched_dispatch=" +
                std::to_string(match.occurrence_last_matched_dispatch[0]) + "/" +
                std::to_string(match.occurrence_last_matched_dispatch[1]) + "/" +
                std::to_string(match.occurrence_last_matched_dispatch[2]) +
            ", occurrence_last_matched_pipeline=" +
                std::to_string(match.occurrence_last_matched_pipeline) +
            ", barrier_sibling_skips=" + std::to_string(match.barrier_sibling_skips) +
            ", uav_relation_bindings=" + std::to_string(match.uav_relation_bindings) +
            ", uav_relation_missing=" + std::to_string(match.uav_relation_missing) +
            ", origin_replacements=" + std::to_string(match.relation_probe[0]) +
            ", input_origin_capacity_losses=" + std::to_string(match.relation_probe[12]) +
            ", input_descriptor_without_origin=" + std::to_string(match.relation_probe[13]) +
            ", uav_resolved=" + std::to_string(match.relation_probe[1]) +
            ", uav_identity_mismatches=" + std::to_string(match.relation_probe[2]) +
            ", uav_missing_state_table_heap_view_resource=" +
                std::to_string(match.relation_probe[3]) + "/" +
                std::to_string(match.relation_probe[4]) + "/" +
                std::to_string(match.relation_probe[5]) + "/" +
                std::to_string(match.relation_probe[6]) + "/" +
                std::to_string(match.relation_probe[7]) +
            ", uav_last_identity_mismatch_shapes=" +
                std::to_string(match.relation_probe[8]) + "x" +
                std::to_string(match.relation_probe[9]) + "/" +
                std::to_string(match.relation_probe[10]) + "x" +
                std::to_string(match.relation_probe[11]) +
            ", interleaved_dispatch_skips=" +
                std::to_string(match.interleaved_dispatch_skips) +
            ", after_call_batches=" + std::to_string(match.after_call_barrier_batches) +
            ", after_call_batch=" + std::to_string(match.last_after_call_barrier_index) +
                "/" + std::to_string(match.last_after_call_barrier_count) +
            ", callback_state_mask=" + std::to_string(match.callback_state_failure_mask) +
            ", callback_batch=" +
                (match.callback_failure_barrier_batch.valid
                    ? (std::to_string(match.callback_failure_barrier_batch.capture_index) +
                        "/" + std::to_string(match.callback_failure_barrier_batch.count) +
                        ":capture_type=" +
                            std::to_string(match.callback_failure_barrier_batch.capture_type) +
                        ":capture_resource=" +
                            std::to_string(match.callback_failure_barrier_batch.capture_resource) +
                        ":capture_is_a=" +
                            std::to_string(match.callback_failure_barrier_batch.capture_is_a ? 1 : 0) +
                        ":next_type=" +
                            std::to_string(match.callback_failure_barrier_batch.next_type) +
                        ":next_resource=" +
                            std::to_string(match.callback_failure_barrier_batch.next_resource) +
                        ":next_same=" +
                            std::to_string(match.callback_failure_barrier_batch.next_is_capture_resource ? 1 : 0) +
                        ":next_is_a=" +
                            std::to_string(match.callback_failure_barrier_batch.next_is_a ? 1 : 0) +
                        ":next_state=" +
                            std::to_string(match.callback_failure_barrier_batch.next_state_before) +
                            "->" +
                            std::to_string(match.callback_failure_barrier_batch.next_state_after) +
                        ":next_flags=" +
                            std::to_string(match.callback_failure_barrier_batch.next_flags))
                    : std::string("none")) +
            ", observed_resets=" + std::to_string(match.observed_resets) +
            ", required_failures=" + std::to_string(match.required_condition_failures) +
            ", bundle_candidates=" + std::to_string(match.bundle_candidate_count) +
            ", bundle_completed=" + std::to_string(match.bundle_completed_observations) +
            ", bundle_first_kind=" + std::to_string(match.bundle_first_kind_observations) +
            ", bundle_first_matches=" + std::to_string(match.bundle_first_token_matches) +
            ", bundle_starts=" + std::to_string(match.bundle_candidate_starts) +
            ", bundle_last_rejected=" + std::to_string(match.bundle_last_rejected_token) +
            ", bundle_selected=" + (match.bundle_selected_candidate == UINT32_MAX
                ? std::string("none") : std::to_string(match.bundle_selected_candidate)) +
            ", bundle_best=" + std::to_string(match.bundle_best_score) +
            ", probe_complete=" + std::to_string(match.probe_complete_matches) +
            ", occurrence_binding=" + (match.occurrences.discovering
                ? std::string("discovering")
                : std::to_string(match.occurrences.selected.ordinal)) +
            ", occurrence_manual=" + std::to_string(match.occurrences.manual) +
            ", occurrence_manual_misses=" + std::to_string(match.occurrences.manual_missed_scopes) +
            ", occurrence_score=" + std::to_string(match.occurrences.selected.boundary_score) +
            ", occurrence_probes=" + format_runtime_occurrence_probes(match.occurrences) +
            ", clear_states=" + std::to_string(match.observed_clear_states) +
            ", descriptor_slots=" + std::to_string(match.descriptor_slots_used) +
            ", descriptor_recycles=" + std::to_string(match.descriptor_recycles) +
            ", capture_failure_stage=" +
                std::to_string(static_cast<unsigned int>(match.capture_failure_stage)) +
            ", capture_failure_action=" + std::to_string(match.capture_failure_action) +
            ", capture_failure_hresult=" + std::to_string(match.capture_failure_hresult) +
            ", capture_failure_source=" +
                std::to_string(match.capture_failure_width) + "x" +
                std::to_string(match.capture_failure_height) + ":d" +
                std::to_string(match.capture_failure_depth_or_array_size) + ":m" +
                std::to_string(match.capture_failure_mip_levels) + ":f" +
                std::to_string(match.capture_failure_format) + ":s" +
                std::to_string(match.capture_failure_sample_count) + "/" +
                std::to_string(match.capture_failure_sample_quality) +
            ", capture_failure_target=" +
                std::to_string(match.capture_failure_target_desc.Width) + "x" +
                std::to_string(match.capture_failure_target_desc.Height) + ":d" +
                std::to_string(match.capture_failure_target_desc.DepthOrArraySize) + ":m" +
                std::to_string(match.capture_failure_target_desc.MipLevels) + ":f" +
                std::to_string(static_cast<unsigned int>(match.capture_failure_target_desc.Format)) + ":s" +
                std::to_string(match.capture_failure_target_desc.SampleDesc.Count) + "/" +
                std::to_string(match.capture_failure_target_desc.SampleDesc.Quality) +
            ", normalization_failure_reason=" +
                std::to_string(static_cast<unsigned int>(match.capture_failure_compositor_reason)) +
            ", normalization_a=" +
                std::to_string(match.capture_failure_normalization_a_desc.Width) + "x" +
                std::to_string(match.capture_failure_normalization_a_desc.Height) + ":f" +
                std::to_string(static_cast<unsigned int>(match.capture_failure_normalization_a_desc.Format)) + ":flags" +
                std::to_string(static_cast<unsigned int>(match.capture_failure_normalization_a_desc.Flags)) +
            ", normalization_b=" +
                std::to_string(match.capture_failure_normalization_b_desc.Width) + "x" +
                std::to_string(match.capture_failure_normalization_b_desc.Height) + ":f" +
                std::to_string(static_cast<unsigned int>(match.capture_failure_normalization_b_desc.Format)) + ":flags" +
                std::to_string(static_cast<unsigned int>(match.capture_failure_normalization_b_desc.Flags)) +
            ", normalization_output=" +
                std::to_string(match.capture_failure_normalization_output_desc.Width) + "x" +
                std::to_string(match.capture_failure_normalization_output_desc.Height) + ":f" +
                std::to_string(static_cast<unsigned int>(match.capture_failure_normalization_output_desc.Format)) + ":flags" +
                std::to_string(static_cast<unsigned int>(match.capture_failure_normalization_output_desc.Flags)) +
            ", surfaces=" + std::to_string(state.generic_capture.generation()) +
            ", discovery_state=" + std::to_string(static_cast<unsigned int>(discovery.state)) +
            ", discovery_ordinal=" + std::to_string(discovery.sweep_command_list_ordinal) +
            ", discovery_repetition=" + std::to_string(discovery.sweep_repetition) +
            ", discovery_actions=" + std::to_string(discovery.action_count) +
            ", discovery_resets=" + std::to_string(discovery.sweep_seen_resets) +
            ", discovery_dxgi_presents=" + std::to_string(discovery.dxgi_present_calls) +
            ", discovery_incomplete_skips=" + std::to_string(discovery.sweep_incomplete_list_skips) +
            ", discovery_phase=" + std::to_string(discovery.active_list) +
                std::to_string(discovery.closed_list) +
                std::to_string(discovery.submitted_queue) +
                std::to_string(discovery.completion_fence) +
            ", discovery_waiting_present=" + std::to_string(discovery.sweep_waiting_for_present) +
            ", discovery_frame_open=" + std::to_string(discovery.sweep_frame_open) + ".");
}

void update_d3d12_generic_present(effect_runtime *, runtime_state &state,
    reshade::api::command_queue *queue, reshade::api::resource back_buffer)
{
    ++state.generic_present_events;
    state.capture_ready_for_publish = false;
    if (!update_generic_capture_controls(state))
        return;
    if (!state.d3d12_bridge.with_back_buffer(queue, back_buffer,
            [&](ID3D11DeviceContext *, ID3D11Texture2D *source) {
                D3D11_TEXTURE2D_DESC desc = {};
                source->GetDesc(&desc);
                report_diagnostic(state, state.diagnostics.player_surface(desc.Width, desc.Height));
                return state.generic_capture.prepare(state.device.Get(), source);
            }) && state.generic_capture.status() != state.generic_last_failure)
    {
        state.generic_last_failure = state.generic_capture.status();
        log(reshade::log::level::warning, state.generic_last_failure);
    }
    if (state.generic_present_events == 120 || state.generic_present_events % 600 == 0)
        log_generic_d3d12_status(state);
}

void on_addon_present(
    reshade::api::command_queue *queue,
    reshade::api::swapchain *swapchain,
    const reshade::api::rect *,
    const reshade::api::rect *,
    std::uint32_t,
    const reshade::api::rect *)
{
    if (queue == nullptr || swapchain == nullptr)
        return;

    std::unique_lock lock(states_mutex);
    const reshade::api::resource back_buffer = swapchain->get_current_back_buffer();
    effect_runtime *runtime = nullptr;
    runtime_state *state = nullptr;
    for (const auto &entry : states)
    {
        if (entry.first->get_current_back_buffer() != back_buffer)
            continue;
        runtime = entry.first;
        state = entry.second.get();
        break;
    }
    if (runtime == nullptr || state == nullptr)
        return;

    state->screenshot_color_space=swapchain->get_color_space();
    ComPtr<ID3D11DeviceContext> generic_d3d11_context;
    if (state->configured_timing == configured_timing_mode::generic_effect_boundary &&
        !state->d3d12_runtime && state->generic_d3d11.started())
    {
        state->device->GetImmediateContext(&generic_d3d11_context);
        // ReShade identifies the current D3D11 swap-chain image here. A DX12
        // command-list observer cannot infer this from a native D3D11 pointer;
        // pass only its identity/description into the offline trace.
        report_native_slots(*state, "addon-present");
        state->generic_d3d11.observe_present(
            ++state->generic_present_events, generic_d3d11_context.Get(),
            reinterpret_cast<ID3D11Texture2D *>(back_buffer.handle));
        refresh_d3d11_execution_capture_active_locked();
    }
    if (state->active_timing == capture_timing_mode::generic_d3d11 ||
        state->active_timing == capture_timing_mode::generic_d3d12)
    {
        const auto jitter_status = state->active_timing == capture_timing_mode::generic_d3d11
            ? state->generic_d3d11.jitter_status() : state->generic_capture.jitter_status();
        if (jitter_status != state->last_constant_jitter_status)
        {
            state->last_constant_jitter_status = jitter_status;
            log(reshade::log::level::info, jitter_status);
        }
    }

    const auto cost_report = twinmeleon::runtime_cost_probe::report(
        state->twinmeleon_enabled, state->audience_output_enabled);
    if (!cost_report.empty())
        log(reshade::log::level::info, cost_report);
    if (!state->twinmeleon_enabled)
    {
        if (state->active_timing == capture_timing_mode::generic_d3d11)
            state->generic_d3d11.set_composition(
                state->display_compositor.mode(), state->wipe_motion.position(), false, state->unified_ui.crop_position);
        return;
    }
    twinmeleon::runtime_cost_probe present_cost(twinmeleon::runtime_cost_stage::present);

    if (state->active_timing == capture_timing_mode::generic_d3d11)
    {
        state->capture_ready_for_publish = false;
        const bool context_ready = state->generic_d3d11.started() &&
            state->generic_d3d11.observed_context() == generic_d3d11_context.Get();
        state->generic_d3d11.set_composition(state->display_compositor.mode(),
            state->wipe_motion.position(), context_ready, state->unified_ui.crop_position);
        if (state->generic_present_events == 2 || state->generic_present_events == 120 ||
            state->generic_present_events == 600)
        {
            std::ostringstream identity;
            identity << "Generic D3D11 observer boundary: frame=" << state->generic_present_events
                     << ", present_queue_native=0x" << std::hex << queue->get_native()
                     << ", device_context=" << generic_d3d11_context.Get()
                     << ", sdk_command_context=0x"
                     << d3d11_sdk_command_context.load(std::memory_order_relaxed)
                     << std::dec << ", sdk_descriptors="
                     << d3d11_sdk_descriptor_events.load(std::memory_order_relaxed)
                     << ", sdk_dispatches="
                     << d3d11_sdk_dispatch_events.load(std::memory_order_relaxed)
                     << ", context_ready=" << (context_ready ? 1 : 0) << ".";
            log(reshade::log::level::info, identity.str());
        }
        if (!context_ready && !state->generic_d3d11_context_failure_reported)
        {
            state->generic_d3d11_context_failure_reported = true;
            log(reshade::log::level::error,
                "Generic D3D11 SDK command context differs from the presentation context; "
                "A/B composition disabled and original game frame preserved.");
        }
        poll_external_preset_reload(*state);
        if (state->generic_d3d11.started() &&
            (state->generic_present_events == 120 || state->generic_present_events % 600 == 0))
        {
            const auto match = state->generic_d3d11.match_status();
            log(reshade::log::level::info,
                "Generic D3D11 status: frames=" + std::to_string(state->generic_present_events) +
                ", starts=" + std::to_string(match.candidate_starts) +
                ", pairs=" + std::to_string(match.complete_matches) +
                ", actual_pair=" + std::to_string(match.last_pair[0]) + "x" +
                    std::to_string(match.last_pair[1]) + ":f" + std::to_string(match.last_pair[2]) +
                    "->" + std::to_string(match.last_pair[3]) + "x" +
                    std::to_string(match.last_pair[4]) + ":f" + std::to_string(match.last_pair[5]) +
                ", rejections=" + std::to_string(match.candidate_rejections) +
                ", reselects=" + std::to_string(match.provisional_replacements) +
                ", cluster_binding_replacements=" + std::to_string(match.cluster_binding_replacements) +
                ", probe_complete=" + std::to_string(match.probe_complete_matches) +
                ", occurrence_count=" + std::to_string(match.occurrences.count) +
                ", occurrence_discovering=" + std::to_string(match.occurrences.discovering) +
                ", occurrence_manual=" + std::to_string(match.occurrences.manual) +
                ", occurrence_manual_misses=" + std::to_string(match.occurrences.manual_missed_scopes) +
                ", occurrence_selected=" + std::to_string(match.occurrences.selected.ordinal) +
                ", occurrence_probes=" + format_runtime_occurrence_probes(match.occurrences) +
                ", occurrence_selections=" + std::to_string(match.occurrence_selections) +
                ", occurrence_resets=" + std::to_string(match.occurrence_resets) +
                ", last_frame_next=" + std::to_string(match.last_frame_next_token) +
                ", last_frame_max=" + std::to_string(match.last_frame_max_next_token) +
                ", sdk_om=" + std::to_string(d3d11_sdk_om_events.load(std::memory_order_relaxed)) +
                ", sdk_om8=" + std::to_string(d3d11_sdk_om_eight_events.load(std::memory_order_relaxed)) +
                ", sdk_om8null=" + std::to_string(d3d11_sdk_om_eight_null_events.load(std::memory_order_relaxed)) +
                ", event_source_ready=" + std::to_string(context_ready ? 1 : 0) + ".");
        }
        return;
    }

    if (state->d3d12_runtime)
    {
        // D3D11On12 borrows the same ReShade presentation queue. Do not ever
        // reinterpret the native D3D12 resource as a D3D11 texture.
        if (state->active_timing == capture_timing_mode::generic_d3d12)
            update_d3d12_generic_present(runtime, *state, queue, back_buffer);
        else
        {
            state->capture_ready_for_publish = false;
            if (!begin_d3d12_interval_frame(runtime, *state, queue, back_buffer))
            {
                state->capture_in_progress = false;
                state->interval_back_buffer12 = 0;
            }
        }
        return;
    }

    auto *player_buffer = reinterpret_cast<ID3D11Texture2D *>(back_buffer.handle);
    if (player_buffer != nullptr)
    {
        D3D11_TEXTURE2D_DESC player_desc = {};
        player_buffer->GetDesc(&player_desc);
        report_diagnostic(*state, state->diagnostics.player_surface(player_desc.Width, player_desc.Height));
    }

    if (state->active_timing == capture_timing_mode::generic_d3d12)
    {
        state->capture_ready_for_publish = false;
        if (update_generic_capture_controls(*state))
        {
            auto *source = reinterpret_cast<ID3D11Texture2D *>(back_buffer.handle);
            if (!state->generic_capture.prepare(state->device.Get(), source) &&
                state->generic_capture.status() != state->generic_last_failure)
            {
                state->generic_last_failure = state->generic_capture.status();
                log(reshade::log::level::warning, state->generic_last_failure);
            }
            if (state->generic_present_events % 600 == 0)
                log_generic_d3d12_status(*state);
        }
        return;
    }

    if (state->capture_selector.refresh_requested())
        refresh_capture_backends(runtime, *state);


    if (!active_configuration_valid(*state))
        return;

    if (!state->pre_present_ready)
    {
        state->source_pair_ready = false;
        return;
    }

    reshade::api::command_list *command_list = queue->get_immediate_command_list();
    auto *context = command_list == nullptr ? nullptr : reinterpret_cast<ID3D11DeviceContext *>(command_list->get_native());
    auto *source = reinterpret_cast<ID3D11Texture2D *>(back_buffer.handle);
    if (source == nullptr || context == nullptr || !ensure_capture_resources(*state, source))
        return;

    ComPtr<ID3D11RenderTargetView> target;
    if (FAILED(state->device->CreateRenderTargetView(source, nullptr, &target)))
    {
        invalidate_frame(*state, "Could not create a render-target view for the Present backbuffer. Full B safe mode is active.");
        return;
    }

    if (state->performance_enabled)
    {
        twinmeleon::d3d11_performance_sample sample;
        if (state->performance_monitor.try_collect(context, sample))
            record_performance_sample(*state, sample);
        state->performance_monitor.begin_frame(context, state->next_frame_id);
    }

    LARGE_INTEGER timestamp = {};
    QueryPerformanceCounter(&timestamp);

    state->capture_in_progress = true;
    state->captured_a = false;
    state->captured_b = false;
    state->frame_invalid = false;
    state->frame_error.clear();
    state->pair = {};
    state->pair.frame_id = state->next_frame_id++;
    state->pair.capture_timestamp_qpc = timestamp.QuadPart;
    state->active_a_label = active_a_label(*state);
    state->active_b_label = active_b_label(*state);
    state->pair.metadata = {
        twinmeleon::comparison_type::effect_before_after,
        active_backend_name(*state),
        state->active_a_label.c_str(),
        state->active_b_label.c_str(),
    };
    state->frame_source = source;
    state->frame_target = target;
    state->pair.a = {
        reinterpret_cast<std::uint64_t>(state->texture_a.Get()),
        state->source_desc.Width,
        state->source_desc.Height,
        static_cast<std::uint32_t>(state->source_desc.Format),
        twinmeleon::graphics_api::d3d11,
    };
    state->captured_a = true;
    state->pre_present_ready = false;

    if (state->pair.frame_id <= 8)
    {
        std::ostringstream message;
        message << "Overlay interval probe: execute_command_list x"
                << state->execute_events_since_present
                << " -> Present callbacks -> ReShade techniques -> reshade_overlay -> reshade_present publish, frame="
                << state->pair.frame_id << '.';
        log(reshade::log::level::info, message.str());
    }
    state->execute_events_since_present = 0;
}

void complete_capture_at_overlay(effect_runtime *runtime,
    ID3D11DeviceContext *borrowed_context, ID3D11Texture2D *borrowed_source)
{
    std::scoped_lock lock(states_mutex);
    runtime_state *state = find_state(runtime);
    if (state == nullptr || !state->twinmeleon_enabled ||
        !state->capture_in_progress || !state->initialized)
        return;

    reshade::api::command_queue *queue = runtime->get_command_queue();
    reshade::api::command_list *command_list = queue == nullptr ? nullptr : queue->get_immediate_command_list();
    auto *context = state->d3d12_runtime ? borrowed_context :
        (command_list == nullptr ? nullptr : reinterpret_cast<ID3D11DeviceContext *>(command_list->get_native()));
    auto *source = state->d3d12_runtime ? borrowed_source : state->frame_source.Get();
    if (state->d3d12_runtime && source != nullptr)
    {
        state->frame_target.Reset();
        if (FAILED(state->device->CreateRenderTargetView(source, nullptr, &state->frame_target)))
            invalidate_frame(*state, "D3D12 ReShade B surface could not be wrapped for display; Full B is preserved.");
    }
    auto *target = state->frame_target.Get();
    const reshade::api::resource current_back_buffer = runtime->get_current_back_buffer();
    if (source != nullptr && current_back_buffer.handle !=
        (state->d3d12_runtime ? state->interval_back_buffer12 : reinterpret_cast<std::uint64_t>(source)))
        invalidate_frame(*state, "Pre-overlay B did not use the same backbuffer captured at the pre-Present boundary. Full B safe mode is active.");
    if (source == nullptr || target == nullptr || context == nullptr)
    {
        if (state->performance_enabled)
        {
            if (context != nullptr)
                state->performance_monitor.end_frame(context, false);
            else
            {
                state->performance_monitor.reset();
                state->performance_enabled = false;
            }
        }
        state->capture_in_progress = false;
        state->capture_ready_for_publish = false;
        state->frame_source.Reset();
        state->frame_target.Reset();
        return;
    }

    if (!state->captured_b && !state->frame_invalid)
        copy_capture_point(*state, context, source, false);

    if (!state->captured_a && !state->frame_invalid)
        invalidate_frame(*state, "Capture A did not execute in this frame. Full B safe mode is active.");
    if (!state->captured_b && !state->frame_invalid)
        invalidate_frame(*state, "Capture B did not execute in this frame. Full B safe mode is active.");

    state->capture_in_progress = false;
    if (state->frame_invalid)
    {
        if (state->performance_enabled)
            state->performance_monitor.end_frame(context, false);
        if (state->frame_error != state->last_frame_error)
        {
            log(reshade::log::level::warning, state->frame_error);
            state->last_frame_error = state->frame_error;
        }
        state->frame_source.Reset();
        state->frame_target.Reset();
        return;
    }

    if (!state->last_frame_error.empty())
    {
        log(reshade::log::level::info, "Selected capture interval recovered; frame publication resumed.");
        state->last_frame_error.clear();
    }

    if (state->performance_enabled)
        state->performance_monitor.before_capture_compositor(context);
    if (state->audience_output_enabled && state->capture_output_enabled)
    {
        if (!state->capture_compositor.compose(
            state->pair_renderer,
            context,
            state->view_a.Get(),
            state->view_b.Get(),
            state->source_desc.Width,
            state->source_desc.Height,
            state->source_desc.Format,
            state->display_compositor.mode(),
            state->wipe_motion.position(),
            state->pair.frame_id, state->unified_ui.crop_position))
        {
            state->capture_output_enabled = false;
            state->spout_enabled = false;
            reset_audience_sender(*state);
            report_diagnostic(*state, state->diagnostics.sender_initialized(false));
            log(reshade::log::level::error, "Capture compositor failed; capture and Spout output are disabled until the effect runtime is recreated.");
        }
        twinmeleon::capture_audience_screenshot_lanes(state->user_screenshot,state->pair_renderer,context,
            state->view_a.Get(),state->view_b.Get(),state->source_desc.Width,state->source_desc.Height,
            state->source_desc.Format);
    }
    if (state->performance_enabled)
        state->performance_monitor.after_capture_compositor(context);

    if (state->display_output_enabled && !state->display_compositor.present(
        state->pair_renderer,
        context,
        target,
        state->view_a.Get(),
        state->view_b.Get(),
        state->source_desc.Width,
        state->source_desc.Height,
        true))
    {
        state->display_output_enabled = false;
        log(reshade::log::level::error, "Display compositor failed; Twinmeleon display writes are disabled and the game remains on Full B.");
    }
    if (state->performance_enabled)
        state->performance_monitor.after_display_compositor(context);

    // Follow uses the exact completed player transform, not a second clock's
    // approximation. Copy before final labels so the two switches stay independent.
    if(state->audience_output_enabled && state->capture_output_enabled &&
        state->capture_compositor.layout()==twinmeleon::capture_layout::follow_player)
        context->CopyResource(state->capture_compositor.frame().texture,source);

    report_pair_renderer_dispatch(*state);

    state->capture_ready_for_publish = true;
    state->source_pair_ready = true;
    state->completed_label_mode=state->display_compositor.mode();
    state->completed_label_wipe=state->wipe_motion.position();
    state->completed_label_animation=state->pair_renderer.completed_layout(1);

    if (state->pair.frame_id == 1 || state->pair.frame_id % 600 == 0)
    {
        std::ostringstream message;
        message << "Completed pre-overlay frame-locked pair " << state->pair.frame_id << ".";
        log(reshade::log::level::info, message.str());
    }
    state->frame_source.Reset();
    state->frame_target.Reset();
}

bool ensure_generic_audience_target(runtime_state &state, ID3D11Texture2D *source)
{
    D3D11_TEXTURE2D_DESC desc = {};
    source->GetDesc(&desc);
    if (desc.SampleDesc.Count != 1 || desc.ArraySize != 1 || desc.MipLevels != 1)
        return false;
    if (state.generic_audience_texture != nullptr && state.generic_audience_target != nullptr &&
        state.generic_audience_view != nullptr &&
        twinmeleon::same_copy_surface_shape(desc, state.generic_audience_desc))
        return true;

    state.generic_audience_texture.Reset();
    state.generic_audience_target.Reset();
    state.generic_audience_view.Reset();
    D3D11_TEXTURE2D_DESC target_desc = desc;
    target_desc.Usage = D3D11_USAGE_DEFAULT;
    target_desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    target_desc.CPUAccessFlags = 0;
    target_desc.MiscFlags = 0;
    if (FAILED(state.device->CreateTexture2D(&target_desc, nullptr, &state.generic_audience_texture)))
        return false;
    D3D11_RENDER_TARGET_VIEW_DESC view_desc = {};
    view_desc.Format = twinmeleon::compatible_view_format(desc.Format);
    view_desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    D3D11_SHADER_RESOURCE_VIEW_DESC shader_view_desc = {};
    shader_view_desc.Format = twinmeleon::compatible_view_format(desc.Format);
    shader_view_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    shader_view_desc.Texture2D.MipLevels = 1;
    if (FAILED(state.device->CreateRenderTargetView(
            state.generic_audience_texture.Get(), &view_desc, &state.generic_audience_target)) ||
        FAILED(state.device->CreateShaderResourceView(
            state.generic_audience_texture.Get(), &shader_view_desc, &state.generic_audience_view)))
    {
        state.generic_audience_view.Reset();
        state.generic_audience_target.Reset();
        state.generic_audience_texture.Reset();
        return false;
    }
    state.generic_audience_desc = desc;
    return true;
}

void complete_dual_at_overlay(effect_runtime *runtime, std::uint64_t frame,
    ID3D11DeviceContext *borrowed_context = nullptr, ID3D11Texture2D *borrowed_source = nullptr)
{
    std::scoped_lock lock(states_mutex);
    runtime_state *state = find_state(runtime);
    if (state == nullptr || !state->plugin_mode || !state->unified_enabled) return;
    const auto queue = runtime->get_command_queue();
    const auto command_list = queue == nullptr ? nullptr : queue->get_immediate_command_list();
    auto *context = state->d3d12_runtime ? borrowed_context :
        (command_list == nullptr ? nullptr : reinterpret_cast<ID3D11DeviceContext *>(command_list->get_native()));
    auto *source = state->d3d12_runtime ? borrowed_source :
        reinterpret_cast<ID3D11Texture2D *>(runtime->get_current_back_buffer().handle);
    const bool audience=state->audience_output_enabled && state->capture_output_enabled;
    const bool independent=state->capture_compositor.layout()!=twinmeleon::capture_layout::follow_player;
    state->capture_ready_for_publish=false;
    const bool reference=audience && context && source && ensure_generic_audience_target(*state,source);
    const bool screenshot=state->user_screenshot.pending_audience_lanes();
    if(reference && (independent || screenshot))context->CopyResource(state->generic_audience_texture.Get(),source);
    if(const auto consume=twinmeleon::ui::dual_nr_audience()) {
        struct draw_context {runtime_state* state;ID3D11DeviceContext* context;reshade::api::command_queue* queue;effect_runtime* runtime;ID3D11Texture2D* source;};
        draw_context draw{state,context,queue,runtime,source};
        state->capture_ready_for_publish=consume(runtime,state->device.Get(),context,reference && (independent || screenshot),&draw,
            [](void* data,const twinmeleon::ui::dual_nr_audience_pair& pair) {
                auto& draw=*static_cast<draw_context*>(data);auto& state=*draw.state;
                // Follow normally skips private audience transport. Let an
                // explicit screenshot wait for its actual lane results.
                if(state.user_screenshot.pending_audience_lanes() && pair.pending_mask)return true;
                state.capture_compositor.set_wipe_position(pair.wipe);
                state.capture_compositor.set_divider_enabled(false);
                const auto inputs=twinmeleon::select_audience_inputs(pair.a,pair.b,state.generic_audience_view.Get(),
                    pair.available_mask);
                if(state.dual_audience_generation!=pair.generation || state.dual_audience_available_mask!=pair.available_mask ||
                   state.dual_audience_a_stage!=pair.a_stage || state.dual_audience_b_stage!=pair.b_stage) {
                    state.dual_audience_generation=pair.generation;
                    state.dual_audience_available_mask=pair.available_mask;
                    state.dual_audience_a_stage=pair.a_stage;state.dual_audience_b_stage=pair.b_stage;
                    log(reshade::log::level::info,"Dual NR audience source: state="+std::to_string(reinterpret_cast<uintptr_t>(&state))+
                        ", runtime="+std::to_string(reinterpret_cast<uintptr_t>(draw.runtime))+
                        ", api="+std::to_string(static_cast<unsigned>(draw.runtime->get_device()->get_api()))+
                        ", queue="+std::to_string(reinterpret_cast<uintptr_t>(draw.queue))+
                        ", source="+std::to_string(reinterpret_cast<uintptr_t>(draw.source))+
                        ", back_buffer="+std::to_string(draw.runtime->get_current_back_buffer().handle)+
                        ", layout="+std::to_string(static_cast<unsigned>(state.capture_compositor.layout()))+
                        ", enabled="+std::to_string(state.unified_enabled)+
                        ", generation="+std::to_string(pair.generation)+", frame="+std::to_string(pair.serial)+", boundary="+std::to_string(pair.width)+"x"+std::to_string(pair.height)+", format="+std::to_string(pair.format)+", stages="+std::to_string(pair.a_stage)+"/"+std::to_string(pair.b_stage)+", available_side_mask="+std::to_string(pair.available_mask)+", game_post_effects_mask="+std::to_string(pair.game_post_effects_mask)+(!pair.available_mask?"; current native final surface, no comparison outputs.":pair.game_post_effects_mask?"; original game downstream operations replayed on private GPU targets.":"; independent lane outputs; game post-effects not replayed."));
                }
                const bool rendered=state.capture_compositor.compose(state.pair_renderer,draw.context,
                    inputs.a,inputs.b,state.generic_audience_desc.Width,state.generic_audience_desc.Height,state.generic_audience_desc.Format,
                    pair.mode,pair.wipe,pair.serial,pair.crop);
                if(rendered)twinmeleon::capture_audience_screenshot_lanes(state.user_screenshot,state.pair_renderer,draw.context,
                    inputs.a,inputs.b,state.generic_audience_desc.Width,state.generic_audience_desc.Height,state.generic_audience_desc.Format,
                    pair.unavailable_mask);
                if(rendered)state.dual_audience_frame=pair.serial;
                return rendered;
            });
    }
    if(reference && !independent) {
        context->CopyResource(state->generic_audience_texture.Get(),source);
        state->capture_ready_for_publish=true;
        state->dual_audience_frame=frame;
    }
    if(audience && !reference && state->last_frame_error!="Dual NR audience final surface unavailable.") {
        state->last_frame_error="Dual NR audience final surface unavailable.";log(reshade::log::level::error,state->last_frame_error);
    }
    if(state->capture_ready_for_publish)initialize_audience_sender(*state);
}

void complete_generic_at_overlay(effect_runtime *runtime,
    ID3D11DeviceContext *borrowed_context = nullptr, ID3D11Texture2D *borrowed_source = nullptr)
{
    reshade::api::command_queue *queue = runtime->get_command_queue();
    reshade::api::command_list *command_list = queue == nullptr ? nullptr : queue->get_immediate_command_list();
    std::scoped_lock lock(states_mutex);
    runtime_state *state = find_state(runtime);
    if (state == nullptr || !state->twinmeleon_enabled)
        return;
    auto *context = state->d3d12_runtime ? borrowed_context :
        (command_list == nullptr ? nullptr : reinterpret_cast<ID3D11DeviceContext *>(command_list->get_native()));

    twinmeleon::d3d11_composition_pair pair;
    bool pair_available = false;
    if (state->active_timing == capture_timing_mode::generic_d3d11)
    {
        pair_available = state->generic_d3d11.acquire(pair);
    }
    else if (state->generic_started)
    {
        pair_available = state->generic_capture.acquire(pair);
        if (pair_available && (pair.serial == 1 || pair.serial % 600 == 0))
            log(reshade::log::level::info,
                "Generic D3D12 effect-boundary pair " + std::to_string(pair.serial) + " available to ReShade.");
    }
    state->source_pair_ready = pair_available;
    if(pair_available){state->completed_label_mode=pair.mode;state->completed_label_wipe=pair.wipe_position;state->completed_label_animation=pair.animation;}
    auto *source = state->d3d12_runtime ? borrowed_source :
        reinterpret_cast<ID3D11Texture2D *>(runtime->get_current_back_buffer().handle);
    const bool boundary_audience =
        state->capture_compositor.layout() != twinmeleon::capture_layout::follow_player;
    D3D11_TEXTURE2D_DESC source_desc{};
    if(source)source->GetDesc(&source_desc);
    const float wipe_position = pair.wipe_position;
    if (pair_available)
    {
        state->wipe_probe.pair_serial = pair.serial;
        state->wipe_probe.pair_position = wipe_position;
        state->wipe_probe.pair_observed_at = GetTickCount64();
    }
    if (state->audience_output_enabled && state->capture_output_enabled)
    {
        if (source == nullptr || context == nullptr)
        {
            state->capture_output_enabled = false;
            state->spout_enabled = false;
            reset_audience_sender(*state);
            report_diagnostic(*state, state->diagnostics.sender_initialized(false));
            log(reshade::log::level::error,
                "Generic audience output context is unavailable; player output is preserved.");
            return;
        }
        if (boundary_audience)
        {
            if (!pair_available)
                return;
            const bool composed=state->capture_compositor.compose(state->pair_renderer,context,
                pair.a.Get(),pair.b.Get(),source_desc.Width,source_desc.Height,source_desc.Format,
                pair.mode,pair.wipe_position,pair.serial,pair.crop_position);
            if (!composed)
            {
                state->capture_output_enabled = false;
                state->spout_enabled = false;
                reset_audience_sender(*state);
                report_diagnostic(*state, state->diagnostics.sender_initialized(false));
                log(reshade::log::level::error,
                    "Could not compose the effect-boundary audience layout; player output is preserved.");
                return;
            }
            state->capture_ready_for_publish = true;
        }
        else
        {
            if (!ensure_generic_audience_target(*state, source))
            {
                state->capture_output_enabled = false;
                state->spout_enabled = false;
                reset_audience_sender(*state);
                report_diagnostic(*state, state->diagnostics.sender_initialized(false));
                log(reshade::log::level::error,
                    "Could not copy the final player frame for generic audience output; player output is preserved.");
                return;
            }
            context->CopyResource(state->generic_audience_texture.Get(), source);
            state->capture_ready_for_publish = true;
        }
        if(pair_available && state->user_screenshot.pending_audience_lanes())
            twinmeleon::capture_audience_screenshot_lanes(state->user_screenshot,state->pair_renderer,context,
                pair.a.Get(),pair.b.Get(),source_desc.Width,source_desc.Height,source_desc.Format);

    }
}

#include "comparison_label_integration.hpp"
#include "unified_panel_contents.hpp"

void on_reshade_overlay(effect_runtime *runtime)
{
    const twinmeleon::ui::dual_nr_ui_frame source_frame(runtime);
    if(!source_frame) {
        twinmeleon::ui::report_deferred_dual_nr_overlay(render_deferred_dual_overlay(runtime));
        return;
    }
    twinmeleon::runtime_cost_probe cost(twinmeleon::runtime_cost_stage::overlay);
    ImGuiContext *context = ImGui::GetIO().Ctx;
    {
        std::scoped_lock lock(states_mutex);
        runtime_state *state = find_state(runtime);
        if (state != nullptr)
        {
            twinmeleon::layout_animation_duration.store(state->unified_ui.layout_animation_seconds,std::memory_order_relaxed);
            report_native_slots(*state, "reshade-overlay");
            state->overlay_context = context;
            poll_twab_dialog(*state);
            state->unified_text_input=ImGui::GetIO().WantTextInput;
            state->hotkeys_enabled=state->unified_ui.hotkeys;
            state->wipe_motion.set_acceleration_seconds(state->unified_ui.acceleration);
            state->wipe_motion.set_maximum_speed_percent_per_second(state->unified_ui.speed);
            const auto legacy_mask=[](unsigned mask){return (mask&1)|((mask&2)<<1)|((mask&4)>>1);};
            state->wipe_left_key=state->unified_ui.wipe_left.key;state->wipe_right_key=state->unified_ui.wipe_right.key;
            state->wipe_left_modifiers=modifiers_from_mask(legacy_mask(state->unified_ui.wipe_left.modifiers));state->wipe_right_modifiers=modifiers_from_mask(legacy_mask(state->unified_ui.wipe_right.modifiers));
            // Panel access must also work when no capture boundary is active.
            update_hotkeys(runtime,*state);
            if(state->independent_panel_visible && state->unified_ui.selected==twinmeleon::ui::page::settings && !state->unified_ui.binding)
                twinmeleon::ui::load_reshade_panel_key(runtime,state->unified_ui.reshade_panel_key);
            const auto previous_reshade_key=state->unified_ui.reshade_panel_key;
            state->unified_ui.capture_key(state->keyboard);
            sync_comparison_source(runtime, *state, true);
            sync_comparison_label_names(runtime,*state);


            const bool focused=twinmeleon::keyboard_window_focused(static_cast<HWND>(runtime->get_hwnd()));
            state->panel_cursor.update(static_cast<HWND>(runtime->get_hwnd()), state->independent_panel_visible);
            if (state->independent_panel_visible)
            {
                // The overlay callback is after ImGui::NewFrame. Feeding an
                // ImGui release here would be overwritten by ReShade's stale
                // cache next frame; post it through the original input queue.
                const auto &io = ImGui::GetIO();
                unsigned established = 0;
                for (unsigned button = 0; button < 5; ++button)
                    if (io.MouseDown[button] && !io.MouseClicked[button]) established |= 1U << button;
                const auto released = twinmeleon::reconcile_mouse_releases(
                    static_cast<HWND>(runtime->get_hwnd()), state->panel_mouse_releases,
                    established, [runtime](unsigned button) { return runtime->is_mouse_button_down(button); },
                    [runtime] {
                        uint32_t x = 0, y = 0;
                        runtime->get_mouse_cursor_position(&x, &y);
                        return POINT{static_cast<LONG>(x), static_cast<LONG>(y)};
                    });
                if (released.posted)
                {
                    std::string message = "Reconciled stale panel mouse release, buttons=" + std::to_string(released.posted) +
                        " client=" + std::to_string(released.client.x) + "," + std::to_string(released.client.y);
                    // Compare the old query only in this finite diagnostic run;
                    // it never supplies coordinates to the repaired input path.
                    if (GetEnvironmentVariableW(L"TWINMELEON_INPUT_DIAGNOSTICS", nullptr, 0) != 0)
                    {
                        POINT game_cursor{};
                        if (GetCursorPos(&game_cursor) && ScreenToClient(static_cast<HWND>(runtime->get_hwnd()), &game_cursor))
                            message += " blocked_game_query=" + std::to_string(game_cursor.x) + "," + std::to_string(game_cursor.y);
                    }
                    log(reshade::log::level::info, message);
                }
                if (released.error != ERROR_SUCCESS)
                    log(reshade::log::level::error, "Panel mouse release reconciliation failed, Win32 error=" + std::to_string(released.error));
                if(focused){ImGui::GetIO().MouseDrawCursor = true;state->unified_cursor_owned=true;}
                draw_unified_panel(runtime,*state);
            }
            else state->panel_mouse_releases.reset();
            const auto reshade_key=state->unified_ui.reshade_panel_key;
            if(reshade_key.key!=previous_reshade_key.key || reshade_key.modifiers!=previous_reshade_key.modifiers)
                twinmeleon::ui::save_reshade_panel_key(runtime,reshade_key);
            // Closing the panel during drawing releases cursor ownership too.
            state->panel_cursor.update(static_cast<HWND>(runtime->get_hwnd()), state->independent_panel_visible);
            twinmeleon::downstream_replay::operation_trace::request(state->independent_panel_visible && state->unified_ui.selected==twinmeleon::ui::page::output && state->unified_ui.replay_operations_expanded && state->plugin_mode && twinmeleon::downstream_replay::publishing());
            if((!focused || !state->independent_panel_visible) && state->unified_cursor_owned && !state->reshade_overlay_visible){ImGui::GetIO().MouseDrawCursor=false;state->unified_cursor_owned=false;}
            ImGui::GetIO().MouseDrawCursor = state->software_cursor.resolve(
                ImGui::GetIO().MouseDrawCursor, focused, twinmeleon::query_system_cursor_visibility,
                [](DWORD error) { log(reshade::log::level::warning,
                    "System cursor visibility query failed, Win32 error=" + std::to_string(error)); },
                focused && state->independent_panel_visible && state->unified_ui.link_hand_requested?
                    []{static const auto hand=LoadCursorW(nullptr,IDC_HAND);return hand;}():nullptr,
                {},[&](HCURSOR image){state->panel_cursor.request_image(image);});
            if(!state->independent_panel_visible)twinmeleon::ui::observe_dual_panel_input(runtime,state->unified_ui.panel_input,false);
            state->startup_capsule.draw(runtime,addon_module,state->unified_ui,state->unified_assets,
                state->plugin_mode,state->source_switch_pending,!state->source_failure.empty());
            if (focused && state->independent_panel_visible && (!state->unified_ui.passthrough || state->unified_ui.panel_input.mouse_owned))
                runtime->block_input_next_frame();
            state->unified_panel_draw.capture(source_frame.native_fg() && state->independent_panel_visible);
        }
    }
    bool generic = false, plugins = false;
    float divider_position = -1.0F;
    std::uint64_t divider_frame = 0;
    twinmeleon::d3d12_reshade_bridge *d3d12_bridge = nullptr;
    {
        std::scoped_lock lock(states_mutex);
        const runtime_state *state = find_state(runtime);
        if (state == nullptr || (!state->twinmeleon_enabled && !(state->plugin_mode && state->unified_enabled)))
            return;
        plugins = state->plugin_mode;
        generic = state->active_timing == capture_timing_mode::generic_d3d12 ||
            state->active_timing == capture_timing_mode::generic_d3d11;
        if (state != nullptr && state->d3d12_runtime)
            d3d12_bridge = &const_cast<runtime_state *>(state)->d3d12_bridge;
    }
    if (plugins)
    {
        const auto divider = twinmeleon::ui::dual_nr_divider();
        if(divider)divider(runtime,&divider_position,&divider_frame);
    }
    if (d3d12_bridge != nullptr)
    {
        reshade::api::command_queue *queue = runtime->get_command_queue();
        const reshade::api::resource back_buffer = runtime->get_current_back_buffer();
        if (plugins && twinmeleon::downstream_replay::publishing()) {
            twinmeleon::ui::complete_dual_nr_post_effects(runtime);
        }
        const bool borrowed = d3d12_bridge->with_back_buffer(queue, back_buffer,
            [&](ID3D11DeviceContext *context, ID3D11Texture2D *source) {
                if (plugins)
                    complete_dual_at_overlay(runtime, divider_frame, context, source);
                else if (generic)
                    complete_generic_at_overlay(runtime, context, source);
                else
                    complete_capture_at_overlay(runtime, context, source);
                render_display_labels(runtime,context,source);
                return true;
            });
        if (!borrowed)
        {
            std::scoped_lock lock(states_mutex);
            runtime_state *state = find_state(runtime);
            if (state != nullptr)
            {
                state->capture_in_progress = false;
                state->capture_ready_for_publish = false;
                if (state->last_frame_error != "D3D12 ReShade backbuffer bridge unavailable; original game frame preserved.")
                {
                    state->last_frame_error = "D3D12 ReShade backbuffer bridge unavailable; original game frame preserved.";
                    log(reshade::log::level::error, state->last_frame_error);
                }
            }
        }
        return;
    }
    if (plugins)
        complete_dual_at_overlay(runtime, divider_frame);
    else if (generic)
        complete_generic_at_overlay(runtime);
    else
        complete_capture_at_overlay(runtime);
    render_display_labels(runtime);
}

void publish_capture(effect_runtime *runtime)
{
    reshade::api::command_queue *queue = runtime == nullptr ? nullptr : runtime->get_command_queue();
    reshade::api::command_list *command_list = queue == nullptr ? nullptr : queue->get_immediate_command_list();
    ID3D11DeviceContext *context = nullptr;

    std::scoped_lock lock(states_mutex);
    runtime_state *state = find_state(runtime);
    if (state == nullptr || (!state->twinmeleon_enabled && !(state->plugin_mode && state->unified_enabled)))
        return;
    // Spout's SendTexture flushes our D3D11On12 context synchronously. Ignore
    // execute_command_list callbacks caused by this internal publish operation.
    twinmeleon::d3d12_reshade_bridge::internal_command_scope internal_commands(state->d3d12_runtime);
    context = state->d3d12_runtime ? state->d3d12_bridge.context11() :
        (command_list == nullptr ? nullptr : reinterpret_cast<ID3D11DeviceContext *>(command_list->get_native()));

    if (state->capture_in_progress)
    {
        invalidate_frame(*state, "The semantic pre-overlay callback did not complete for the pending frame. The pair was dropped and Full B was preserved.");
        if (state->performance_enabled)
        {
            if (context != nullptr)
                state->performance_monitor.end_frame(context, false);
            else
            {
                state->performance_monitor.reset();
                state->performance_enabled = false;
            }
        }
        state->capture_in_progress = false;
        state->capture_ready_for_publish = false;
        state->frame_source.Reset();
        state->frame_target.Reset();
        if (state->frame_error != state->last_frame_error)
        {
            log(reshade::log::level::warning, state->frame_error);
            state->last_frame_error = state->frame_error;
        }
    }

    if (!state->capture_ready_for_publish)
        return;
    if (context == nullptr)
    {
        state->performance_monitor.reset();
        state->performance_enabled = false;
        state->capture_ready_for_publish = false;
        state->overlay_context = nullptr;
        log(reshade::log::level::error, "The D3D11 immediate context was unavailable at reshade_present; this frame was not published and performance sampling was disabled.");
        return;
    }

    twinmeleon::d3d11_capture_frame capture = state->capture_compositor.frame();
    if ((state->plugin_mode || state->active_timing == capture_timing_mode::generic_d3d12 ||
            state->active_timing == capture_timing_mode::generic_d3d11) &&
        state->capture_compositor.layout() == twinmeleon::capture_layout::follow_player)
    {
        capture.texture = state->generic_audience_texture.Get();
        capture.target = state->generic_audience_target.Get();
        capture.width = state->generic_audience_desc.Width;
        capture.height = state->generic_audience_desc.Height;
        capture.frame_id = state->plugin_mode?state->dual_audience_frame:state->generic_present_events;
    }
    if(state->audience_output_enabled && state->capture_output_enabled)
        if(!render_comparison_labels(runtime,*state,context,capture.target,capture.width,capture.height,true))
            log(reshade::log::level::error,"Comparison label audience-surface draw failed.");
    ImDrawData *draw_data = nullptr;
    if (state->overlay_context != nullptr && state->overlay_context->Viewports.Size > 0 &&
        state->overlay_context->Viewports[0] != nullptr)
        draw_data = &state->overlay_context->Viewports[0]->DrawDataP;

    const bool draw_data_ready = draw_data != nullptr && draw_data->Valid;
    if (state->audience_output_enabled && state->capture_output_enabled &&
        state->audience_include_reshade_ui && state->overlay_renderer_available && draw_data_ready)
    {
        bool rendered = false;
        std::string overlay_failure;
        if (state->d3d12_runtime)
        {
            // In D3D12, ImDrawCmd::GetTexID() contains a ReShade resource-view
            // descriptor, never an ID3D11ShaderResourceView pointer. Only pass
            // views owned by ImGui's live texture set to get_resource_from_view.
            std::vector<std::uint64_t> managed_ids;
            for (const ImDrawList *list : draw_data->CmdLists)
                for (const ImDrawCmd &command : list->CmdBuffer)
                {
                    if (command.UserCallback != nullptr || command.GetTexID() == 0)
                        continue;
                    const auto id = static_cast<std::uint64_t>(command.GetTexID());
                    if (std::find(managed_ids.begin(), managed_ids.end(), id) != managed_ids.end())
                        continue;
                    if(state->unified_assets.owns_view(id) || (state->plugin_mode && twinmeleon::ui::dual_nr_overlay_view(id))) {managed_ids.push_back(id);continue;}
                    const auto &textures = state->overlay_context->PlatformIO.Textures;
                    for (const ImTextureData *texture : textures)
                        if (texture != nullptr && texture->Status == ImTextureStatus_OK &&
                            texture->GetTexID() == id)
                        {
                            managed_ids.push_back(id);
                            break;
                        }
                }
            if (!managed_ids.empty())
                rendered = state->d3d12_bridge.with_overlay_views(runtime->get_device(), managed_ids,
                    overlay_failure,
                    [&](const auto &lookup) {
                        return state->overlay_renderer.render(context, capture.target,
                            capture.width, capture.height, *draw_data,
                            [&](ImTextureID id) -> ID3D11ShaderResourceView * {
                                const auto it = lookup.find(static_cast<std::uint64_t>(id));
                                return it == lookup.end() ? nullptr : it->second;
                            });
                    });
            else
            {
                // An idle overlay may contain no managed texture yet. Leave
                // the option armed so opening the panel can render next frame.
                if (!state->overlay_texture_warning_announced)
                {
                    const auto &textures = state->overlay_context->PlatformIO.Textures;
                    const auto first_id = draw_data->CmdListsCount > 0 &&
                        draw_data->CmdLists[0]->CmdBuffer.Size > 0
                        ? draw_data->CmdLists[0]->CmdBuffer[0].GetTexID() : 0;
                    log(reshade::log::level::warning, "D3D12 overlay has no matching managed texture: commands=" +
                        std::to_string(draw_data->CmdListsCount) +
                        " draw_textures=" + std::to_string(draw_data->Textures == nullptr ? 0 : draw_data->Textures->Size) +
                        " platform_textures=" + std::to_string(textures.Size) +
                        " first_id=" + std::to_string(static_cast<std::uint64_t>(first_id)));
                    state->overlay_texture_warning_announced = true;
                }
                rendered = true;
            }
        }
        else
            rendered = state->overlay_renderer.render(
                context, capture.target, capture.width, capture.height, *draw_data);
        if (!rendered)
        {
            state->overlay_renderer_available = false;
            log(reshade::log::level::error, "Could not resolve or render the ReShade overlay into CaptureCompositor output (" +
                overlay_failure + "); capture continues without overlay until the effect runtime is recreated.");
        }
    }
    if (state->audience_output_enabled && state->capture_output_enabled &&
        state->audience_include_reshade_ui && state->overlay_renderer_available &&
        state->overlay_renderer.last_skipped_callback_count() != 0 &&
        !state->overlay_callback_warning_announced)
    {
        std::ostringstream message;
        message << "Capture overlay skipped " << state->overlay_renderer.last_skipped_callback_count()
                << " custom ImGui draw callback(s); standard ReShade windows, popups, tooltips, OSD and cursor remain captured.";
        log(reshade::log::level::warning, message.str());
        state->overlay_callback_warning_announced = true;
    }

    if (state->performance_enabled)
        state->performance_monitor.after_overlay_compositor(context);

    if (state->audience_output_enabled && state->capture_output_enabled && state->spout_enabled)
    {
        // Spout publishes a complete scene, not a transparent overlay. Apply
        // this only to its owned final texture, after optional UI composition.
        const twinmeleon::pair_render_settings opaque = { twinmeleon::pair_layout::opaque_alpha };
        if (!state->pair_renderer.render(context, capture.target, nullptr, nullptr,
                capture.width, capture.height, opaque))
            log(reshade::log::level::error, "Could not make the final audience frame opaque; this frame was not published.");
        else if (!state->spout_sender.send(capture.texture))
        {
            state->spout_enabled = false;
            reset_audience_sender(*state);
            report_diagnostic(*state, state->diagnostics.sender_initialized(false));
            log(reshade::log::level::error, "Spout2 SendTexture failed; Spout output is disabled until the effect runtime is recreated.");
        }
        else
        {
            if(state->user_screenshot.pending(twinmeleon::screenshot_source::audience) && !state->user_screenshot.pending_audience_lanes())
                state->user_screenshot.capture(context,capture.texture);
            report_diagnostic(*state, state->diagnostics.audience_surface(capture.width, capture.height));
            if(state->plugin_mode && state->d3d12_runtime)
                twinmeleon::ui::generate_dual_nr_audience_frame(runtime,context,capture.texture,
                    state->capture_compositor.layout()==twinmeleon::capture_layout::side_by_side);
            if (!state->spout_announced)
            {
                std::ostringstream message;
                message << "Spout sender active as \"" << state->spout_sender.name() << "\" at "
                        << capture.width << 'x' << capture.height << ".";
                log(reshade::log::level::info, message.str());
                state->spout_announced = true;
            }
        }
    }

    if (state->performance_enabled)
    {
        state->performance_monitor.after_spout(context);
        state->performance_monitor.end_frame(context);
    }
    state->capture_ready_for_publish = false;
    state->overlay_context = nullptr;
}

void on_reshade_present(effect_runtime *runtime)
{
    {
        const twinmeleon::ui::dual_nr_ui_frame source_frame(runtime,twinmeleon::ui::dual_nr_ui_phase::publication);
        if(source_frame) {
            twinmeleon::runtime_cost_probe cost(twinmeleon::runtime_cost_stage::final_present);
            {std::scoped_lock lock(states_mutex);if(auto* state=find_state(runtime))report_native_slots(*state,"reshade-present");}
            publish_capture(runtime);
        }
    }
    // This callback runs after ReShade's overlay and our final publication,
    // so a display screenshot includes the currently visible product panels.
    complete_user_screenshots(runtime);
}

void on_reloaded_effects(effect_runtime *runtime)
{
    std::scoped_lock lock(states_mutex);
    runtime_state *state = find_state(runtime);
    if (state != nullptr && state->active_timing == capture_timing_mode::reshade_interval)
        refresh_capture_backends(runtime, *state);
}

void on_current_preset_changed(effect_runtime *runtime, const char *)
{
    std::scoped_lock lock(states_mutex);
    runtime_state *state = find_state(runtime);
    if (state != nullptr && state->active_timing == capture_timing_mode::reshade_interval)
        refresh_capture_backends(runtime, *state);
}

bool on_overlay_open(
    effect_runtime *runtime,
    bool open,
    reshade::api::input_source source)
{
    std::scoped_lock lock(states_mutex);
    runtime_state *state = find_state(runtime);
    // The parent ReShade panel remains accessible in every comparison source.
    // Host panels are independent overlays, not a reason to cancel its public open event.
    if(state)state->reshade_overlay_visible=open;
    std::ostringstream message;
    message << "Overlay event: open=" << (open ? "true" : "false")
            << ", source=" << static_cast<unsigned int>(source)
            << ", capture_in_progress=" << (state != nullptr && state->capture_in_progress ? "true" : "false")
            << ", next_frame_id=" << (state == nullptr ? 0 : state->next_frame_id) << '.';
    log(reshade::log::level::info, message.str());
    return false;
}

bool on_technique_state_changing(effect_runtime *runtime, reshade::api::effect_technique, bool)
{
    std::scoped_lock lock(states_mutex);
    runtime_state *state = find_state(runtime);
    if (state != nullptr)
    {
        state->capture_selector.request_refresh();
        if (state->capture_in_progress)
            invalidate_frame(*state, "Technique state changed during capture. Full B safe mode is active for this frame.");
    }
    return false;
}

bool on_techniques_reordering(effect_runtime *runtime, std::size_t, reshade::api::effect_technique *)
{
    std::scoped_lock lock(states_mutex);
    runtime_state *state = find_state(runtime);
    if (state != nullptr)
    {
        state->capture_selector.request_refresh();
        if (state->capture_in_progress)
            invalidate_frame(*state, "Technique order changed during capture. Full B safe mode is active for this frame.");
    }
    return false;
}
} // namespace

void twinmeleon::reshade_addon::register_core(HMODULE module)
{
        initialize_runtime_control();
        addon_module = module;
        bool post_effects_startup_enabled = false;
        reshade::get_config_value(nullptr, settings_section, "AudienceGamePostEffects", post_effects_startup_enabled);
        bool audience_startup_enabled = true;
        reshade::get_config_value(nullptr, settings_section, "AudienceOutputEnabled", audience_startup_enabled);
        twinmeleon::game_post_effects_session::start(post_effects_startup_enabled, audience_startup_enabled);
        bool jitter_startup_enabled = false;
        reshade::get_config_value(nullptr, settings_section, "TemporalJitterCompensationEnabled", jitter_startup_enabled);
        twinmeleon::register_d3d12_jitter_observer(jitter_startup_enabled);
        twinmeleon::register_shader_probe();
        reshade::register_event<reshade::addon_event::init_effect_runtime>(on_init_effect_runtime);
        reshade::register_event<reshade::addon_event::destroy_effect_runtime>(on_destroy_effect_runtime);
        reshade::register_event<reshade::addon_event::execute_command_list>(on_execute_command_list);
        // The callbacks are API-specific adapters, not separate discovery
        // policies: D3D11 reports mutable immediate-context state around
        // execution, while D3D12 resolves submitted lists/descriptors.
        // Both feed the shared resource-chain and recurrence primitives.
        reshade::register_event<reshade::addon_event::init_pipeline>(on_d3d11_init_pipeline);
        reshade::register_event<reshade::addon_event::destroy_resource>(on_d3d11_destroy_resource);
        reshade::register_event<reshade::addon_event::map_buffer_region>(on_d3d11_map_buffer);
        reshade::register_event<reshade::addon_event::unmap_buffer_region>(on_d3d11_unmap_buffer);
        reshade::register_event<reshade::addon_event::map_texture_region>(on_d3d11_map_texture);
        reshade::register_event<reshade::addon_event::unmap_texture_region>(on_d3d11_unmap_texture);
        reshade::register_event<reshade::addon_event::push_descriptors>(on_d3d11_event_push_descriptors);
        reshade::register_event<reshade::addon_event::bind_pipeline>(on_d3d11_event_bind_pipeline);
        reshade::register_event<reshade::addon_event::bind_render_targets_and_depth_stencil>(
            on_d3d11_event_bind_render_targets);
        reshade::register_event<reshade::addon_event::bind_stream_output_buffers>(
            on_d3d11_event_bind_stream_outputs);
        reshade::register_event<reshade::addon_event::dispatch>(on_d3d11_event_dispatch);
        reshade::register_event<reshade::addon_event::draw>(on_d3d11_event_draw);
        reshade::register_event<reshade::addon_event::draw_indexed>(on_d3d11_event_draw_indexed);
        reshade::register_event<reshade::addon_event::draw_or_dispatch_indirect>(on_d3d11_event_indirect);
        reshade::register_event<reshade::addon_event::copy_resource>(on_d3d11_event_copy_resource);
        reshade::register_event<reshade::addon_event::copy_buffer_region>(
            on_d3d11_event_copy_buffer_region);
        reshade::register_event<reshade::addon_event::copy_texture_region>(on_d3d11_event_copy_texture_region);
        reshade::register_event<reshade::addon_event::resolve_texture_region>(
            on_d3d11_event_resolve_texture_region);
        reshade::register_event<reshade::addon_event::update_buffer_region_command>(
            on_d3d11_event_update_buffer_region);
        reshade::register_event<reshade::addon_event::update_texture_region_command>(
            on_d3d11_event_update_texture_region);
        reshade::register_event<reshade::addon_event::clear_render_target_view>(
            on_d3d11_event_clear_rtv);
        reshade::register_event<reshade::addon_event::clear_depth_stencil_view>(
            on_d3d11_event_clear_dsv);
        reshade::register_event<reshade::addon_event::clear_unordered_access_view_uint>(
            on_d3d11_event_clear_uav_uint);
        reshade::register_event<reshade::addon_event::clear_unordered_access_view_float>(
            on_d3d11_event_clear_uav_float);
        reshade::register_event<reshade::addon_event::generate_mipmaps>(
            on_d3d11_event_generate_mips);
        reshade::register_event<reshade::addon_event::execute_secondary_command_list>(
            on_d3d11_execute_secondary_command_list);
        reshade::register_event<reshade::addon_event::barrier>(on_d3d12_barrier);
        reshade::register_event<reshade::addon_event::close_command_list>(on_d3d12_close_command_list);
        reshade::register_event<reshade::addon_event::present>(on_addon_present);
        reshade::register_event<reshade::addon_event::reshade_begin_effects>(on_begin_effects);
        reshade::register_event<reshade::addon_event::reshade_overlay>(on_reshade_overlay);
        reshade::register_event<reshade::addon_event::reshade_present>(on_reshade_present);
        reshade::register_event<reshade::addon_event::reshade_reloaded_effects>(on_reloaded_effects);
        reshade::register_event<reshade::addon_event::reshade_set_current_preset_path>(on_current_preset_changed);
        reshade::register_event<reshade::addon_event::reshade_open_overlay>(on_overlay_open);
        reshade::register_event<reshade::addon_event::reshade_set_technique_state>(on_technique_state_changing);
        reshade::register_event<reshade::addon_event::reshade_reorder_techniques>(on_techniques_reordering);
        reshade::register_overlay(nullptr, draw_settings);
}

void twinmeleon::reshade_addon::unregister_core()
{
    runtime_control.reset();
    twinmeleon::unregister_d3d12_jitter_observer();
}
