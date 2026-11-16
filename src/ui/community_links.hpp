#pragma once
#include <future>
#include <chrono>
#include <algorithm>
#include <cfloat>
#include <string>
#include <imgui.h>
#include <windows.h>
#include <shellapi.h>
#include "panel_palette.hpp"

namespace twinmeleon::ui {
struct community_links {
    enum class dialog { none,qq,discord,error };
    static constexpr const char* qq_url="https://qm.qq.com/q/H2bL4dAsYo";
    static constexpr const char* discord_url="https://discord.gg/3WgrvkVuYp";
    static constexpr const char* github_url="https://github.com/author2058/Twinmeleon";
    dialog selected=dialog::none;
    bool requested=false;
    std::future<INT_PTR> opening;
    std::string error;
    void open_url(const char* url) {
        if(opening.valid())return;
        const std::wstring wide(url,url+std::char_traits<char>::length(url));
        // Browser activation and the required process interval stay off the render thread.
        opening=std::async(std::launch::async,[wide]{Sleep(500);return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr,L"open",wide.c_str(),nullptr,nullptr,SW_SHOWNORMAL));});
    }
    template<class Widgets> void header(Widgets& ui,ImVec2 pos,float width) {
        const auto end=ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(pos.x+width-56-ui.link_width("author2058/Twinmeleon",2),pos.y+32));
        if(ui.link("community-qq","",ui.tr({"Show the QQ group name, QR code and invitation link.","显示 QQ 群名称、群号、二维码和邀请链接。"}),ImVec2(24,24),0)) {selected=dialog::qq;requested=true;}
        ImGui::SameLine(0,4);
        if(ui.link("community-discord","",ui.tr({"Show the Twinmeleon Discord invitation link.","显示 Twinmeleon Discord 社区的邀请链接。"}),ImVec2(24,24),1)) {selected=dialog::discord;requested=true;}
        ImGui::SameLine(0,4);
        if(ui.link("community-github","author2058/Twinmeleon",ui.tr({"Open the Twinmeleon project on GitHub in the browser.","在浏览器中打开 Twinmeleon 的 GitHub 项目页面。"}),ImVec2(0,24),2))open_url(github_url);
        ImGui::SetCursorScreenPos(end);
    }
    template<class Widgets,class Assets> void draw(Widgets& ui,Assets& assets) {
        if(opening.valid() && opening.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            const auto result=opening.get();
            if(result<=32){error=std::string(ui.tr({"Could not open the browser. Windows error: ","无法打开浏览器，Windows 错误码："}))+std::to_string(result);selected=dialog::error;requested=true;}
        }
        ImGui::PushID("community");
        if(requested){ImGui::OpenPopup("join");requested=false;}
        const auto screen=ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(screen.x/2,screen.y/2),ImGuiCond_Appearing,ImVec2(0.5F,0.5F));
        ImGui::SetNextWindowSize(ImVec2(std::min(440.0F,screen.x-24),0),ImGuiCond_Always);
        ImGui::SetNextWindowSizeConstraints(ImVec2(0,0),ImVec2(FLT_MAX,std::max(120.0F,screen.y-24)));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(20,20));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,Widgets::window_radius);
        ImGui::PushStyleColor(ImGuiCol_PopupBg,panel_background());
        ImGui::PushStyleColor(ImGuiCol_Border,panel_border());
        if(ImGui::BeginPopupModal("join",nullptr,ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_AlwaysAutoResize)) {
            const char* title=selected==dialog::qq?"孪色龙Twinmeleon 内测交流":selected==dialog::discord?"Twinmeleon Discord":ui.tr({"Could not open link","打开链接失败"});
            ui.title_actions("community-title",title,1,[&]{if(ui.icon_button("close-community",Widgets::icon::close,ui.tr({"Close the community invitation.","关闭社区邀请窗口。"})))ImGui::CloseCurrentPopup();},{},true);
            if(selected==dialog::qq) {
                ui.centered_label("群号：1131799709",16,IM_COL32(242,244,248,255));
                const float size=std::min({288.0F,ImGui::GetContentRegionAvail().x,std::max(96.0F,screen.y-260)});
                ui.center_control(size);const auto pos=ImGui::GetCursorScreenPos();
                assets.community_image(3,pos,size);ImGui::Dummy(ImVec2(size,size));
                ui.center_control(ui.link_width(qq_url));if(ui.link("qq-invite",qq_url,ui.tr({"Open the QQ group invitation.","打开 QQ 群邀请链接。"})))open_url(qq_url);
                ui.centered_label("扫码或点击链接加入群聊");
            } else if(selected==dialog::discord) {
                ui.center_control(ui.link_width(discord_url));if(ui.link("discord-invite",discord_url,ui.tr({"Open the Discord server invitation.","打开 Discord 服务器邀请链接。"})))open_url(discord_url);
                ui.centered_label(ui.tr({"Click the link to join the Twinmeleon Discord community.","点击链接加入 Twinmeleon Discord 社区"}));
            } else ui.wrapped_text(error);
            if(ImGui::IsKeyPressed(ImGuiKey_Escape))ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);ImGui::PopStyleVar(2);ImGui::PopID();
    }
};
}
