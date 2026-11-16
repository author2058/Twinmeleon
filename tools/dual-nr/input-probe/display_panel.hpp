#pragma once
#include "display_control.hpp"
#include <imgui.h>
#include <donut/core/log.h>

namespace input_probe {
// Drawn by the Sample's existing UI pass, after its one scene/display pipeline.
inline bool DrawDisplayPanel(int width) {
    const auto producer = GetModuleHandleW(L"Twinmeleon.InputProducer.asi");
    if (!producer) return false;
    const auto query = reinterpret_cast<QueryDisplay>(GetProcAddress(producer, "TwinmeleonDualNrQueryDisplay"));
    const auto set = reinterpret_cast<SetDisplay>(GetProcAddress(producer, "TwinmeleonDualNrSetDisplay"));
    DisplayControl state;
    const bool available = query && set && query(&state);
    // The existing GLFW backend uses legacy KeyMap/KeysDown. F7 has native index 296.
    auto& io = ImGui::GetIO();
    io.KeyMap[ImGuiKey_F7] = 296;
    static bool visible = true;
    if (ImGui::IsKeyPressed(ImGuiKey_F7, false)) visible = !visible;
    static int observed_visibility = -1;
    if (observed_visibility != static_cast<int>(visible)) {
        observed_visibility = visible;
        donut::log::info("dual_nr_panel_visible visible=%d source_frame=%llu\n", observed_visibility, static_cast<unsigned long long>(state.frame));
    }
    if (!visible) return false;
    ImGui::SetNextWindowPos(ImVec2(static_cast<float>(width) - 20.0F, 20.0F), ImGuiCond_FirstUseEver, ImVec2(1.0F, 0.0F));
    ImGui::Begin("Twinmeleon Dual NR", &visible, ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::TextUnformatted("F7: show / hide panel");
    if (!available) {
        ImGui::TextUnformatted("Dual NR display unavailable; check producer log.");
    } else {
        const char* pairs[] = {"Plugin A / Plugin B", "Original / Plugin A", "Original / Plugin B"};
        int pair = static_cast<int>(state.pair), mode = static_cast<int>(state.mode);
        bool changed = ImGui::Combo("Compare", &pair, pairs, 3);
        changed |= ImGui::RadioButton("Full A", &mode, 1);
        ImGui::SameLine(); changed |= ImGui::RadioButton("Full B", &mode, 0);
        ImGui::SameLine(); changed |= ImGui::RadioButton("Wipe", &mode, 2);
        changed |= ImGui::SliderFloat("Wipe position", &state.wipe, 0.0F, 1.0F, "%.3f");
        if (ImGui::Button("Center")) { state.wipe = 0.5F; changed = true; }
        if (changed && !set(static_cast<unsigned>(pair), static_cast<unsigned>(mode), state.wipe))
            ImGui::TextUnformatted("Display change rejected; check producer state.");
        ImGui::Separator();
        ImGui::Text("A: %s", state.a_label);
        ImGui::Text("B: %s", state.b_label);
        ImGui::Text("Source frame: %llu", static_cast<unsigned long long>(state.frame));
        const auto query_ui = reinterpret_cast<QueryNativeUi>(GetProcAddress(producer, "TwinmeleonDualNrQueryNativeUi"));
        const auto top_ui = reinterpret_cast<SetNativeUiTop>(GetProcAddress(producer, "TwinmeleonDualNrSetNativeUiTop"));
        NativeUiSurfaces ui;
        if (query_ui && top_ui && query_ui(&ui)) {
            ImGui::Separator();
            ImGui::Text("Front native layer: %s", ui.top_lane == 0 ? "A" : "B");
            if (ImGui::Button("Bring A forward")) top_ui(0);
            if (ImGui::Button("Bring B forward")) top_ui(1);
            ImGui::TextUnformatted("Native shortcuts: plugin configuration");
            ImGui::Text("Native widget input: %s", ui.input_lane < 0 ? "none" : (ui.input_lane == 0 ? "A" : "B"));
        }
    }
    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) || ImGui::IsAnyItemActive();
    ImGui::End();
    return hovered;
}
}
