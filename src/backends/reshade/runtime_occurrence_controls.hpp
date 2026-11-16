#pragma once
#include "../../discovery/runtime_occurrence_resolver.hpp"
#include "../../ui/unified_panel.hpp"
#include <cstdio>

namespace twinmeleon {
// Candidate ordering and selection semantics stay common to both APIs.
inline bool draw_runtime_occurrences(const runtime_occurrence_snapshot& snapshot,
    std::uint32_t& selection,ui::panel_widgets& controls)
{
    bool changed=false;
    controls.foldout("live-boundaries",controls.tr({"Live boundary candidates","现场候选边界"}),controls.tr(ui::tips::liveCandidates),[&]{
        if(snapshot.discovering)controls.help(std::string(controls.tr({"Scanning complete boundaries; retained: ","正在搜索完整边界，已保留："}))+std::to_string(snapshot.count));
        else controls.help("#"+std::to_string(snapshot.selected.ordinal+1)+": "+std::to_string(snapshot.selected.boundary_score)+(snapshot.manual?" (manual)":" (automatic)"));
        if(controls.button("rescan",controls.tr({"Rescan / automatic","重新搜索／自动"}),controls.tr(ui::tips::rescan))) {
            selection=runtime_occurrence_resolver::no_ordinal;changed=true;
        }
        std::array<std::uint32_t,runtime_occurrence_snapshot::capacity> order{};
        for(std::uint32_t i=0;i<snapshot.count;++i)order[i]=i;
        std::sort(order.begin(),order.begin()+snapshot.count,[&](auto left,auto right){
            const auto& a=snapshot.probes[left];const auto& b=snapshot.probes[right];
            return runtime_completed_candidate_wins({a.boundary_score,100},a.ordinal,{b.boundary_score,100},b.ordinal);
        });
        for(std::uint32_t row=0;row<snapshot.count;++row) {
            const auto index=order[row];const auto& probe=snapshot.probes[index];
            const bool active=!snapshot.discovering && probe.ordinal==snapshot.selected.ordinal;
            char label[192]{};
            std::snprintf(label,sizeof(label),"#%u: %u, A %llux%u -> B %llux%u%s",probe.ordinal+1,probe.boundary_score,
                static_cast<unsigned long long>(probe.a_width),probe.a_height,static_cast<unsigned long long>(probe.b_width),probe.b_height,active?" (active)":"");
            ImGui::PushID(static_cast<int>(index));
            if(controls.button("boundary",label,controls.tr(ui::tips::selectBoundary),ImVec2(0,ui::panel_widgets::control_height),active) && (!active||!snapshot.manual)) {selection=index;changed=true;}
            ImGui::PopID();
        }
        controls.attached_help(controls.tr({"Indices belong to this session; changes preview on the next execution.","序号仅属于当前会话，选择后在下一次执行时预览。"}));
    });
    return changed;
}
}
