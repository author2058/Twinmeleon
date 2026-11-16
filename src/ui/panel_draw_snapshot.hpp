#pragma once
#include <imgui.h>
#include <imgui_internal.h>
#include <cstring>
#include <vector>
#include "panel_input.hpp"

namespace twinmeleon::ui {
// Reuse the last completed management-panel geometry on a physical FG callback
// which cannot update source state. Buffers retain capacity. Only this panel's
// own window tree and open popups are visited; other add-ons are not captured.
class panel_draw_snapshot {
    std::vector<ImDrawVert> vertices_;
    std::vector<ImDrawIdx> indices_;
    std::vector<ImDrawCmd> commands_;
    std::vector<ImGuiWindow*> windows_;
    ImGuiWindow* root_=nullptr;
    void append(ImGuiWindow* window) {
        if(!window || !window->Active || window->Hidden)return;
        windows_.push_back(window);
        const auto& draw=*window->DrawList;
        const auto vertex_base=static_cast<unsigned>(vertices_.size());
        const auto index_base=static_cast<unsigned>(indices_.size());
        if(draw.VtxBuffer.Size)vertices_.insert(vertices_.end(),draw.VtxBuffer.begin(),draw.VtxBuffer.end());
        if(draw.IdxBuffer.Size)indices_.insert(indices_.end(),draw.IdxBuffer.begin(),draw.IdxBuffer.end());
        for(auto command:draw.CmdBuffer)if(command.ElemCount || command.UserCallback) {
            command.VtxOffset+=vertex_base;command.IdxOffset+=index_base;
            commands_.push_back(command);
        }
        for(auto* child:window->DC.ChildWindows)append(child);
    }
public:
    void set_root(ImGuiWindow* window) {root_=panel_window_owner(window);}
    void capture(bool visible) {
        vertices_.clear();indices_.clear();commands_.clear();windows_.clear();
        if(!visible){root_=nullptr;return;}
        append(root_);
        for(const auto& popup:ImGui::GetIO().Ctx->OpenPopupStack)
            if(popup.Window && panel_window_owner(popup.Window)==root_)append(popup.Window);
    }
    void replay(ImDrawList& draw,panel_input_lifecycle& input) const {
        if(commands_.empty())return;
        input.cached(windows_);
        for(auto* window:windows_)window->DrawList->CmdBuffer.clear();
        const auto vertex_base=static_cast<unsigned>(draw.VtxBuffer.Size);
        const auto index_base=static_cast<unsigned>(draw.IdxBuffer.Size);
        while(!draw.CmdBuffer.empty() && !draw.CmdBuffer.back().ElemCount && !draw.CmdBuffer.back().UserCallback)draw.CmdBuffer.pop_back();
        draw.VtxBuffer.resize(draw.VtxBuffer.Size+static_cast<int>(vertices_.size()));
        draw.IdxBuffer.resize(draw.IdxBuffer.Size+static_cast<int>(indices_.size()));
        std::memcpy(draw.VtxBuffer.Data+vertex_base,vertices_.data(),vertices_.size()*sizeof(ImDrawVert));
        std::memcpy(draw.IdxBuffer.Data+index_base,indices_.data(),indices_.size()*sizeof(ImDrawIdx));
        for(auto command:commands_) {
            command.VtxOffset+=vertex_base;command.IdxOffset+=index_base;
            draw.CmdBuffer.push_back(command);
        }
        draw._VtxWritePtr=draw.VtxBuffer.end();draw._IdxWritePtr=draw.IdxBuffer.end();
        draw._CmdHeader.VtxOffset=static_cast<unsigned>(draw.VtxBuffer.Size);
        draw._VtxCurrentIdx=0;draw.AddDrawCmd();
    }
};
}
