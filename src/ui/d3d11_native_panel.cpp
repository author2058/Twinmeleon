#include "d3d11_native_panel.hpp"
#include "temporal_alignment_controls.hpp"

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <string>

namespace twinmeleon
{
namespace
{

constexpr unsigned int modifier_ctrl = 1U;
constexpr unsigned int modifier_shift = 2U;
constexpr unsigned int modifier_alt = 4U;

const char *display_mode_name(display_mode mode) noexcept
{
    switch (mode)
    {
    case display_mode::full_b:
        return "Full B";
    case display_mode::full_a:
        return "Full A";
    case display_mode::wipe:
        return "Wipe";
    default:
        return "Full B";
    }
}

bool valid_key(int key) noexcept
{
    return key >= VK_BACK && key <= 0xFE && key != VK_ESCAPE &&
        key != VK_SHIFT && key != VK_LSHIFT && key != VK_RSHIFT &&
        key != VK_CONTROL && key != VK_LCONTROL && key != VK_RCONTROL &&
        key != VK_MENU && key != VK_LMENU && key != VK_RMENU &&
        !(key >= VK_LBUTTON && key <= VK_XBUTTON2);
}

bool draw_hotkey(const char *label, unsigned int &key, unsigned int &modifiers)
{
    bool changed = false;
    ImGui::PushID(label);
    ImGui::TextUnformatted(label);
    ImGui::SameLine(160.0F);
    int key_value = static_cast<int>(key);
    ImGui::SetNextItemWidth(70.0F);
    if (ImGui::InputInt("VK", &key_value, 0, 0) && valid_key(key_value))
    {
        key = static_cast<unsigned int>(key_value);
        changed = true;
    }

    bool control = (modifiers & modifier_ctrl) != 0U;
    bool shift = (modifiers & modifier_shift) != 0U;
    bool alt = (modifiers & modifier_alt) != 0U;
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Ctrl", &control);
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Shift", &shift);
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Alt", &alt);
    modifiers = (control ? modifier_ctrl : 0U) | (shift ? modifier_shift : 0U) | (alt ? modifier_alt : 0U);
    ImGui::PopID();
    return changed;
}

void feed_input(const native_panel_input &input)
{
    ImGuiIO &io = ImGui::GetIO();
    const auto key_down = [&input](int virtual_key) {
        return virtual_key >= 0 && virtual_key < static_cast<int>(input.keys_down.size()) &&
            input.keys_down[static_cast<std::size_t>(virtual_key)];
    };
    const auto add_key = [&io, &key_down](ImGuiKey key, int virtual_key) {
        io.AddKeyEvent(key, key_down(virtual_key));
    };

    io.AddFocusEvent(input.focused);
    const bool control = key_down(VK_CONTROL) || key_down(VK_LCONTROL) || key_down(VK_RCONTROL);
    const bool shift = key_down(VK_SHIFT) || key_down(VK_LSHIFT) || key_down(VK_RSHIFT);
    const bool alt = key_down(VK_MENU) || key_down(VK_LMENU) || key_down(VK_RMENU);
    io.AddKeyEvent(ImGuiMod_Ctrl, control);
    io.AddKeyEvent(ImGuiMod_Shift, shift);
    io.AddKeyEvent(ImGuiMod_Alt, alt);
    io.AddKeyEvent(ImGuiMod_Super, false);
    add_key(ImGuiKey_LeftCtrl, VK_LCONTROL);
    add_key(ImGuiKey_RightCtrl, VK_RCONTROL);
    add_key(ImGuiKey_LeftShift, VK_LSHIFT);
    add_key(ImGuiKey_RightShift, VK_RSHIFT);
    add_key(ImGuiKey_LeftAlt, VK_LMENU);
    add_key(ImGuiKey_RightAlt, VK_RMENU);

    if (input.focused)
        io.AddMousePosEvent(static_cast<float>(input.mouse_x), static_cast<float>(input.mouse_y));
    else
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    for (std::size_t index = 0; index < input.mouse_buttons_down.size(); ++index)
        io.AddMouseButtonEvent(static_cast<int>(index), input.mouse_buttons_down[index]);
    if (input.mouse_wheel != 0.0F)
        io.AddMouseWheelEvent(0.0F, input.mouse_wheel);

    add_key(ImGuiKey_Tab, VK_TAB);
    add_key(ImGuiKey_LeftArrow, VK_LEFT);
    add_key(ImGuiKey_RightArrow, VK_RIGHT);
    add_key(ImGuiKey_UpArrow, VK_UP);
    add_key(ImGuiKey_DownArrow, VK_DOWN);
    add_key(ImGuiKey_PageUp, VK_PRIOR);
    add_key(ImGuiKey_PageDown, VK_NEXT);
    add_key(ImGuiKey_Home, VK_HOME);
    add_key(ImGuiKey_End, VK_END);
    add_key(ImGuiKey_Insert, VK_INSERT);
    add_key(ImGuiKey_Delete, VK_DELETE);
    add_key(ImGuiKey_Backspace, VK_BACK);
    add_key(ImGuiKey_Space, VK_SPACE);
    add_key(ImGuiKey_Enter, VK_RETURN);
    add_key(ImGuiKey_Escape, VK_ESCAPE);
    for (int virtual_key = 'A'; virtual_key <= 'Z'; ++virtual_key)
        io.AddKeyEvent(static_cast<ImGuiKey>(ImGuiKey_A + virtual_key - 'A'), key_down(virtual_key));
    for (int virtual_key = '0'; virtual_key <= '9'; ++virtual_key)
        io.AddKeyEvent(static_cast<ImGuiKey>(ImGuiKey_0 + virtual_key - '0'), key_down(virtual_key));
    for (int virtual_key = VK_F1; virtual_key <= VK_F24; ++virtual_key)
        io.AddKeyEvent(static_cast<ImGuiKey>(ImGuiKey_F1 + virtual_key - VK_F1), key_down(virtual_key));
    const std::size_t text_count = std::min<std::size_t>(input.text_count, input.text.size());
    for (std::size_t index = 0; index < text_count; ++index)
        io.AddInputCharacterUTF16(input.text[index]);
}
}

d3d11_native_panel::~d3d11_native_panel()
{
    reset();
}

bool d3d11_native_panel::initialize(ID3D11Device *device, ID3D11DeviceContext *context, HWND window)
{
    if (device == nullptr || context == nullptr || window == nullptr)
        return false;
    if (device_.Get() == device && context_.Get() == context && window_ == window && imgui_context_ != nullptr)
        return true;

    const bool requested_visible = visible_;
    reset();
    visible_ = requested_visible;
    IMGUI_CHECKVERSION();
    ImGuiContext *imgui_context = ImGui::CreateContext();
    if (imgui_context == nullptr)
        return false;
    imgui_context_ = imgui_context;
    ImGui::SetCurrentContext(imgui_context);
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().LogFilename = nullptr;
    ImGui::GetIO().MouseDrawCursor = false;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    ImGui::StyleColorsDark();

    if (!ImGui_ImplWin32_Init(window))
    {
        reset();
        return false;
    }
    platform_initialized_ = true;
    if (!ImGui_ImplDX11_Init(device, context))
    {
        reset();
        return false;
    }
    renderer_initialized_ = true;

    device_ = device;
    context_ = context;
    window_ = window;
    return true;
}

native_panel_result d3d11_native_panel::render(
    ID3D11Texture2D *back_buffer,
    native_panel_values &values,
    const native_panel_input &input)
{
    native_panel_result result;
    if (!visible_ || imgui_context_ == nullptr || !ensure_target(back_buffer))
        return result;

    ImGui::SetCurrentContext(static_cast<ImGuiContext *>(imgui_context_));
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    feed_input(input);
    ImGui::NewFrame();

    ImGui::SetNextWindowSize(ImVec2(520.0F, 0.0F), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Twinmeleon", &visible_, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextDisabled("Backend: Twinmeleon Native / PreDownstreamPair");
        if (ImGui::Checkbox("Write comparison to game output", &values.player_writeback_enabled))
            result.settings_changed = true;
        ImGui::TextDisabled("Off keeps discovery, A/B capture and this panel active without replacing game pixels.");
        bool audience_enabled = values.audience_output_enabled;
        if (ImGui::Checkbox("Enable audience output", &audience_enabled))
        {
            values.audience_output_enabled = audience_enabled;
            result.settings_changed = true;
            result.audience_output_changed = true;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("Spout: Twinmeleon.Audience");

        ImGui::BeginDisabled(!values.audience_output_enabled);
        if (ImGui::Checkbox("Include Twinmeleon UI in audience output", &values.audience_include_host_ui))
            result.settings_changed = true;
        ImGui::EndDisabled();
        ImGui::TextDisabled("Audience game content mirrors the player; independent A/B layouts are unavailable.");

        if (ImGui::BeginCombo("Player layout", display_mode_name(values.player_mode)))
        {
            constexpr display_mode modes[] = { display_mode::full_b, display_mode::full_a, display_mode::wipe };
            for (const display_mode mode : modes)
            {
                if (ImGui::Selectable(display_mode_name(mode), mode == values.player_mode))
                {
                    values.player_mode = mode;
                    result.settings_changed = true;
                    result.player_composition_changed = true;
                }
            }
            ImGui::EndCombo();
        }

        if (ImGui::Checkbox("Show divider in Wipe", &values.divider_enabled))
        {
            result.settings_changed = true;
            result.player_composition_changed = true;
        }
        if (draw_temporal_alignment_controls(values.jitter_compensation))
        {
            result.settings_changed = true;
            result.player_composition_changed = true;
        }
        float wipe_percent = values.wipe_position * 100.0F;
        if (ImGui::SliderFloat("Wipe position", &wipe_percent, 0.0F, 100.0F, "%.1f%%"))
        {
            values.wipe_position = std::clamp(wipe_percent / 100.0F, 0.0F, 1.0F);
            values.player_mode = display_mode::wipe;
            result.settings_changed = true;
            result.player_composition_changed = true;
        }
        if (ImGui::SliderFloat("Wipe acceleration", &values.wipe_acceleration_seconds, 0.0F, 5.0F, "%.2f s"))
            result.settings_changed = true;
        if (ImGui::SliderFloat("Wipe maximum speed", &values.wipe_maximum_speed_percent_per_second, 1.0F, 500.0F, "%.0f%% / s"))
            result.settings_changed = true;

        ImGui::SeparatorText("Effect discovery");
        ImGui::TextDisabled("Set the target effect, then capture all command lists across three frames.");
        ImGui::TextDisabled("Writing runs in the background; wait for Saved before changing the effect.");
        ImGui::BeginDisabled(!values.discovery_capture_available);
        if (ImGui::Button("Capture effect OFF"))
            result.capture_effect_off_requested = true;
        ImGui::SameLine();
        if (ImGui::Button("Capture effect ON"))
            result.capture_effect_on_requested = true;
        ImGui::EndDisabled();
        ImGui::Text("Trace status: %s", values.discovery_status != nullptr ? values.discovery_status : "Unknown");
        if (values.discovery_sweep_active)
        {
            ImGui::TextDisabled(
                "Capture frame %u/%u; lists seen in frame %u",
                values.discovery_sweep_repetition + 1,
                values.discovery_sweep_repetition_count,
                values.discovery_sweep_ordinal);
            ImGui::TextDisabled("Lists recorded/submitted/written: %u/%u/%u",
                values.discovery_lists_recorded, values.discovery_lists_submitted,
                values.discovery_lists_written);
        }
        else if (values.discovery_action_count > 0)
            ImGui::TextDisabled("Recorded actions: %u", values.discovery_action_count);

        ImGui::BeginDisabled(!values.troubleshoot_available);
        if (ImGui::Button("Troubleshoot"))
            result.troubleshoot_requested = true;
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled(
            "%s", values.troubleshoot_status != nullptr ? values.troubleshoot_status : "Unknown");

        ImGui::SeparatorText("Runtime Resolver preview");
        if (values.runtime_candidate_count == 0)
        {
            ImGui::TextDisabled("No previewable candidate bundle is loaded.");
        }
        else if (values.anchor_preview && values.anchor_resource_count != 0)
        {
            const int last_action = static_cast<int>(values.anchor_action_count) - 1;
            const int last_resource = static_cast<int>(values.anchor_resource_count) - 1;
            int a = std::clamp(values.anchor_a_index, 0, last_action);
            int b = std::clamp(values.anchor_b_index, a, last_action);
            int resource = std::clamp(values.anchor_resource_index, 0, last_resource);
            if (ImGui::SliderInt("A: before action", &a, 0, last_action))
            {
                b = std::max(b, a);
                result.anchor_pair_changed = true;
            }
            if (ImGui::SliderInt("B: after action", &b, 0, last_action))
            {
                a = std::min(a, b);
                result.anchor_pair_changed = true;
            }
            int last_eligible_resource = -1;
            for (std::uint32_t index = 0; index < values.anchor_resource_count; ++index)
            {
                if (values.anchor_actions[index] <= static_cast<std::uint32_t>(a))
                    last_eligible_resource = static_cast<int>(index);
            }
            if (last_eligible_resource >= 0)
            {
                if (resource > last_eligible_resource)
                {
                    resource = last_eligible_resource;
                    result.anchor_pair_changed = true;
                }
                if (ImGui::SliderInt("A/B source", &resource, 0, last_eligible_resource))
                    result.anchor_pair_changed = true;
            }
            if (ImGui::Button("Apply current A/B preview"))
                result.anchor_pair_changed = true;
            if (result.anchor_pair_changed)
            {
                result.anchor_a_index = static_cast<std::uint32_t>(a);
                result.anchor_b_index = static_cast<std::uint32_t>(b);
                result.anchor_resource_index = static_cast<std::uint32_t>(resource);
            }
            ImGui::TextDisabled(
                "%u action boundaries; %u resource anchors. A before %d; B after %d; both use resource at action %u.",
                values.anchor_action_count, values.anchor_resource_count,
                a, b, values.anchor_actions[resource]);
            ImGui::TextDisabled("Changes apply after 0.5 s without further movement.");
            if (values.anchor_stable_candidate != UINT32_MAX)
            {
                if (ImGui::Button("Use verified independent boundaries"))
                {
                    result.runtime_candidate_requested = true;
                    result.runtime_candidate_index = values.anchor_stable_candidate;
                }
                ImGui::SameLine();
                ImGui::TextDisabled("%s",
                    values.runtime_selected_candidate == values.anchor_stable_candidate
                        ? "Active" : "Manual preview active");
            }
            if (values.anchor_preview_status != nullptr && values.anchor_preview_status[0] != '\0')
                ImGui::TextWrapped("%s", values.anchor_preview_status);
        }
        else
        {
            ImGui::TextDisabled(
                "%u previewable candidates; selecting one restarts matching without restarting the game.",
                values.runtime_candidate_count);
            if (ImGui::BeginListBox("Candidate", ImVec2(-FLT_MIN, 110.0F)))
            {
                for (std::uint32_t index = 0; index < values.runtime_candidate_count; ++index)
                {
                    const native_panel_runtime_candidate &candidate =
                        values.runtime_candidates[index];
                    const bool selected = index == values.runtime_selected_candidate;
                    ImGui::PushID(static_cast<int>(index));
                    char label[192] = {};
                    std::snprintf(
                        label,
                        sizeof(label),
                        "%u. template %u, observed %u  %s",
                        index + 1,
                        candidate.score,
                        candidate.observed_score,
                        candidate.candidate_id != nullptr ? candidate.candidate_id : "unnamed");
                    if (ImGui::Selectable(label, selected))
                    {
                        result.runtime_candidate_requested = true;
                        result.runtime_candidate_index = index;
                    }
                    if (selected)
                        ImGui::SetItemDefaultFocus();
                    ImGui::PopID();
                }
                ImGui::EndListBox();
            }
            if (values.runtime_selected_candidate < values.runtime_candidate_count)
            {
                const native_panel_runtime_candidate &selected =
                    values.runtime_candidates[values.runtime_selected_candidate];
                ImGui::TextDisabled(
                    "Coverage: %s",
                    selected.validation_coverage != nullptr
                        ? selected.validation_coverage
                        : "unspecified");
                if (ImGui::Button("Confirm and save derived preset"))
                    result.runtime_candidate_save_requested = true;
            }
            else
            {
                ImGui::TextDisabled("No candidate is active yet; automatic best-effort selection is observing.");
            }
            if (values.runtime_candidate_save_status != nullptr &&
                values.runtime_candidate_save_status[0] != '\0')
            {
                ImGui::TextWrapped("%s", values.runtime_candidate_save_status);
            }
        }

        if (ImGui::Checkbox("Enable action hotkeys", &values.hotkeys_enabled))
            result.settings_changed = true;
        result.settings_changed |= draw_hotkey("Twinmeleon panel", values.panel_key, values.panel_modifiers);
        result.settings_changed |= draw_hotkey("Player layout", values.player_layout_key, values.player_layout_modifiers);
        result.settings_changed |= draw_hotkey("Wipe left", values.wipe_left_key, values.wipe_left_modifiers);
        result.settings_changed |= draw_hotkey("Wipe right", values.wipe_right_key, values.wipe_right_modifiers);
        ImGui::TextDisabled("Virtual-key values follow the Windows VK_* table. Output-layout key 8 remains reserved and unsupported here.");
    }
    ImGui::End();

    ImGui::Render();
    ID3D11RenderTargetView *target = target_.Get();
    context_->OMSetRenderTargets(1, &target, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    return result;
}

void d3d11_native_panel::release_target() noexcept
{
    target_.Reset();
    back_buffer_.Reset();
}

void d3d11_native_panel::reset() noexcept
{
    if (imgui_context_ != nullptr)
    {
        ImGui::SetCurrentContext(static_cast<ImGuiContext *>(imgui_context_));
        if (renderer_initialized_)
            ImGui_ImplDX11_Shutdown();
        if (platform_initialized_)
            ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(static_cast<ImGuiContext *>(imgui_context_));
    }

    target_.Reset();
    back_buffer_.Reset();
    context_.Reset();
    device_.Reset();
    imgui_context_ = nullptr;
    platform_initialized_ = false;
    renderer_initialized_ = false;
    window_ = nullptr;
    visible_ = false;
}

bool d3d11_native_panel::visible() const noexcept
{
    return visible_;
}

void d3d11_native_panel::set_visible(bool visible) noexcept
{
    visible_ = visible;
}

bool d3d11_native_panel::ensure_target(ID3D11Texture2D *back_buffer)
{
    if (back_buffer == nullptr || device_ == nullptr)
        return false;
    if (back_buffer_.Get() == back_buffer && target_ != nullptr)
        return true;

    target_.Reset();
    back_buffer_ = back_buffer;
    return SUCCEEDED(device_->CreateRenderTargetView(back_buffer, nullptr, &target_));
}
}
