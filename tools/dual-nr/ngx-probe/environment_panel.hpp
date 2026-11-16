#pragma once
#include "environment.hpp"
#include "environment_usage.hpp"

namespace ngx_environment {
inline std::string ActionError(const std::runtime_error& error,bool chinese) {
    if(dynamic_cast<const SelectionConflict*>(&error))return chinese?"A 路与 B 路必须选择独立的可写环境。":"A and B must use independent writable environments.";
    if(const auto* busy=dynamic_cast<const usage::Conflict*>(&error))return busy->Message(chinese);
    if(dynamic_cast<const usage::InspectionError*>(&error))return chinese?"无法检查插件环境的占用状态，请重试。":"Could not check whether the plugin environment is in use. Please try again.";
    return error.what();
}
struct Panel {
    std::vector<Environment> entries;
    std::string a,b,status;
    bool initialized=false;
    std::array<std::string,2> startup_entry{};
    bool synchronous_startup=false;
    Session Selection(const Session& active) const {return Select(active.workspace,a,b,startup_entry,synchronous_startup);}
    bool SameChoices(const Session& active)const {
        if(active.Id(0)!=a || active.Id(1)!=b || active.synchronous_startup!=synchronous_startup)return false;
        for(const auto& lane:active.lanes) {
            const auto found=std::find_if(entries.begin(),entries.end(),[&](const auto& entry){return entry.id==lane.id;});
            if(found==entries.end() || found->compatibility!=lane.compatibility)return false;
        }
        return true;
    }
    void Refresh(const Session& active) {
        const bool first=!initialized; initialized=true;
        entries=List(active.workspace);
        if(first) {
            a=active.Id(0);b=active.Id(1);startup_entry=active.startup_entry;synchronous_startup=active.synchronous_startup;initialized=true;
        }
    }
    void Combo(const char* name,std::string& selected) {
        const auto found=std::find_if(entries.begin(),entries.end(),[&](const auto& item){return item.id==selected;});
        const auto preview=selected.empty()?"None":found==entries.end()?selected:found->label;
        if(ImGui::BeginCombo(name,preview.c_str())) {
            if(ImGui::Selectable("None",selected.empty())) selected.clear();
            for(const auto& item:entries) {
                const auto reason=item.UnavailableReason();
                ImGui::BeginDisabled(!reason.empty());
                if(ImGui::Selectable((item.label+"##"+item.id).c_str(),selected==item.id)) selected=item.id;
                ImGui::EndDisabled();
                if(!reason.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s",reason.c_str());
            }
            ImGui::EndCombo();
        }
        if(found!=entries.end()) ImGui::TextDisabled("%s | %s | %s",found->id.c_str(),found->graphics_api.c_str(),found->input_interface.c_str());
    }
    void Draw(const Session& active,const std::filesystem::path& config,void(*request)(Session)) {
        if(active.workspace.empty()) { ImGui::TextUnformatted("Configure workspace in the session INI first."); return; }
        try {
            if(!initialized || ImGui::Button("Refresh environments")) { Refresh(active); status.clear(); }
            Combo("Environment A",a); Combo("Environment B",b);
            if(ImGui::Button("Apply selection")) { request(Selection(active)); status="Selection queued for the next retired frame boundary."; }
            ImGui::SameLine();
            if(ImGui::Button("Save session")) { Save(config,Selection(active)); status="Saved for the next game startup."; }
        } catch(const std::runtime_error& error) { status=error.what(); }
        if(!status.empty()) ImGui::TextWrapped("%s",status.c_str());
        ImGui::TextUnformatted("Availability checks files and the entry interface; it does not certify plugin compatibility.");
    }
};
}
