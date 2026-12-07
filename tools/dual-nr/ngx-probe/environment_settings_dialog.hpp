#pragma once
#include "environment.hpp"
#include "../../../src/ui/unified_panel.hpp"

namespace ngx_environment {
struct SettingsDialog {
    std::string id,label;
    Compatibility draft;
    bool requested=false,visible=false;
    void Open(std::string environment_id,std::string environment_label,Compatibility saved) {
        id=std::move(environment_id);label=std::move(environment_label);draft=saved;requested=true;
    }
    bool Draw(twinmeleon::ui::panel_widgets& ui,const std::optional<Compatibility>& running) {
        using namespace twinmeleon::ui;
        ImGui::PushID(this);
        if(requested){ImGui::OpenPopup("environment-settings");requested=false;}
        const auto screen=ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(screen.x/2,screen.y/2),ImGuiCond_Appearing,ImVec2(0.5F,0.5F));
        ImGui::SetNextWindowSize(ImVec2(std::min(460.0F,screen.x-24),0),ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(20,20));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,panel_widgets::window_radius);
        ImGui::PushStyleColor(ImGuiCol_PopupBg,panel_background());ImGui::PushStyleColor(ImGuiCol_Border,panel_border());
        bool save=false;visible=false;
        if(ImGui::BeginPopupModal("environment-settings",nullptr,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_AlwaysAutoResize)) {
            visible=true;
            ui.label(std::string(ui.tr(text::environmentSettings))+" · "+label,IM_COL32(242,244,248,255),20);
            ImGui::Spacing();ui.section(ui.tr(text::compatibility));
            constexpr text::translated_text policies[]{text::replayAuto,text::replayAlways,text::replayNever};
            constexpr text::translated_text policy_hints[]{tips::ngxReplayAuto,tips::ngxReplayAlways,tips::ngxReplayNever};
            ui.field("replay-field",ui.tr(text::ngxReplay),ui.tr(text::replayHelp), [&]{ui.combo("replay",ui.tr(policies[static_cast<unsigned>(draft.replay)]),ui.tr(policy_hints[static_cast<unsigned>(draft.replay)]), [&]{
                for(unsigned i=0;i<3;++i) {
                    ImGui::PushID(static_cast<int>(i));
                    if(ui.choice("value",ui.tr(policies[i]),ui.tr(policy_hints[i]), static_cast<unsigned>(draft.replay)==i)){draft.replay=static_cast<ngx_replay::Policy>(i);ImGui::CloseCurrentPopup();}
                    ImGui::PopID();
                }
            });},running && running->replay!=draft.replay);
            ui.checkbox("native-object-query",ui.tr(text::nativeObjectQuery),ui.tr(tips::nativeObjectQuery),draft.native_object_query,
                running && running->native_object_query!=draft.native_object_query);
            ImGui::Spacing();ui.help(ui.tr(text::environmentSettingsHelp));ImGui::Spacing();
            if(running && *running!=draft)ui.help(ui.tr(text::environmentSettingsPending),true);
            const float width=(ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)/2;
            save=ui.button("save",ui.tr(text::saveEnvironmentSettings),ui.tr(twinmeleon::ui::tips::saveEnvironment), ImVec2(width,panel_widgets::control_height),true);
            ImGui::SameLine();const bool cancel=ui.button("cancel",ui.tr(text::cancelEnvironmentSettings),ui.tr(twinmeleon::ui::tips::cancel), ImVec2(width,panel_widgets::control_height));
            if(save || cancel || ImGui::IsKeyPressed(ImGuiKey_Escape))ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);ImGui::PopStyleVar(2);ImGui::PopID();return save;
    }
};
}
