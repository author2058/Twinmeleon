#pragma once

#include "../compositor/compositor_types.hpp"
#include <imgui.h>

namespace twinmeleon
{
// Shared by the ReShade panel and the retained Native diagnostic panel.
// Persistence and application to a capture provider belong to the host.
inline bool draw_temporal_alignment_controls(temporal_jitter_compensation_mode &selected)
{
    bool changed = false;
    if (ImGui::BeginCombo("A temporal jitter compensation", temporal_jitter_compensation_name(selected)))
    {
        for (const auto mode : temporal_jitter_modes)
            if (ImGui::Selectable(temporal_jitter_compensation_name(mode), mode == selected))
            {
                selected = mode;
                changed = true;
            }
        ImGui::EndCombo();
    }
    ImGui::TextDisabled("One GPU A alignment per pair, shared by display and audience.");
    ImGui::TextDisabled("Zero disables compensation; other modes override X/Y signs.");
    return changed;
}
} // namespace twinmeleon
