#pragma once
#include "unified_panel.hpp"

namespace twinmeleon::ui {
// An empty cancel label selects the one-button acknowledgement form.
struct confirmation_dialog {
    enum class result { none,accepted,cancelled };
    std::string title,message,details,accept,cancel;
    bool requested=false,visible=false;
    void open(std::string heading,std::string body,std::string okay,std::string dismiss={},std::string explanation={}) {
        title=std::move(heading);message=std::move(body);details=std::move(explanation);accept=std::move(okay);cancel=std::move(dismiss);requested=true;
    }
    result draw(panel_widgets& ui) {
        ImGui::PushID(this);if(requested){ImGui::OpenPopup("confirmation");requested=false;}
        const auto screen=ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(screen.x/2,screen.y/2),ImGuiCond_Appearing,ImVec2(0.5F,0.5F));
        ImGui::SetNextWindowSize(ImVec2(std::min(440.0F,screen.x-24),0),ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(20,20));ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,panel_widgets::window_radius);
        ImGui::PushStyleColor(ImGuiCol_PopupBg,panel_background());ImGui::PushStyleColor(ImGuiCol_Border,panel_border());
        result selected=result::none;visible=false;
        if(ImGui::BeginPopupModal("confirmation",nullptr,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_AlwaysAutoResize)) {
            visible=true;
            ui.label(title,IM_COL32(242,244,248,255),20);ImGui::Spacing();ui.wrapped_text(message);
            if(!details.empty())ui.help(details);ImGui::Spacing();
            const float width=(ImGui::GetContentRegionAvail().x-(cancel.empty()?0:ImGui::GetStyle().ItemSpacing.x))/(cancel.empty()?1:2);
            if(ui.button("accept",accept,ui.tr(tips::confirm), ImVec2(width,panel_widgets::control_height),true))selected=result::accepted;
            if(!cancel.empty()){ImGui::SameLine();if(ui.button("cancel",cancel,ui.tr(tips::cancel), ImVec2(width,panel_widgets::control_height)))selected=result::cancelled;}
            if(ImGui::IsKeyPressed(ImGuiKey_Escape))selected=result::cancelled;
            if(selected!=result::none)ImGui::CloseCurrentPopup();ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);ImGui::PopStyleVar(2);ImGui::PopID();return selected;
    }
};
}
