#pragma once
#include "unified_panel.hpp"

namespace twinmeleon::ui {
inline std::string label_utf8(const std::wstring& text) {
    const auto size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);
    if(!size && !text.empty())throw std::runtime_error("System font name UTF-8 conversion failed");
    std::string result(size,'\0');WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),result.data(),size,nullptr,nullptr);return result;
}
inline void draw_label_settings(panel_state& state,panel_widgets& ui) {
    auto& labels=state.labels;
    ui.section(state.chinese?"标签":"Labels");
    bool changed=false;
    const comparison_labels defaults;
    changed|=ui.color_pair_field("label-colors",ui.tr(text::badgeColors),ui.tr(tips::labelColors), labels.text_colors[0].data(),labels.text_colors[1].data(),defaults.text_colors[0].data(),defaults.text_colors[1].data());
    changed|=ui.color_pair_field("label-background",state.chinese?"A/B 背景":"A/B backgrounds",ui.tr(tips::labelBackground), labels.background_colors[0].data(),labels.background_colors[1].data(),defaults.background_colors[0].data(),defaults.background_colors[1].data());
    changed|=ui.value_slider("label-background-opacity",state.chinese?"A/B 背景透明度":"A/B background opacity",ui.tr(tips::labelOpacity), labels.background_opacity,0,1,comparison_labels{}.background_opacity,"%.2f");
    const std::string systemFont=state.chinese?"系统默认":"System default";
    ui.field("label-font",state.chinese?"字体":"Font",ui.tr(tips::font), [&]{
        changed|=ui.font_style_button("font-italic",labels.font_italic,ui.tr(tips::italic), true);ImGui::SameLine();
        changed|=ui.font_style_button("font-bold",labels.font_bold,ui.tr(tips::bold), false);ImGui::SameLine();
        ui.combo("font",labels.font_family==comparison_labels::system_default_font?systemFont:labels.font_family,ui.tr(tips::font), [&]{
        if(ui.choice("system-default",systemFont,ui.tr(tips::font), labels.font_family==comparison_labels::system_default_font)){labels.font_family=comparison_labels::system_default_font;changed=true;ImGui::CloseCurrentPopup();}
        static const auto families=[] {panel_text_rasterizer fonts;std::vector<std::string> values;for(const auto& name:fonts.system_families())values.push_back(label_utf8(name));return values;}();
        for(const auto& name:families)if(ui.choice(name.c_str(),name,ui.tr(tips::font), name==labels.font_family)){labels.font_family=name;changed=true;ImGui::CloseCurrentPopup();}
    });});
    changed|=ui.value_slider("label-font-size",state.chinese?"字体大小":"Font size",ui.tr(tips::fontSize), labels.font_height,0.01F,0.2F,defaults.font_height,"%.1f %%",labels.font_height*100,100);
    changed|=ui.value_slider("label-padding",state.chinese?"内边距":"Padding",ui.tr(tips::padding), labels.padding,0,1,defaults.padding,"%.1f %%",labels.padding*100,100);
    changed|=ui.checkbox("label-separate",state.chinese?"分离垂直水平外边距":"Separate vertical / horizontal margins",ui.tr(tips::separateMargins), labels.separate_margins);
    changed|=ui.value_slider("label-margin-y",state.chinese?(labels.separate_margins?"垂直外边距":"外边距"):(labels.separate_margins?"Vertical margin":"Margin"),ui.tr(tips::marginY), labels.vertical_margin,0,0.4F,defaults.vertical_margin,"%.1f %%",labels.vertical_margin*100,100);
    if(labels.separate_margins)changed|=ui.value_slider("label-margin-x",state.chinese?"水平外边距":"Horizontal margin",ui.tr(tips::marginX), labels.horizontal_margin,0,0.4F,defaults.horizontal_margin,"%.1f %%",labels.horizontal_margin*100,100);
    ui.foldout("label-position",state.chinese?"标签位置":"Label position",ui.tr(tips::labelPosition), [&]{
        const float tableWidth=ImGui::GetContentRegionAvail().x;
        if(!ImGui::BeginTable("positions",3,ImGuiTableFlags_SizingStretchSame))return;
        for(const auto* name:{state.chinese?"布局类型":"Layout type",state.chinese?"水平对齐":"Horizontal alignment",state.chinese?"垂直对齐":"Vertical alignment"}){ImGui::TableNextColumn();ui.centered_label(name);}
        ui.table_heading_rule(tableWidth);
        constexpr text::translated_text rows[]{{"Wipe","滑动分割"},{"Full A","只看 A"},{"Full B","只看 B"},{"Side by side","水平"},{"Stacked","垂直"}};
        constexpr label_layout_group groups[]{label_layout_group::wipe,label_layout_group::full_a,label_layout_group::full_b,label_layout_group::horizontal,label_layout_group::vertical};
        constexpr text::translated_text horizontal[]{{"Left","左"},{"Center","中"},{"Right","右"},{"Near divider","靠近"},{"Far from divider","远离"}};
        constexpr text::translated_text vertical[]{{"Top","上"},{"Center","中"},{"Bottom","下"},{"Near divider","靠近"},{"Far from divider","远离"}};
        for(unsigned row=0;row<5;++row) {
            const auto group=groups[row];
            ImGui::PushID(static_cast<int>(group));ImGui::TableNextRow();ImGui::TableNextColumn();ui.centered_label(state.tr(rows[row]),16);
            for(unsigned axis=0;axis<2;++axis) {
                ImGui::TableNextColumn();auto& selected=axis?labels.alignment[static_cast<unsigned>(group)].vertical:labels.alignment[static_cast<unsigned>(group)].horizontal;
                const auto* names=axis?vertical:horizontal;
                ui.combo(axis?"vertical":"horizontal",state.tr(names[static_cast<unsigned>(selected)]),ui.tr(axis?tips::verticalAlignment:tips::horizontalAlignment), [&]{
                    const unsigned begin=group==label_layout_group::wipe && axis==0?3:0;
                    const unsigned end=(group==label_layout_group::wipe && axis==0)||(group==label_layout_group::horizontal && axis==0)||(group==label_layout_group::vertical && axis==1)?5:3;
                    for(unsigned index=begin;index<end;++index)if(ui.choice(names[index].en,state.tr(names[index]),ui.tr(axis?tips::verticalAlignment:tips::horizontalAlignment), static_cast<unsigned>(selected)==index)) {selected=static_cast<label_alignment>(index);changed=true;ImGui::CloseCurrentPopup();}
                });
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    });
    if(changed)state.config(true);
}
} // namespace twinmeleon::ui
