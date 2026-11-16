#pragma once
#include <imgui.h>
#include <imgui_internal.h>
#include <span>

namespace twinmeleon::ui {
inline ImGuiWindow* panel_window_owner(ImGuiWindow* window) {
    if(!window)return nullptr;
    window=window->RootWindow;
    while((window->Flags&ImGuiWindowFlags_Popup) && window->ParentWindow)window=window->ParentWindow->RootWindow;
    return window;
}
class panel_input_lifecycle {
    ImGuiWindow* root_=nullptr;
    ImGuiID active_=0;
    unsigned released_=0;
    static void retire_mouse_owner(ImGuiContext& g) {
        // ReShade exports no SetActiveID call. Keep the pinned GUI's deactivation contract here.
        auto& deactivated=g.DeactivatedItemData;
        deactivated.ID=g.ActiveId;
        deactivated.ElapseFrame=g.LastItemData.ID==g.ActiveId?g.FrameCount:g.FrameCount+1;
        deactivated.HasBeenEditedBefore=g.ActiveIdHasBeenEditedBefore;
        deactivated.IsAlive=g.ActiveIdIsAlive==g.ActiveId;
        g.ActiveId=0;g.ActiveIdWindow=nullptr;g.ActiveIdIsJustActivated=true;g.ActiveIdTimer=0;
        g.ActiveIdHasBeenPressedBefore=false;g.ActiveIdHasBeenEditedBefore=false;g.ActiveIdMouseButton=-1;
        g.ActiveIdAllowOverlap=false;g.ActiveIdNoClearOnFocusLoss=false;g.ActiveIdHasBeenEditedThisFrame=false;
        g.ActiveIdFromShortcut=false;g.ActiveIdDisabledId=0;g.ActiveIdUsingNavDirMask=0;g.ActiveIdUsingAllKeyboardKeys=false;
    }
    void advance() {
        auto& g=*ImGui::GetIO().Ctx;
        if(!g.ActiveIdWindow || panel_window_owner(g.ActiveIdWindow)!=root_){active_=0;released_=0;return;}
        if(active_!=g.ActiveId){active_=g.ActiveId;released_=0;}
        for(unsigned button=0;button<3;++button)if(g.IO.MouseReleased[button])released_|=1u<<button;
        // A new physical press cannot belong to an item retained from a released gesture.
        const int button=g.ActiveIdMouseButton;
        if(button>=0 && button<3 && (released_&(1u<<button)) && g.IO.MouseClicked[button] && !g.ActiveIdIsJustActivated) {
            retire_mouse_owner(g);active_=0;released_=0;
        }
    }
public:
    bool mouse_owned=false,drag_owned=false;
    ImVec2 minimum{},maximum{},display_size{};
    bool keyboard=false,modal=false;
    unsigned buttons=0;
    void reset(){root_=nullptr;active_=0;released_=buttons=0;mouse_owned=drag_owned=keyboard=modal=false;}
    void begin(ImGuiWindow* window) {root_=panel_window_owner(window);modal=false;advance();}
    void complete() {
        if(!root_){reset();return;}
        const auto& g=*ImGui::GetIO().Ctx;const auto& io=g.IO;
        const bool hovered=panel_window_owner(g.HoveredWindow)==root_;
        if(hovered && (io.MouseClicked[0]||io.MouseClicked[1]||io.MouseClicked[2]))drag_owned=true;
        if(!io.MouseDown[0]&&!io.MouseDown[1]&&!io.MouseDown[2])drag_owned=false;
        mouse_owned=hovered||drag_owned;
        buttons=(io.MouseDown[0]?1u:0u)|(io.MouseDown[1]?2u:0u)|(io.MouseDown[2]?4u:0u);
        minimum=root_->Pos;maximum={minimum.x+root_->Size.x,minimum.y+root_->Size.y};display_size=io.DisplaySize;
        keyboard=panel_window_owner(g.NavWindow)==root_ && io.WantTextInput;
    }
    void cached(std::span<ImGuiWindow* const> windows) {
        auto& g=*ImGui::GetIO().Ctx;
        for(auto* window:windows) {
            // Begin() was skipped for rendering only; this is still the same live window.
            window->Active=true;window->Appearing=false;window->LastFrameActive=g.FrameCount;window->LastTimeActive=static_cast<float>(g.Time);
        }
        advance();
        if(g.ActiveIdWindow && panel_window_owner(g.ActiveIdWindow)==root_) {
            g.ActiveIdIsAlive=g.ActiveId;
            if(g.DeactivatedItemData.ID==g.ActiveId)g.DeactivatedItemData.IsAlive=true;
        }
        complete();
    }
};
}
